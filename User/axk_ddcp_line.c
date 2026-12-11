/**
 * @file    axk_ddcp_line.c
 * @brief   DDCP 插件总线按行分帧实现（USART2 + 接收中断 + 双缓冲指针交换）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 * @note    评审整改：增加"丢弃至换行"锁存（避免半行尾部被当成新行执行）、
 *          发送加超时、初始化先清状态再开中断、行长扫描不越界
 */

#include "FreeRTOS.h"
#include "task.h"

#include "axk_ddcp_line.h"

static char s_axk_buf_a[AXK_DDCP_LINE_MAX + 1U];
static char s_axk_buf_b[AXK_DDCP_LINE_MAX + 1U];

static char * volatile s_axk_rx_buf = s_axk_buf_a;      /**< 接收中缓冲 */
static char * volatile s_axk_rdy_buf = s_axk_buf_b;     /**< 待交付缓冲 */

static volatile uint16_t s_axk_rx_len;                  /**< 接收中长度 */
static volatile uint16_t s_axk_rdy_len;                 /**< 待交付长度 */
static volatile uint8_t  s_axk_rdy_flag;                /**< 1 = 有待交付行 */
static volatile uint8_t  s_axk_overflow;                /**< 1 = 当前行超长 */
static volatile uint8_t  s_axk_dropping;                /**< 1 = 丢弃字节直到下一个 '\n' */
static volatile uint32_t s_axk_rx_seq;                  /**< 接收字节计数，用于空闲判定 */
static volatile uint32_t s_axk_drop_cnt;                /**< 丢弃行计数 */

static uint8_t s_axk_line_inited;                       /**< 初始化标志 */
static axk_ddcp_line_handler_t s_axk_handler;           /**< 整行回调 */

#define AXK_DDCP_TX_GUARD   20000U      /**< 等 TXE/TC 的自旋上限（约 2 ms/字节） */

/**
 * @brief 结束当前行：交换缓冲并置就绪标志
 *
 * @return void
 * @note  仅在中断中调用；若上一行尚未被取走，则丢弃本行并计数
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
    s_axk_rx_buf = s_axk_rdy_buf;       /* 指针交换，免拷贝 */
    s_axk_rdy_buf = tmp;
    s_axk_rdy_len = s_axk_rx_len;
    s_axk_rdy_flag = 1U;
    s_axk_rx_len = 0U;
}

/**
 * @brief 开始丢弃：清空半行并锁存，直到下一个 '\n' 才恢复收行
 *
 * @return void
 * @note  锁存必须保留到换行，否则半行的尾部会被当成新行开头执行
 */
static void axk_ddcp_line_drop_start(void)
{
    if (s_axk_rdy_flag != 0U) {
        return;                         /* 已就绪的整行不算半行 */
    }
    s_axk_rx_len   = 0U;
    s_axk_overflow = 0U;
    s_axk_dropping = 1U;
    s_axk_drop_cnt++;
}

/**
 * @brief 初始化 USART2（115200 8N1）与接收中断
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 初始化成功
 * @note  PA2 = TX、PA3 = RX，与板上 EXT_TXD / EXT_RXD 对应；
 *        先把状态摆干净再放中断进来，避免初始化窗口内的噪声字节被当成命令
 */
int32_t axk_ddcp_line_init(void)
{
    GPIO_InitTypeDef  gpio = {0};
    USART_InitTypeDef uart = {0};
    NVIC_InitTypeDef  nvic = {0};

    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART2, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);

    /* PA2 复用推挽输出（TX） */
    gpio.GPIO_Pin   = GPIO_Pin_2;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOA, &gpio);

    /* PA3 浮空输入（RX） */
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

    /* 先清状态（含双缓冲指针），最后再使能中断 */
    s_axk_rx_buf    = s_axk_buf_a;
    s_axk_rdy_buf   = s_axk_buf_b;
    s_axk_rx_len    = 0U;
    s_axk_rdy_len   = 0U;
    s_axk_rdy_flag  = 0U;
    s_axk_overflow  = 0U;
    s_axk_dropping  = 0U;
    s_axk_rx_seq    = 0U;
    s_axk_drop_cnt  = 0U;
    s_axk_line_inited = 1U;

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
 * @param[in]  handler  回调函数，传 NULL 表示取消
 * @return     int32_t  操作状态
 *              - AXK_OK: 注册成功
 */
int32_t axk_ddcp_line_set_handler(axk_ddcp_line_handler_t handler)
{
    if ((s_axk_handler != NULL) && (s_axk_handler != handler)) {
        return AXK_ERR_STATE;       /* 已注册别的处理器：拒绝静默顶掉（例如顶掉 DDCP） */
    }

    s_axk_handler = handler;

    return AXK_OK;
}

/**
 * @brief USART2 接收中断：逐字节组行
 *
 * @return void
 * @note  '\r' 忽略；'\n' 结束一行；超长或已锁存丢弃时，字节一律丢到下一个 '\n'
 */
void USART2_IRQHandler(void) __attribute__((interrupt()));

