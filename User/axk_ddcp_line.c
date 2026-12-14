/**
 * @file    axk_ddcp_line.c
 * @brief   DDCP 插件总线按行分帧：RXNE 接收双缓冲 + TXE 中断环形发送
 * @author  Ai-Thinker AiPi
 * @date    2026-12-14
 * @note    原缺陷：回调里阻塞等 USART2 TC（tools/list 378 B≈33 ms），期间 rdy_flag=1，
 *          ISR 会丢掉新到整行。现在发送改为队列+中断排空，回调只解析/入队后立即返回，
 *          接收不再被发送阻塞，同时任何入队都是整帧原子预留，不存在半帧/缺换行。
 */

#include "FreeRTOS.h"
#include "task.h"

#include "axk_ddcp_line.h"

static char s_axk_buf_a[AXK_DDCP_LINE_MAX + 1U];     /**< RX 双缓冲 A */
static char s_axk_buf_b[AXK_DDCP_LINE_MAX + 1U];     /**< RX 双缓冲 B */

static char * volatile s_axk_rx_buf = s_axk_buf_a;       /**< 接收中缓冲 */
static char * volatile s_axk_rdy_buf = s_axk_buf_b;      /**< 待交付缓冲 */

static volatile uint16_t s_axk_rx_len;                  /**< 接收中长度 */
static volatile uint16_t s_axk_rdy_len;                 /**< 待交付长度 */
static volatile uint8_t  s_axk_rdy_flag;                /**< 1=有待交付行 */
static volatile uint8_t  s_axk_overflow;                /**< 1=当前行超长 */
static volatile uint8_t  s_axk_dropping;                /**< 1=丢弃到下一个 '\n' */
static volatile uint32_t s_axk_rx_seq;                  /**< 接收字节累计，用于空闲判定 */
static volatile uint32_t s_axk_drop_cnt;                /**< 丢弃/失败计数 */

static char s_axk_tx_buf[AXK_POWER_DDCP_TX_BUF_SIZE];   /**< TX 环形队列 */
static volatile uint16_t s_axk_tx_head;                 /**< ISR 取走位置 */
static volatile uint16_t s_axk_tx_tail;                 /**< 任务写入位置 */
static volatile uint16_t s_axk_tx_count;                /**< 队列中尚未写 TDR 的字节数 */

static uint8_t s_axk_line_inited;                       /**< 初始化标志 */
static axk_ddcp_line_handler_t s_axk_handler;           /**< 整行回调 */

/**
 * @brief 结束当前行：交换接收/待交付缓冲指针并置就绪标志
 *
 * @return void
 * @note  仅 ISR 调用；上一行尚未被任务取走时丢本行并计数。
 */
static void axk_ddcp_line_commit(void)
{
    char *tmp;

    if (s_axk_rdy_flag != 0U) {
        s_axk_drop_cnt++;
        s_axk_rx_len = 0U;
        return;
    }

    s_axk_rx_buf[s_axk_rx_len] = '\0';
    tmp = s_axk_rx_buf;
    s_axk_rx_buf = s_axk_rdy_buf;
    s_axk_rdy_buf = tmp;
    s_axk_rdy_len = s_axk_rx_len;
    s_axk_rdy_flag = 1U;
    s_axk_rx_len = 0U;
}

/**
 * @brief 开始丢弃半行并锁存到下一个 '\n'
 *
 * @return void
 * @note  若已有完整就绪行（rdy_flag）不算半行，不能破坏待交付数据。
 */
static void axk_ddcp_line_drop_start(void)
{
    if (s_axk_rdy_flag != 0U) {
        return;
    }
    s_axk_rx_len   = 0U;
    s_axk_overflow = 0U;
    s_axk_dropping = 1U;
    s_axk_drop_cnt++;
}

/**
 * @brief 在已关中断的上下文里把一段字节写入 TX 尾并推进计数
 *
 * @param[in] *data 数据，非空
 * @param[in] len    长度，已确认队列有余量
 * @return void
 */
static void axk_ddcp_line_tx_push_locked(const char *data, uint16_t len)
{
    uint16_t idx;
    uint16_t tail = s_axk_tx_tail;

    for (idx = 0U; idx < len; idx++) {
        s_axk_tx_buf[tail] = data[idx];
        tail++;
        if (tail >= (uint16_t)AXK_POWER_DDCP_TX_BUF_SIZE) {
            tail = 0U;
        }
    }
    s_axk_tx_tail = tail;
    s_axk_tx_count = (uint16_t)(s_axk_tx_count + len);
}

/**
 * @brief 初始化 USART2（115200 8N1）、RX/TX 环形状态与中断
 *
 * @return int32_t 操作状态（AXK_OK）
 * @note  PA2=TX、PA3=RX，TX 推挽复用、RX 浮空输入；先清所有状态，再开 RXNE 和 NVIC。
 *        初始化完成时 TX 队列为空且 TXE 关闭，等首帧入队才启动中断发送。
 */
