/**
 * @file    axk_power_ddcp.c
 * @brief   Power 板的 DDCP 能力映射（8 条：六路开关 + 复用读 + 掩码）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 * @note    电流只读状态任务的遥测快照，不在这里驱动 ADC（避免与采样任务抢 ADC1）；
 *          以 '{' 开头的行交给 DDCP，其余行交给台架命令台（过渡期并存）
 */

#include "FreeRTOS.h"
#include "task.h"

#include <string.h>

#include "axk_power_ddcp.h"

#include "axk/comm/axk_ddcp_plugin.h"

#include "axk_console.h"
#include "axk_ddcp_line.h"
#include "axk_power_ch.h"
#include "axk_power_current.h"

/** @brief 能力表项数 */
#define AXK_DDCP_CAP_CNT    8U      /* 协议层上限 AXK_DDCP_TOOLS_MAX = 8，超过会被静默截断 */

static axk_ddcp_plugin_t s_axk_ddcp_plugin;     /**< 插件实例 */

static volatile uint8_t  s_axk_plugged;         /**< 插拔位图：1 = 该路有设备接入（状态任务写、总线任务读） */
static uint8_t           s_axk_plug_quiet[AXK_BOARD_CH_NUM];  /**< 连续低于拔出阈值的采样次数（去抖） */
static volatile uint8_t  s_axk_evt_mask;        /**< 待上报事件位图 */
static volatile int16_t  s_axk_evt_val[AXK_BOARD_CH_NUM];  /**< 待上报事件值 */

/** @brief 联调日志：最近一条收/发报文的截断副本（printf 只允许状态任务调用） */
#define AXK_DDCP_TRACE_LEN  96U
static char s_axk_tr_rx[AXK_DDCP_TRACE_LEN + 1U];
static char s_axk_tr_tx[AXK_DDCP_TRACE_LEN + 1U];
static volatile uint16_t s_axk_tr_rx_len;
static volatile uint16_t s_axk_tr_rx_full;  /**< 真实长度（可能大于截断后的显示长度） */
static volatile uint16_t s_axk_tr_tx_len;
static volatile uint16_t s_axk_tr_tx_full;
static volatile uint32_t s_axk_tr_seq;
static uint32_t s_axk_tr_done;

/**
 * @brief 记录一条报文副本（超长截断）
 *
 * @param[in]  *dst  目标缓冲，不可为空
 * @param[out] *len  实际记录长度，不可为空
 * @param[in]  *src  源数据，不可为空
 * @param[in]  n     源长度
 * @return     void
 */
static void axk_ddcp_trace_rec(char *dst, volatile uint16_t *len, volatile uint16_t *full,
                               const char *src, uint16_t n)
{
    uint16_t k = (n > AXK_DDCP_TRACE_LEN) ? AXK_DDCP_TRACE_LEN : n;

    (void)memcpy(dst, src, k);
    dst[k] = '\0';
    *len  = k;
    *full = n;
}

/**
 * @brief 把 int32 电流钳到 int16 范围（DDCP 载荷只有 16 位）
 *
 * @param[in]  value    原值
 * @return     int16_t  钳位后的值
 */
static int16_t axk_ddcp_clamp_i16(int32_t value)
{
    if (value > 32767) {
        return 32767;
    }
    if (value < -32768) {
        return -32768;
    }

    return (int16_t)value;
}

/**
 * @brief 单路开关的通用实现
 *
 * @param[in]  idx      通道下标 0~5
 * @param[in]  in       1 开 / 0 关
 * @param[out] *out     操作后的通道掩码，不可为空
 * @return     int32_t  AXK_OK / AXK_ERROR
 */
static int32_t axk_ddcp_set_ch(uint8_t idx, int16_t in, int16_t *out)
{
    if ((in != 0) && (in != 1)) {
        return AXK_DDCP_E_APP_RANGE;        /* 合法请求但值越界：-32002 */
    }
    if (axk_power_ch_set(idx, (uint8_t)in) != AXK_OK) {
        return AXK_DDCP_E_APP_FAULT;        /* 驱动未初始化：-32005 */
    }

    *out = (int16_t)axk_power_ch_get_mask();

    return AXK_OK;
}