void USART2_IRQHandler(void)
{
    uint8_t byte;

    if (USART_GetITStatus(USART2, USART_IT_RXNE) == RESET) {
        return;
    }

    byte = (uint8_t)USART_ReceiveData(USART2);
    s_axk_rx_seq++;

    if (byte == (uint8_t)'\n') {
        if ((s_axk_overflow != 0U) || (s_axk_dropping != 0U)) {
            /* 丢弃态结束：整行作废，计数一次 */
            s_axk_rx_len   = 0U;
            s_axk_overflow = 0U;
            s_axk_dropping = 0U;
            s_axk_drop_cnt++;
        } else {
            axk_ddcp_line_commit();
        }
        return;
    }
    if (byte == (uint8_t)'\r') {
        return;
    }
    if ((s_axk_overflow != 0U) || (s_axk_dropping != 0U)) {
        return;                         /* 丢弃态：吞掉直到换行 */
    }
    if (s_axk_rx_len >= AXK_DDCP_LINE_MAX) {
        s_axk_overflow = 1U;            /* 超限：丢弃整行，不截断交付 */
        return;
    }

    s_axk_rx_buf[s_axk_rx_len] = (char)byte;
    s_axk_rx_len++;
}

/**
 * @brief 原样发送一段数据（阻塞，带超时）
 *
 * @param[in]  *data    数据指针，不可为空
 * @param[in]  len      字节数，0 表示不发送
 * @return     int32_t  操作状态
 *              - AXK_OK: 发送完成
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_STATE: 未初始化
 *              - AXK_ERR_TIMEOUT: 等 TXE/TC 超时（外设异常时不至于死循环）
 */
int32_t axk_ddcp_line_write(const char *data, uint16_t len)
{
    uint16_t idx;
    uint32_t guard;

    if (data == NULL) {
        return AXK_ERR_PARAM;
    }
    if (s_axk_line_inited == 0U) {
        return AXK_ERR_STATE;
    }

    for (idx = 0U; idx < len; idx++) {
        guard = AXK_DDCP_TX_GUARD;
        while (USART_GetFlagStatus(USART2, USART_FLAG_TXE) == RESET) {
            if (--guard == 0U) {
                return AXK_ERR_TIMEOUT;
            }
        }
        USART_SendData(USART2, (uint16_t)(uint8_t)data[idx]);
    }

    guard = AXK_DDCP_TX_GUARD;
    while (USART_GetFlagStatus(USART2, USART_FLAG_TC) == RESET) {
        if (--guard == 0U) {
            return AXK_ERR_TIMEOUT;
        }
    }

    return AXK_OK;
}

/**
 * @brief 发送一行文本（自动补 '\n'）
 *
 * @param[in]  *text    文本，不可为空，长度不超过 AXK_DDCP_LINE_MAX
 * @return     int32_t  操作状态
 *              - AXK_OK: 发送完成
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_RANGE: 超过单行上限
 *              - AXK_ERR_STATE: 未初始化
 *              - AXK_ERR_TIMEOUT: 发送超时
 */
int32_t axk_ddcp_line_write_line(const char *text)
{
    uint16_t len;
    int32_t  ret;

    if (text == NULL) {
        return AXK_ERR_PARAM;
    }

    /* 先判长度再解引用，最多读到 text[AXK_DDCP_LINE_MAX] */
    for (len = 0U; len <= AXK_DDCP_LINE_MAX; len++) {
        if (text[len] == '\0') {
            break;
        }
    }
    if (len > AXK_DDCP_LINE_MAX) {
        return AXK_ERR_RANGE;
    }

    ret = axk_ddcp_line_write(text, len);
    if (ret != AXK_OK) {
        return ret;
    }

    return axk_ddcp_line_write("\n", 1U);
}

/**
 * @brief 轮询：交付整行、判定半行超时
 *
 * @return void
 * @note  必须在任务上下文按固定周期调用（当前 2 ms 一次）；不要在中断里调用。
 *        距最后一个字节超过 AXK_DDCP_IDLE_MS 没有新字节时，进入丢弃锁存（直到下一个 '\n'）
 */
void axk_ddcp_line_poll(void)
{
    static uint32_t   last_seq;
    static TickType_t last_rx_tick;
    uint32_t        seq = s_axk_rx_seq;

    if (s_axk_rdy_flag != 0U) {
        uint16_t len = s_axk_rdy_len;
        char    *buf = s_axk_rdy_buf;

        /* 先处理再放开标志：处理期间到达的新行由中断丢弃（仅两块缓冲，不能提前放开） */
        if (s_axk_handler != NULL) {
            s_axk_handler(buf, len);
        }
        s_axk_rdy_flag = 0U;
    }

    if (seq != last_seq) {
        last_seq     = seq;
        last_rx_tick = xTaskGetTickCount();
        return;
    }

    /* 无新字节且静默超时：丢弃半行并锁存到下一个换行。
     * 判定与丢弃同一临界区，避免 ISR 恰在此刻提交整行之后被误锁存。 */
    if ((xTaskGetTickCount() - last_rx_tick) >= pdMS_TO_TICKS(AXK_DDCP_IDLE_MS)) {
        taskENTER_CRITICAL();
        if ((s_axk_rx_len > 0U) && (s_axk_rdy_flag == 0U)) {
            axk_ddcp_line_drop_start();
        }
        taskEXIT_CRITICAL();
        last_rx_tick = xTaskGetTickCount();
    }
}

/**
 * @brief 读取丢弃统计（超长、被覆盖或半行超时的整行数）
 *
 * @return uint32_t 累计丢弃行数
 */
uint32_t axk_ddcp_line_drop_count(void)
{
    return s_axk_drop_cnt;
}

/**
 * @brief 读取总线上收到的字节总数
 *
 * @return uint32_t 自启动以来 USART2 收到的字节数
 * @note  不看是否组成合法行；为 0 说明字节根本没进来
 */
uint32_t axk_ddcp_line_rx_bytes(void)
{
    return s_axk_rx_seq;
}
