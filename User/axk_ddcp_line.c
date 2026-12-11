/**
 * @file    axk_ddcp_line.c
 * @brief   DDCP 插件总线接收层：USART2 + DMA 环形缓冲 + 空闲中断（IDLE）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 * @note    设计要点：
 *          1. 字节搬运交给 DMA1（循环模式），CPU 只在"一段突发结束"（IDLE）时进一次中断；
 *          2. 组行、分发、半行超时全部在任务上下文（axk_ddcp_line_poll）完成，ISR 不再参与成帧；
 *          3. 处理一条应答（最长约 33 ms）期间到达的数据留在环形缓冲里，不再被丢弃；
 *          4. 发送仍是阻塞轮询（带 TXE/TC 超时），失败时补 '\n' 让对端重新对齐。
 */

#include "FreeRTOS.h"
#include "task.h"

#include "axk_ddcp_line.h"

/** @brief DMA 环形缓冲大小（2 的幂，便于用掩码取模） */
#define AXK_DDCP_DMA_RING       256U
/** @brief 环形位置取模掩码 */
#define AXK_DDCP_DMA_MASK       (AXK_DDCP_DMA_RING - 1U)
/** @brief 半行残留超时（ms）：超过则丢弃，避免残段与下一条命令拼在一起 */
#define AXK_DDCP_PARTIAL_MS     50U
/** @brief 等 TXE/TC 的自旋上限（约 2 ms/字节） */
#define AXK_DDCP_TX_GUARD       20000U

static uint8_t s_axk_dma_ring[AXK_DDCP_DMA_RING];   /**< DMA 循环缓冲 */
static char    s_axk_line[AXK_DDCP_LINE_MAX + 1U];  /**< 组行缓冲（仅任务访问） */

static volatile uint16_t s_axk_dma_last;            /**< 任务已消费到的环形位置 */
static volatile uint32_t s_axk_rx_bytes;            /**< 累计收到字节数（日志/统计用） */
static volatile uint32_t s_axk_drop_cnt;            /**< 丢弃行数 */
static volatile uint32_t s_axk_err_cnt;             /**< 线路错误（ORE/NE/FE）次数 */

static uint16_t s_axk_line_len;                     /**< 当前行长度 */
static uint8_t  s_axk_dropping;                     /**< 1 = 当前行超长，丢到下一个 '\n' */
static uint8_t  s_axk_line_inited;                  /**< 初始化标志 */
static axk_ddcp_line_handler_t s_axk_handler;       /**< 整行回调 */

/**
 * @brief 读取 DMA 当前写入位置
 *
 * @return uint16_t 环形缓冲中的写入下标（0..AXK_DDCP_DMA_RING-1）
 * @note  CNDTR 会随时被硬件改写，读取放在临界区里避免拿到"半新半旧"的值
 */
static uint16_t axk_ddcp_line_dma_pos(void)
{
    uint16_t left;

    taskENTER_CRITICAL();
    left = DMA_GetCurrDataCounter(DMA1_Channel6);
    taskEXIT_CRITICAL();

    return (uint16_t)((AXK_DDCP_DMA_RING - left) & AXK_DDCP_DMA_MASK);
}

/**
 * @brief 初始化 USART2（115200 8N1）与 DMA 接收
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 初始化成功
 * @note  PA2 = TX（复用推挽）、PA3 = RX（浮空输入）；
 *        先摆好状态再开 DMA 与中断，避免初始化窗口里的噪声字节被当成命令
 */
int32_t axk_ddcp_line_init(void)
{
    GPIO_InitTypeDef  gpio = {0};
    USART_InitTypeDef uart = {0};
    NVIC_InitTypeDef  nvic = {0};
    DMA_InitTypeDef   dma  = {0};

    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART2, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);
    RCC_AHBPeriphClockCmd(RCC_AHBPeriph_DMA1, ENABLE);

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

    /* 状态清零（此时 DMA 与中断都还没开） */
    s_axk_dma_last  = 0U;
    s_axk_line_len  = 0U;
    s_axk_dropping  = 0U;
    s_axk_rx_bytes  = 0U;
    s_axk_drop_cnt  = 0U;
    s_axk_err_cnt   = 0U;
    s_axk_line_inited = 1U;

    /* DMA1 通道 6：USART2_RX → ring，循环模式，字节宽度 */
    DMA_DeInit(DMA1_Channel6);
    dma.DMA_PeripheralBaseAddr = (uint32_t)(&(USART2->DATAR));
    dma.DMA_MemoryBaseAddr     = (uint32_t)s_axk_dma_ring;
    dma.DMA_DIR                = DMA_DIR_PeripheralSRC;
    dma.DMA_BufferSize         = AXK_DDCP_DMA_RING;
    dma.DMA_PeripheralInc      = DMA_PeripheralInc_Disable;
    dma.DMA_MemoryInc          = DMA_MemoryInc_Enable;
    dma.DMA_PeripheralDataSize = DMA_PeripheralDataSize_Byte;
    dma.DMA_MemoryDataSize     = DMA_MemoryDataSize_Byte;
    dma.DMA_Mode               = DMA_Mode_Circular;
    dma.DMA_Priority           = DMA_Priority_High;
    dma.DMA_M2M                = DMA_M2M_Disable;
    DMA_Init(DMA1_Channel6, &dma);
    DMA_Cmd(DMA1_Channel6, ENABLE);

    USART_DMACmd(USART2, USART_DMAReq_Rx, ENABLE);
    USART_ITConfig(USART2, USART_IT_IDLE, ENABLE);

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
 *              - AXK_ERR_STATE: 已注册过别的处理器（不允许静默顶掉）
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
 * @brief USART2 中断：只处理空闲事件与线路错误，不做成帧
 *
 * @return void
 * @note  读 STATR 再读 DATAR 才能清 IDLE；此时 DMA 早已把最后一个字节搬走，
 *        读 DATAR 不会抢走有效数据
 */