/**
 * @brief 单路电流的通用实现（只读遥测快照）
 *
 * @param[in]  idx      通道下标 0~5
 * @param[out] *out     电流 mA，不可为空
 * @return     int32_t  AXK_OK
 */
static int32_t axk_ddcp_get_cur(uint8_t idx, int16_t *out)
{
    if (g_axk_telemetry_cnt == 0UL) {
        return AXK_DDCP_E_APP_FAULT;        /* 还没采到第一帧：让主机重试，而不是回 0 mA */
    }

    *out = axk_ddcp_clamp_i16(g_axk_telemetry.ma[idx]);

    return AXK_OK;
}

/**
 * @brief 能力 1.1：CH1 开关
 * @param[in] in 1=开 / 0=关；@param[out] *out 掩码
 * @return int32_t AXK_OK / AXK_ERROR
 */
static int32_t axk_cap_ch1(int16_t in, int16_t *out)
{
    return axk_ddcp_set_ch(0U, in, out);
}

/**
 * @brief 能力 1.2：CH2 开关
 * @param[in] in 1=开 / 0=关；@param[out] *out 掩码
 * @return int32_t AXK_OK / AXK_ERROR
 */
static int32_t axk_cap_ch2(int16_t in, int16_t *out)
{
    return axk_ddcp_set_ch(1U, in, out);
}

/**
 * @brief 能力 1.3：CH3 开关
 * @param[in] in 1=开 / 0=关；@param[out] *out 掩码
 * @return int32_t AXK_OK / AXK_ERROR
 */
static int32_t axk_cap_ch3(int16_t in, int16_t *out)
{
    return axk_ddcp_set_ch(2U, in, out);
}

/**
 * @brief 能力 1.4：CH4 开关
 * @param[in] in 1=开 / 0=关；@param[out] *out 掩码
 * @return int32_t AXK_OK / AXK_ERROR
 */
static int32_t axk_cap_ch4(int16_t in, int16_t *out)
{
    return axk_ddcp_set_ch(3U, in, out);
}

/**
 * @brief 能力 1.5：CH5 开关
 * @param[in] in 1=开 / 0=关；@param[out] *out 掩码
 * @return int32_t AXK_OK / AXK_ERROR
 */
static int32_t axk_cap_ch5(int16_t in, int16_t *out)
{
    return axk_ddcp_set_ch(4U, in, out);
}

/**
 * @brief 能力 1.6：CH6 开关
 * @param[in] in 1=开 / 0=关；@param[out] *out 掩码
 * @return int32_t AXK_OK / AXK_ERROR
 */
static int32_t axk_cap_ch6(int16_t in, int16_t *out)
{
    return axk_ddcp_set_ch(5U, in, out);
}

/**
 * @brief 能力 1.7：复用读（电流 / 故障 / 外部 ADC）
 *
 * @param[in]  in       0~5 = 读 CH1~CH6 电流（mA）；6 = 读 U13 故障标志；7 = 读外部 ADC（mV）
 * @param[out] *out     对应读数，不可为空
 * @return     int32_t  AXK_OK / AXK_ERROR（索引越界）
 * @note  一个能力复用一个入参，是因为协议层能力数上限为 8（AXK_DDCP_TOOLS_MAX）
 */
static int32_t axk_cap_read(int16_t in, int16_t *out)
{
    if ((in >= 0) && (in < (int16_t)AXK_CURRENT_CH_NUM)) {
        return axk_ddcp_get_cur((uint8_t)in, out);
    }
    if (in == 6) {
        int32_t flg = axk_power_ch_get_fault();

        if (flg < 0) {
            return AXK_DDCP_E_APP_FAULT;    /* 驱动未初始化时返回 -6，不能当故障值回给主机 */
        }
        *out = (int16_t)flg;
        return AXK_OK;
    }
    if (in == 7) {
        *out = axk_ddcp_clamp_i16((int32_t)g_axk_telemetry.exp_input_mv);
        return AXK_OK;
    }
    if (in == 8) {
        *out = (int16_t)axk_power_ddcp_plugged();   /* 六路插拔位图 */
        return AXK_OK;
    }

    return AXK_DDCP_E_APP_RANGE;            /* read 的索引只接受 0~8 */
}

