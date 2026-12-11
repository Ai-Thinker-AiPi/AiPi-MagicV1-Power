/**
 * @file    axk_ddcp_line.c
 * @brief   DDCP 插件总线接收层：USART2 + DMA 环形缓冲（分支实现）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 * @note    与 main 的区别：字节由 DMA1 通道 6 循环搬进 256 B 环形缓冲，
 *          任务每 5 ms 读一次 CNDTR 取数据，成帧交给纯逻辑模块 axk_ddcp_frame；
 *          ISR 不读数据寄存器（读 DATAR 会与 DMA 抢字节）。
 */

#include "FreeRTOS.h"
#include "task.h"

#include "axk_ddcp_line.h"

/** @brief DMA 环形缓冲大小（2 的幂） */
#define AXK_DDCP_DMA_RING       256U
/** @brief 环形下标掩码 */
#define AXK_DDCP_DMA_MASK       (AXK_DDCP_DMA_RING - 1U)
/** @brief 半行超时（ms） */
#define AXK_DDCP_IDLE_MS        20U
/** @brief 等 TXE/TC 的自旋上限（约 2 ms/字节） */
#define AXK_DDCP_TX_GUARD       20000U

static uint8_t  s_axk_dma_ring[AXK_DDCP_DMA_RING];  /**< DMA 循环缓冲 */
static axk_ddcp_frame_t s_axk_frame;                /**< 分帧状态机（纯逻辑，可主机测试） */

static volatile uint16_t s_axk_dma_last;            /**< 任务已消费到的位置 */
static volatile uint32_t s_axk_rx_bytes;            /**< 累计收到字节数 */

static uint8_t  s_axk_line_inited;                  /**< 初始化标志 */
static axk_ddcp_line_handler_t s_axk_handler;       /**< 整行回调 */

/**
 * @brief 读取 DMA 当前写入位置
 *
 * @return uint16_t 环形缓冲写入下标
 * @note  CNDTR 随时被硬件改写，读取放在临界区里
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
 * @return int32_t 操作状态，AXK_OK 表示成功
 * @note  PA2 = TX（复用推挽）、PA3 = RX（浮空输入）；先摆好状态再开 DMA
 */
int32_t axk_ddcp_line_init(void)
{
    GPIO_InitTypeDef  gpio = {0};
    USART_InitTypeDef uart = {0};
    DMA_InitTypeDef   dma  = {0};

    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART2, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);
    RCC_AHBPeriphClockCmd(RCC_AHBPeriph_DMA1, ENABLE);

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

    s_axk_dma_last   = 0U;
    s_axk_rx_bytes   = 0U;
    s_axk_line_inited = 1U;
    axk_ddcp_frame_reset(&s_axk_frame);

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

    USART_Cmd(USART2, ENABLE);

    return AXK_OK;
}

/**
 * @brief 注册整行回调
 *
 * @param[in]  handler 回调，传 NULL 表示取消
 * @return     int32_t AXK_OK；已注册别的处理器时返回 AXK_ERR_STATE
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
 * @brief 原样发送一段数据（阻塞，带超时）
 *
 * @param[in]  *data 数据指针，不可为空
 * @param[in]  len   字节数
 * @return     int32_t AXK_OK / AXK_ERR_PARAM / AXK_ERR_STATE / AXK_ERR_TIMEOUT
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
 * @param[in]  *text 文本，不可为空，长度不超过 AXK_DDCP_LINE_MAX
 * @return     int32_t AXK_OK / AXK_ERR_PARAM / AXK_ERR_RANGE / AXK_ERR_STATE / AXK_ERR_TIMEOUT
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
 * @brief 轮询：从 DMA 环形缓冲取字节喂分帧状态机，成行即交付
 *
 * @return void
 * @note  必须在任务上下文按固定周期调用（当前 5 ms）；不要在中断里调用
 */
void axk_ddcp_line_poll(void)
{
    static TickType_t last_rx_tick;
    uint16_t          pos;
    uint16_t          avail;
    uint8_t           byte;

    pos   = axk_ddcp_line_dma_pos();
    avail = axk_ddcp_ring_avail(pos, s_axk_dma_last, AXK_DDCP_DMA_RING);

    if (avail == 0U) {
        if ((xTaskGetTickCount() - last_rx_tick) >= pdMS_TO_TICKS(AXK_DDCP_IDLE_MS)) {
            taskENTER_CRITICAL();
            (void)axk_ddcp_frame_timeout(&s_axk_frame);
            taskEXIT_CRITICAL();
            last_rx_tick = xTaskGetTickCount();
        }
        return;
    }

    last_rx_tick = xTaskGetTickCount();

    while (avail-- > 0U) {
        byte = s_axk_dma_ring[s_axk_dma_last];
        s_axk_dma_last = (uint16_t)((s_axk_dma_last + 1U) & AXK_DDCP_DMA_MASK);
        s_axk_rx_bytes++;

        if (axk_ddcp_frame_push(&s_axk_frame, byte) == 1) {
            if (s_axk_handler != NULL) {
                s_axk_handler(s_axk_frame.line, s_axk_frame.deliver_len);
            }
        }
    }
}

/**
 * @brief 读取丢弃统计（超长、半行超时的整行数）
 *
 * @return uint32_t 累计丢弃行数
 */
uint32_t axk_ddcp_line_drop_count(void)
{
    return s_axk_frame.drops;
}

/**
 * @brief 读取总线上收到的字节总数
 *
 * @return uint32_t 自启动以来 USART2 收到的字节数
 */
uint32_t axk_ddcp_line_rx_bytes(void)
{
    return s_axk_rx_bytes;
}