void USART2_IRQHandler(void) __attribute__((interrupt()));

void USART2_IRQHandler(void)
{
    uint16_t statr = USART2->STATR;

    if ((statr & (USART_FLAG_IDLE | USART_FLAG_ORE | USART_FLAG_NE | USART_FLAG_FE)) != 0U) {
        (void)USART2->DATAR;                    /* 读 STATR + DATAR 清 IDLE / ORE */

        if ((statr & (USART_FLAG_ORE | USART_FLAG_NE | USART_FLAG_FE)) != 0U) {
            s_axk_err_cnt++;                    /* 线路噪声/溢出单独计数，便于现场归因 */
        }
    }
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
 *              - AXK_ERR_TIMEOUT: 等 TXE/TC 超时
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
 * @brief 轮询：从 DMA 环形缓冲取字节、组行并交付
 *
 * @return void
 * @note  必须在任务上下文按固定周期调用（当前 2 ms）；不要在中断里调用。
 *        一段突发结束后由 IDLE 中断唤醒，本函数负责把字节搬到行缓冲并分发。
 */
void axk_ddcp_line_poll(void)
{
    static TickType_t last_rx_tick;
    uint16_t          pos;
    uint16_t          avail;
    uint8_t           byte;

    pos   = axk_ddcp_line_dma_pos();
    avail = (uint16_t)((pos - s_axk_dma_last) & AXK_DDCP_DMA_MASK);

    if (avail > 0U) {
        last_rx_tick = xTaskGetTickCount();
    } else if ((s_axk_line_len > 0U) &&
               ((xTaskGetTickCount() - last_rx_tick) >= pdMS_TO_TICKS(AXK_DDCP_PARTIAL_MS))) {
        /* 半行残留超时：丢掉，避免残段与下一条命令拼在一起 */
        s_axk_line_len = 0U;
        s_axk_dropping = 0U;
        s_axk_drop_cnt++;
        return;
    } else {
        return;
    }

    while (avail-- > 0U) {
        byte = s_axk_dma_ring[s_axk_dma_last];
        s_axk_dma_last = (uint16_t)((s_axk_dma_last + 1U) & AXK_DDCP_DMA_MASK);
        s_axk_rx_bytes++;

        if (byte == (uint8_t)'\n') {
            if (s_axk_dropping != 0U) {
                s_axk_dropping = 0U;            /* 超长行结束：整行作废 */
                s_axk_drop_cnt++;
            } else {
                s_axk_line[s_axk_line_len] = '\0';
                if (s_axk_handler != NULL) {
                    s_axk_handler(s_axk_line, s_axk_line_len);
                }
            }
            s_axk_line_len = 0U;
            continue;
        }

        if (byte == (uint8_t)'\r') {
            continue;                           /* 忽略回车 */
        }
        if (s_axk_dropping != 0U) {
            continue;                           /* 超长行：丢到下一个换行 */
        }
        if (s_axk_line_len >= AXK_DDCP_LINE_MAX) {
            s_axk_dropping = 1U;                /* 超限：不截断交付 */
            continue;
        }

        s_axk_line[s_axk_line_len] = (char)byte;
        s_axk_line_len++;
    }
}

/**
 * @brief 读取丢弃统计（超长、半行超时的整行数）
 *
 * @return uint32_t 累计丢弃行数
 */
uint32_t axk_ddcp_line_drop_count(void)
{
    return s_axk_drop_cnt;
}

/**
 * @brief 读取线路错误次数（ORE/NE/FE）
 *
 * @return uint32_t 累计错误次数
 * @note  与"协议坏行"区分开：这个数增长说明是电气/波特率问题，不是主机组包问题
 */
uint32_t axk_ddcp_line_err_count(void)
{
    return s_axk_err_cnt;
}

/**
 * @brief 读取总线上收到的字节总数
 *
 * @return uint32_t 自启动以来 USART2 收到的字节数
 * @note  不看是否组成合法行；为 0 说明字节根本没进来
 */
uint32_t axk_ddcp_line_rx_bytes(void)
{
    return s_axk_rx_bytes;
}