int32_t axk_ddcp_line_init(void)
{
    GPIO_InitTypeDef  gpio = {0};
    USART_InitTypeDef uart = {0};
    NVIC_InitTypeDef  nvic = {0};

    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART2, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);

    gpio.GPIO_Pin   = GPIO_Pin_2;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOA, &gpio);

    gpio.GPIO_Pin  = GPIO_Pin_3;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &gpio);

    uart.USART_BaudRate            = AXK_BOARD_BUS_BAUDRATE;
    uart.USART_WordLength          = USART_WordLength_8b;
    uart.USART_StopBits            = USART_StopBits_1;
    uart.USART_Parity              = USART_Parity_No;
    uart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    uart.USART_Mode                = USART_Mode_Tx | USART_Mode_Rx;
    USART_Init(USART2, &uart);

    s_axk_rx_buf    = s_axk_buf_a;
    s_axk_rdy_buf   = s_axk_buf_b;
    s_axk_rx_len    = 0U;
    s_axk_rdy_len   = 0U;
    s_axk_rdy_flag  = 0U;
    s_axk_overflow  = 0U;
    s_axk_dropping  = 0U;
    s_axk_rx_seq    = 0U;
    s_axk_drop_cnt  = 0U;
    s_axk_tx_head   = 0U;
    s_axk_tx_tail   = 0U;
    s_axk_tx_count  = 0U;
    s_axk_line_inited = 1U;

    USART_ITConfig(USART2, USART_IT_TXE, DISABLE);
    USART_ITConfig(USART2, USART_IT_RXNE, ENABLE);

    nvic.NVIC_IRQChannel                   = USART2_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = 1U;
    nvic.NVIC_IRQChannelSubPriority        = 1U;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic);

    USART_Cmd(USART2, ENABLE);

    return AXK_OK;
}

/**
 * @brief 注册整行回调
 *
 * @param[in]  handler 回调，NULL 取消
 * @return     int32_t AXK_OK；AXK_ERR_STATE=已有其它处理器
 */
int32_t axk_ddcp_line_set_handler(axk_ddcp_line_handler_t handler)
{
    if ((s_axk_handler != NULL) && (s_axk_handler != handler)) {
        return AXK_ERR_STATE;
    }
    s_axk_handler = handler;

    return AXK_OK;
}

/**
 * @brief USART2 中断：RXNE 逐字节组行，TXE 从环形队列取下一字节发送
 *
 * @return void
 * @note  '\r' 忽略，'\n' 成行；超长/丢弃态吞到下一个 '\n'。TXE 只在队列非空时
 *        取一字节写 TDR，队列见底即关 TXE，避免中断风暴；两者共享同一次中断入口。
 */
void USART2_IRQHandler(void) __attribute__((interrupt()));

void USART2_IRQHandler(void)
{
    uint8_t byte;

    if (USART_GetITStatus(USART2, USART_IT_RXNE) != RESET) {
        byte = (uint8_t)USART_ReceiveData(USART2);
        s_axk_rx_seq++;

        if (byte == (uint8_t)'\n') {
            if ((s_axk_overflow != 0U) || (s_axk_dropping != 0U)) {
                s_axk_rx_len   = 0U;
                s_axk_overflow = 0U;
                s_axk_dropping = 0U;
                s_axk_drop_cnt++;
            } else {
                axk_ddcp_line_commit();
            }
        } else if (byte != (uint8_t)'\r') {
            if ((s_axk_overflow != 0U) || (s_axk_dropping != 0U)) {
                /* 丢弃态：吞掉直到换行 */
            } else if (s_axk_rx_len >= AXK_DDCP_LINE_MAX) {
                s_axk_overflow = 1U;
            } else {
                s_axk_rx_buf[s_axk_rx_len] = (char)byte;
                s_axk_rx_len++;
            }
        }
    }

    if (USART_GetITStatus(USART2, USART_IT_TXE) != RESET) {
        if (s_axk_tx_count > 0U) {
            byte = (uint8_t)s_axk_tx_buf[s_axk_tx_head];
            s_axk_tx_head++;
            if (s_axk_tx_head >= (uint16_t)AXK_POWER_DDCP_TX_BUF_SIZE) {
                s_axk_tx_head = 0U;
            }
            s_axk_tx_count--;
            USART_SendData(USART2, (uint16_t)byte);
        }
        if (s_axk_tx_count == 0U) {
            USART_ITConfig(USART2, USART_IT_TXE, DISABLE);
        }
    }
}

/**
 * @brief 原子地把字节入 TX 环形队列（不自动补换行）
 *
 * @param[in] *data 数据，不可为空
 * @param[in] len   字节数；0 直接成功
 * @return     int32_t AXK_OK / AXK_ERR_PARAM / AXK_ERR_STATE / AXK_ERR_BUSY
 * @note  临界区覆盖余量检查、环形写入和计数更新；不入队部分字节。成功立即开 TXE，
 *        由硬件中断逐字节发送，本函数不等待线上发完。
 */