/**
 * @brief 能力 1.8：一次设置六路掩码
 *
 * @param[in]  in       0~63（bit0=CH1）
 * @param[out] *out     操作后的掩码，不可为空
 * @return     int32_t  AXK_OK / AXK_ERROR
 */
static int32_t axk_cap_mask(int16_t in, int16_t *out)
{
    if ((in < 0) || (in > 63)) {
        return AXK_DDCP_E_APP_RANGE;
    }
    if (axk_power_ch_set_mask((uint32_t)in) != AXK_OK) {
        return AXK_DDCP_E_APP_FAULT;
    }

    *out = (int16_t)axk_power_ch_get_mask();

    return AXK_OK;
}

/**
 * @brief 能力表：plugin_id=1，cap_id 1..8（协议层上限 8 条）
 *
 * @note  1.1~1.6 六路开关；1.7 复用读（0~5 电流、6 故障、7 外部 ADC）；1.8 掩码
 */
static const axk_ddcp_plugin_cap_t s_axk_caps[AXK_DDCP_CAP_CNT] = {
    { AXK_DDCP_PLUGIN_ID, 1U, "ch1 on/off", axk_cap_ch1  },
    { AXK_DDCP_PLUGIN_ID, 2U, "ch2 on/off", axk_cap_ch2  },
    { AXK_DDCP_PLUGIN_ID, 3U, "ch3 on/off", axk_cap_ch3  },
    { AXK_DDCP_PLUGIN_ID, 4U, "ch4 on/off", axk_cap_ch4  },
    { AXK_DDCP_PLUGIN_ID, 5U, "ch5 on/off", axk_cap_ch5  },
    { AXK_DDCP_PLUGIN_ID, 6U, "ch6 on/off", axk_cap_ch6  },
    { AXK_DDCP_PLUGIN_ID, 7U, "read 0-8", axk_cap_read },
    { AXK_DDCP_PLUGIN_ID, 8U, "mask 0-63", axk_cap_mask },
};

/**
 * @brief DDCP 发送回调：把一行报文写到插件总线
 *
 * @param[in] ctx 未使用
 * @param[in] *buf 报文正文（不含换行），不可为空
 * @param[in] len 字节数
 * @return    int32_t 发送长度；< 0 表示失败
 * @note  由 axk_ddcp_plugin 在成行时同步调用，必须补 '\n'
 */
static int32_t axk_power_ddcp_write(void *ctx, const uint8_t *buf, uint16_t len)
{
    (void)ctx;

    axk_ddcp_trace_rec(s_axk_tr_tx, &s_axk_tr_tx_len, &s_axk_tr_tx_full, (const char *)buf, len);
    s_axk_tr_seq++;                      /* 主动上报（事件）也要触发一次打印 */

    if (axk_ddcp_line_write((const char *)buf, len) != AXK_OK) {
        return -1;
    }
    if (axk_ddcp_line_write("\n", 1U) != AXK_OK) {
        return -1;
    }

    return (int32_t)len;
}

/**
 * @brief 插件总线整行分发：JSON 走 DDCP，其余走台架命令台
 *
 * @param[in] *line 行内容，不可为空
 * @param[in] len   行长度
 * @return    void
 * @note  过渡期并存：接 DDCP 客户端时用 JSON，台架时用 ASCII 命令；
 *        正式交付前应把台架命令台关掉（AXK_CONSOLE_ENABLE=0）
 */
