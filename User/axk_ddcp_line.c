/**
 * @file    axk_ddcp_line.c
 * @brief   DDCP 插件总线按行分帧实现（USART2 + 接收中断 + 双缓冲指针交换）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 */

#include "axk_ddcp_line.h"

static char s_axk_buf_a[AXK_DDCP_LINE_MAX + 1U];
static char s_axk_buf_b[AXK_DDCP_LINE_MAX + 1U];

static char * volatile s_axk_rx_buf = s_axk_buf_a;      /**< 接收中缓冲 */
static char * volatile s_axk_rdy_buf = s_axk_buf_b;     /**< 待交付缓冲 */

static volatile uint16_t s_axk_rx_len;                  /**< 接收中长度 */
static volatile uint16_t s_axk_rdy_len;                 /**< 待交付长度 */
static volatile uint8_t  s_axk_rdy_flag;                /**< 1 = 有待交付行 */
static volatile uint8_t  s_axk_overflow;                /**< 1 = 当前行超长，丢弃至换行 */
static volatile uint32_t s_axk_rx_seq;                  /**< 接收字节计数，用于空闲判定 */
static volatile uint32_t s_axk_drop_cnt;                /**< 丢弃行计数 */

static uint8_t s_axk_line_inited;                       /**< 初始化标志 */
static axk_ddcp_line_handler_t s_axk_handler;           /**< 整行回调 */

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
 * @brief 丢弃当前半行
 *
 * @return void
 * @note  仅在中断或轮询中调用
 */
static void axk_ddcp_line_discard(void)
{
    s_axk_rx_len = 0U;
    s_axk_overflow = 0U;
    s_axk_drop_cnt++;
}

/**
 * @brief 初始化 USART2（115200 8N1）与接收中断
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 初始化成功
 * @note  PA2 = TX、PA3 = RX，与板上 EXT_TXD / EXT_RXD 对应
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

    USART_ITConfig(USART2, USART_IT_RXNE, ENABLE);

    nvic.NVIC_IRQChannel                   = USART2_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = 1U;
    nvic.NVIC_IRQChannelSubPriority        = 1U;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic);

    USART_Cmd(USART2, ENABLE);

    s_axk_rx_len   = 0U;
    s_axk_rdy_len  = 0U;
    s_axk_rdy_flag = 0U;
    s_axk_overflow = 0U;
    s_axk_rx_seq   = 0U;
    s_axk_drop_cnt = 0U;
    s_axk_line_inited = 1U;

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
    s_axk_handler = handler;

    return AXK_OK;
}

/**
 * @brief USART2 接收中断：逐字节组行
 *
 * @return void
 * @note  '\r' 直接忽略；'\n' 结束一行；超长行置溢出标志并丢弃至换行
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
        if (s_axk_overflow != 0U) {
            axk_ddcp_line_discard();
        } else {
            axk_ddcp_line_commit();
        }
        return;
    }
    if (byte == (uint8_t)'\r') {
        return;
    }
    if (s_axk_overflow != 0U) {
        return;
    }
    if (s_axk_rx_len >= AXK_DDCP_LINE_MAX) {
        s_axk_overflow = 1U;    /* 超限：丢弃整行，不截断交付 */
        return;
    }

    s_axk_rx_buf[s_axk_rx_len] = (char)byte;
    s_axk_rx_len++;
}

/**
 * @brief 原样发送一段数据（阻塞，等待发送完成）
 *
 * @param[in]  *data    数据指针，不可为空
 * @param[in]  len      字节数，0 表示不发送
 * @return     int32_t  操作状态
 *              - AXK_OK: 发送完成
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_STATE: 未初始化
 * @note  只在任务上下文调用；等待 TC 保证最后一个字节真正出线
 */
int32_t axk_ddcp_line_write(const char *data, uint16_t len)
{
    uint16_t idx;

    if (data == NULL) {
        return AXK_ERR_PARAM;
    }
    if (s_axk_line_inited == 0U) {
        return AXK_ERR_STATE;
    }

    for (idx = 0U; idx < len; idx++) {
        while (USART_GetFlagStatus(USART2, USART_FLAG_TXE) == RESET) {
        }
        USART_SendData(USART2, (uint16_t)(uint8_t)data[idx]);
    }

    while (USART_GetFlagStatus(USART2, USART_FLAG_TC) == RESET) {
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
 */
int32_t axk_ddcp_line_write_line(const char *text)
{
    uint16_t len = 0U;
    int32_t  ret;

    if (text == NULL) {
        return AXK_ERR_PARAM;
    }

    while ((text[len] != '\0') && (len <= AXK_DDCP_LINE_MAX)) {
        len++;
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
 *        连续 AXK_DDCP_IDLE_POLLS 次轮询没有新字节时，丢弃未完成的半行
 */
void axk_ddcp_line_poll(void)
{
    static uint32_t last_seq;
    static uint8_t  idle_polls;
    uint32_t        seq = s_axk_rx_seq;

    if (s_axk_rdy_flag != 0U) {
        uint16_t len = s_axk_rdy_len;
        char    *buf = s_axk_rdy_buf;

        /* 先处理再放开标志：处理期间到达的新行由中断丢弃，避免缓冲区被覆盖 */
        if (s_axk_handler != NULL) {
            s_axk_handler(buf, len);
        }
        s_axk_rdy_flag = 0U;
    }

    if (seq != last_seq) {
        last_seq = seq;
        idle_polls = 0U;
        return;
    }

    /* 无新字节：累计空闲轮询次数，达到门限则丢弃半行 */
    if (s_axk_rx_len > 0U) {
        if (idle_polls < AXK_DDCP_IDLE_POLLS) {
            idle_polls++;
        }
        if (idle_polls >= AXK_DDCP_IDLE_POLLS) {
            axk_ddcp_line_discard();
            idle_polls = 0U;
        }
    } else {
        idle_polls = 0U;
    }
}

/**
 * @brief 读取丢弃统计（超长或被覆盖的整行数）
 *
 * @return uint32_t 累计丢弃行数
 */
uint32_t axk_ddcp_line_drop_count(void)
{
    return s_axk_drop_cnt;
}