int32_t axk_ddcp_line_write(const char *data, uint16_t len)
{
    uint32_t free_bytes;
    int32_t  ret = AXK_OK;

    if (data == NULL) {
        return AXK_ERR_PARAM;
    }
    if (s_axk_line_inited == 0U) {
        return AXK_ERR_STATE;
    }
    if (len == 0U) {
        return AXK_OK;
    }

    taskENTER_CRITICAL();
    free_bytes = (uint32_t)AXK_POWER_DDCP_TX_BUF_SIZE - (uint32_t)s_axk_tx_count;
    if ((uint32_t)len > free_bytes) {
        s_axk_drop_cnt++;
        ret = AXK_ERR_BUSY;
    } else {
        axk_ddcp_line_tx_push_locked(data, len);
        USART_ITConfig(USART2, USART_IT_TXE, ENABLE);
    }
    taskEXIT_CRITICAL();

    return ret;
}

/**
 * @brief 原子地把正文加 '\n' 入队（一整行一次性预留）
 *
 * @param[in] *text 正文，不可为空
 * @param[in] len   正文长度 0~512
 * @return    int32_t AXK_OK / AXK_ERR_PARAM / AXK_ERR_RANGE / AXK_ERR_STATE / AXK_ERR_BUSY
 * @note  队列余量必须同时容纳 len+1，否则一个字节都不入队；避免半行/粘包。
 */
int32_t axk_ddcp_line_write_frame(const char *text, uint16_t len)
{
    uint32_t free_bytes;
    int32_t  ret = AXK_OK;

    if (text == NULL) {
        return AXK_ERR_PARAM;
    }
    if (len > AXK_DDCP_LINE_MAX) {
        return AXK_ERR_RANGE;
    }
    if (s_axk_line_inited == 0U) {
        return AXK_ERR_STATE;
    }

    taskENTER_CRITICAL();
    free_bytes = (uint32_t)AXK_POWER_DDCP_TX_BUF_SIZE - (uint32_t)s_axk_tx_count;
    if ((uint32_t)len + 1UL > free_bytes) {
        s_axk_drop_cnt++;
        ret = AXK_ERR_BUSY;
    } else {
        axk_ddcp_line_tx_push_locked(text, len);
        axk_ddcp_line_tx_push_locked("\n", 1U);
        USART_ITConfig(USART2, USART_IT_TXE, ENABLE);
    }
    taskEXIT_CRITICAL();

    return ret;
}

/**
 * @brief 发送以 '\0' 结尾的一行文本（原子入队）
 *
 * @param[in] *text 文本，不可为空，长度不超过 512
 * @return    int32_t AXK_OK / AXK_ERR_PARAM / AXK_ERR_RANGE / AXK_ERR_STATE / AXK_ERR_BUSY
 */
int32_t axk_ddcp_line_write_line(const char *text)
{
    uint16_t len;

    if (text == NULL) {
        return AXK_ERR_PARAM;
    }
    for (len = 0U; len <= AXK_DDCP_LINE_MAX; len++) {
        if (text[len] == '\0') {
            break;
        }
    }
    if (len > AXK_DDCP_LINE_MAX) {
        return AXK_ERR_RANGE;
    }

    return axk_ddcp_line_write_frame(text, len);
}

/**
 * @brief 周期轮询：交付整行给 handler，并检测半行超时
 *
 * @return void
 * @note  handler 现在只做 JSON 解析与入队（非阻塞），所以 rdy_flag 只保持很短，
 *        不会因 UART 发送 30+ ms 而丢新行；半行超时按从最后字节起的 tick 差计算。
 */
void axk_ddcp_line_poll(void)
{
    static uint32_t   last_seq;
    static TickType_t last_rx_tick;
    uint32_t seq = s_axk_rx_seq;

    if (s_axk_rdy_flag != 0U) {
        uint16_t len = s_axk_rdy_len;
        char *buf = s_axk_rdy_buf;

        if (s_axk_handler != NULL) {
            s_axk_handler(buf, len);
        }
        s_axk_rdy_flag = 0U;
    }

    if (seq != last_seq) {
        last_seq = seq;
        last_rx_tick = xTaskGetTickCount();
        return;
    }

    if ((xTaskGetTickCount() - last_rx_tick) >= pdMS_TO_TICKS(AXK_POWER_DDCP_IDLE_MS)) {
        taskENTER_CRITICAL();
        if ((s_axk_rx_len > 0U) && (s_axk_rdy_flag == 0U)) {
            axk_ddcp_line_drop_start();
        }
        taskEXIT_CRITICAL();
        last_rx_tick = xTaskGetTickCount();
    }
}

/**
 * @brief 读取丢弃/发送入队失败计数
 *
 * @return uint32_t 累计整行丢弃数
 */
uint32_t axk_ddcp_line_drop_count(void)
{
    return s_axk_drop_cnt;
}

/**
 * @brief 读取 RX 收到的字节总数
 *
 * @return uint32_t 自启动以来 USART2 RXNE 收到的字节数
 */
uint32_t axk_ddcp_line_rx_bytes(void)
{
    return s_axk_rx_seq;
}