static void axk_power_ddcp_on_line(const char *line, uint16_t len)
{
    const char *p;

    if ((line == NULL) || (len == 0U)) {
        return;                             /* 空行/空指针：既不记录也不分发 */
    }
    axk_ddcp_trace_rec(s_axk_tr_rx, &s_axk_tr_rx_len, &s_axk_tr_rx_full, line, len);
    s_axk_tr_seq++;

    p = line;
    while ((*p == ' ') || (*p == '\t')) {
        p++;                                /* 容忍前导空白，避免把合法 JSON 打给命令台 */
    }

    if (*p == '{') {
        (void)axk_ddcp_plugin_feed(&s_axk_ddcp_plugin, (const uint8_t *)p,
                                   (uint32_t)(len - (uint16_t)(p - line)));
        (void)axk_ddcp_plugin_feed(&s_axk_ddcp_plugin, (const uint8_t *)"\n", 1U);
        return;
    }

    axk_console_handle_line(line, len);
}

/**
 * @brief 初始化 DDCP 插件并接管插件总线
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 初始化成功
 *              - AXK_ERROR: 能力表或回调非法
 * @note  必须在 axk_ddcp_line_init() 与各驱动初始化之后调用
 */
int32_t axk_power_ddcp_init(void)
{
    int32_t rc;

    rc = axk_ddcp_plugin_init(&s_axk_ddcp_plugin, s_axk_caps, AXK_DDCP_CAP_CNT,
                              axk_power_ddcp_write, NULL,
                              AXK_DDCP_SERVER_NAME, AXK_DDCP_SERVER_VER);
    if (rc != AXK_OK) {
        return rc;
    }

    return axk_ddcp_line_set_handler(axk_power_ddcp_on_line);
}

/**
 * @brief 把最近一条收/发报文打到日志
 *
 * @return void
 * @note  由状态任务调用：printf 不可重入，必须只有一个任务在打印
 */
void axk_power_ddcp_dump_trace(void)
{
    static char s_axk_dump_rx[AXK_DDCP_TRACE_LEN + 1U];   /* 放静态区，省状态任务栈 194 B */
    static char s_axk_dump_tx[AXK_DDCP_TRACE_LEN + 1U];
    char       *rx = s_axk_dump_rx;
    char       *tx = s_axk_dump_tx;
    uint16_t    rl;
    uint16_t    tl;

    if (s_axk_tr_seq == s_axk_tr_done) {
        return;
    }

    taskENTER_CRITICAL();
    (void)memcpy(rx, s_axk_tr_rx, AXK_DDCP_TRACE_LEN + 1U);   /* 注意：rx 是指针，不能 sizeof(rx) */
    (void)memcpy(tx, s_axk_tr_tx, AXK_DDCP_TRACE_LEN + 1U);
    rl = s_axk_tr_rx_len;
    tl = s_axk_tr_tx_len;
    s_axk_tr_done = s_axk_tr_seq;
    taskEXIT_CRITICAL();

    printf("[BUS] rx %uB%s: %s\r\n", (unsigned)rl,
           (s_axk_tr_rx_full > AXK_DDCP_TRACE_LEN) ? "(截断)" : "", rx);
    printf("[BUS] tx %uB%s: %s\r\n", (unsigned)tl,
           (s_axk_tr_tx_full > AXK_DDCP_TRACE_LEN) ? "(截断)" : "", tx);
}

/**
 * @brief 读取 DDCP 统计（联调时看总线是否真有报文进来）
 *
 * @param[out] *req     已处理请求数，可空
 * @param[out] *err     应答失败/坏行数，可空
 * @param[out] *ready   是否已收到 notifications/initialized，可空
 * @return     void
 */
void axk_power_ddcp_get_stats(uint32_t *req, uint32_t *err, uint8_t *ready)
{
    if (req != NULL) {
        *req = s_axk_ddcp_plugin.requests;
    }
    if (err != NULL) {
        *err = s_axk_ddcp_plugin.errors;
    }
    if (ready != NULL) {
        *ready = s_axk_ddcp_plugin.initialized;
    }
}

/**
 * @brief 检测插拔边沿并挂起事件
 *
 * @param[in] *ma 六路电流 mA 数组，不可为空
 * @return void
 * @note 门限带滞回：>7 mA 判接入、<5 mA 判拔出，避免临界值抖动刷事件
 */
void axk_power_ddcp_poll_plugs(const int32_t *ma)
{
    uint8_t ch;
    uint8_t bit;

    if (ma == NULL) {
        return;
    }

    taskENTER_CRITICAL();
    for (ch = 0U; ch < AXK_BOARD_CH_NUM; ch++) {
        bit = (uint8_t)(1U << ch);

        if (ma[ch] > (int32_t)AXK_PLUG_ON_MA) {
            /* 超过门限立刻判为接入并上报（不做延迟） */
            s_axk_plug_quiet[ch] = 0U;
            if ((s_axk_plugged & bit) == 0U) {
                s_axk_plugged |= bit;
                if (s_axk_ddcp_plugin.initialized != 0U) {
                    s_axk_evt_val[ch] = 1;
                    s_axk_evt_mask |= bit;
                }
            }
        } else if ((s_axk_plugged & bit) != 0U) {
            /* 已接入：只有低于 OFF 门限才累计；5~7 mA 属滞回带，保持接入且清零 */
            if (ma[ch] < (int32_t)AXK_PLUG_OFF_MA) {
                if (s_axk_plug_quiet[ch] < AXK_PLUG_QUIET) {
                    s_axk_plug_quiet[ch]++;
                }
            } else {
                s_axk_plug_quiet[ch] = 0U;
            }
            if (s_axk_plug_quiet[ch] >= AXK_PLUG_QUIET) {
                s_axk_plug_quiet[ch] = 0U;
                s_axk_plugged &= (uint8_t)~bit;
                if (s_axk_ddcp_plugin.initialized != 0U) {
                    s_axk_evt_val[ch] = 0;
                    s_axk_evt_mask |= bit;
                }
            }
        } else {
            s_axk_plug_quiet[ch] = 0U;
        }
    }
    taskEXIT_CRITICAL();
}

/**
 * @brief 把挂起的事件发出去（总线任务每轮调用，一次一条）
 *
 * @return void
 * @note 插件实例由总线任务独占，事件不能从状态任务直接发（会与解析共用同一块行缓冲）
 */
void axk_power_ddcp_service(void)
{
    uint8_t ch;
    uint8_t bit;

    if (s_axk_ddcp_plugin.initialized == 0U) {
        return;                             /* 未握手：先不主动上报，避免主机把事件当协议错误 */
    }
    if (s_axk_evt_mask == 0U) {
        return;
    }

    for (ch = 0U; ch < AXK_BOARD_CH_NUM; ch++) {
        int16_t val;

        bit = (uint8_t)(1U << ch);
        taskENTER_CRITICAL();
        if ((s_axk_evt_mask & bit) == 0U) {
            taskEXIT_CRITICAL();
            continue;
        }
        val = s_axk_evt_val[ch];
        taskEXIT_CRITICAL();

        if (axk_ddcp_plugin_send_event(&s_axk_ddcp_plugin, AXK_DDCP_PLUGIN_ID,
                                       (uint8_t)(ch + 1U), val) == AXK_OK) {
            taskENTER_CRITICAL();
            s_axk_evt_mask &= (uint8_t)~bit;    /* 只有发成功才出队，失败下一轮重试 */
            taskEXIT_CRITICAL();
        }
        return;                                  /* 一次一条，别长时间占总线 */
    }
}

/**
 * @brief 读取六路插拔位图
 *
 * @return uint8_t bit0..bit5 = CH1..CH6，1 = 有设备接入
 */
uint8_t axk_power_ddcp_plugged(void)
{
    uint8_t map;

    taskENTER_CRITICAL();
    map = s_axk_plugged;
    taskEXIT_CRITICAL();

    return map;
}

/**
 * @brief 上报一条事件（通道状态变化等）
 *
 * @param[in]  cap_id   能力编号
 * @param[in]  value    事件值
 * @return     int32_t  AXK_OK / AXK_ERROR
 * @note  频率需 ≤10 Hz，只在状态变化时发
 */
int32_t axk_power_ddcp_send_event(uint8_t cap_id, int16_t value)
{
    return axk_ddcp_plugin_send_event(&s_axk_ddcp_plugin, AXK_DDCP_PLUGIN_ID, cap_id, value);
}
