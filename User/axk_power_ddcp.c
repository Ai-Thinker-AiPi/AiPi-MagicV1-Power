/**
 * @file    axk_power_ddcp.c
 * @brief   Power 板 DDCP 能力映射：8 条工具、只读状态/健康扩展、负载在位事件
 * @author  Ai-Thinker AiPi
 * @date    2026-12-14
 * @note    以 '{' 开头的行交 DDCP；其余交台架命令台，但正式构建 AXK_CONSOLE_ENABLE=0，
 *          非 JSON 行直接静默丢弃，不会回 ASCII。遥测读取只走快照 API；发送经 TX
 *          环形队列异步入队，不阻塞接收。
 */

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

#include "axk_power_ddcp.h"

#include "axk/comm/axk_ddcp_plugin.h"

#include "axk_clock.h"
#include "axk_console.h"
#include "axk_ddcp_line.h"
#include "axk_power_adc.h"
#include "axk_power_ch.h"
#include "axk_power_current.h"

/** @brief 能力表项数（协议层兼容上限 AXK_DDCP_TOOLS_MAX=8） */
#define AXK_DDCP_CAP_CNT    8U

static axk_ddcp_plugin_t s_axk_ddcp_plugin;     /**< 插件实例（仅总线任务访问） */

static volatile uint8_t  s_axk_plugged;         /**< 负载在位位图：状态任务写、总线任务读 */
static uint8_t           s_axk_plug_quiet[AXK_BOARD_CH_NUM];  /**< 连续低于拔出阈值的次数 */
static uint8_t           s_axk_plug_suppress;   /**< 主机tools/call刚开机通道：等待首帧加载不计插入(bit0~5) */
static volatile uint8_t  s_axk_evt_mask;        /**< 待上报事件位图（状态任务写，总线任务清） */
static volatile int16_t  s_axk_evt_val[AXK_BOARD_CH_NUM];  /**< 待上报事件值 */

#if (AXK_DEBUG_TRACE != 0U)
/** @brief 联调日志：最近一条收/发报文的截断副本（printf 只允许状态任务调用） */
#define AXK_DDCP_TRACE_LEN  32U
static char s_axk_tr_rx[AXK_DDCP_TRACE_LEN + 1U];
static char s_axk_tr_tx[AXK_DDCP_TRACE_LEN + 1U];
static volatile uint16_t s_axk_tr_rx_len;
static volatile uint16_t s_axk_tr_rx_full;
static volatile uint16_t s_axk_tr_tx_len;
static volatile uint16_t s_axk_tr_tx_full;
static volatile uint32_t s_axk_tr_seq;
static uint32_t s_axk_tr_done;

/**
 * @brief 记录一条报文副本（超长截断）
 *
 * @param[in]  *dst   目标缓冲，不可为空
 * @param[out] *len   实际记录长度，不可为空
 * @param[out] *full  原始长度，不可为空
 * @param[in]  *src   源数据，不可为空
 * @param[in]  n      源长度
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
#endif

/**
 * @brief 把 int32 电流钳到 int16 范围（DDCP 载荷只有 16 位）
 *
 * @param[in]  value  原值
 * @return     int16_t 钳位后的值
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
 * @brief 把通道写错误翻译为 DDCP 服务端错误
 *
 * @param[in] rc 驱动返回码（预期非 AXK_OK）
 * @return int32_t AXK_DDCP_E_APP_BUSY 或 AXK_DDCP_E_APP_FAULT
 */
static int32_t axk_ddcp_ch_error(int32_t rc)
{
    return (rc == AXK_ERR_BUSY) ? AXK_DDCP_E_APP_BUSY : AXK_DDCP_E_APP_FAULT;
}

/**
 * @brief 记一次主机tools/call造成的命令掩码变化，使控制电源不产生插拔误报
 *
 * @param[in] before 写入前的命令态掩码（bit0~5）
 * @param[in] after  写入后的命令态掩码（bit0~5）
 * @return void
 * @note 变更位立即静默清在位/待发事件/去抖计数；关断后poll不判在位。变为ON的通道置
 *       suppress位：后续首个完整快照若电流已>ON门限，只静默置位不报“接入”；若连续
 *       低电流确认无载则清除suppress，之后真正物理插拔仍按原门限上报。仅DDCP写回调调用，
 *       内部自动开机/标定路径不走这里，避免把正常上电误当主机控电。
 */
static void axk_ddcp_note_host_mask_change(uint8_t before, uint8_t after)
{
    uint8_t changed;
    uint8_t on_bits;
    uint8_t ch;
    uint8_t bit;

    before &= 0x3FU;
    after &= 0x3FU;
    changed = (uint8_t)(before ^ after);
    if (changed == 0U) {
        return;
    }
    on_bits = (uint8_t)(after & (uint8_t)~before);
    taskENTER_CRITICAL();
    s_axk_plugged &= (uint8_t)~changed;
    s_axk_evt_mask &= (uint8_t)~changed;
    for (ch = 0U; ch < AXK_BOARD_CH_NUM; ch++) {
        bit = (uint8_t)(1U << ch);
        if ((changed & bit) != 0U) {
            s_axk_plug_quiet[ch] = 0U;
        }
    }
    s_axk_plug_suppress = (uint8_t)(on_bits | (s_axk_plug_suppress & (uint8_t)~changed));
    taskEXIT_CRITICAL();
}

/**
 * @brief 单路开关的通用实现
 *
 * @param[in]  idx  通道下标 0~5
 * @param[in]  in   1 开 / 0 关
 * @param[out] *out 操作后的软件命令态掩码，不可为空
 * @return     int32_t AXK_OK / AXK_DDCP_E_APP_RANGE / AXK_DDCP_E_APP_BUSY / AXK_DDCP_E_APP_FAULT
 */
static int32_t axk_ddcp_set_ch(uint8_t idx, int16_t in, int16_t *out)
{
    int32_t rc;

    if ((in != 0) && (in != 1)) {
        return AXK_DDCP_E_APP_RANGE;        /* 合法请求但值越界：-32002 */
    }
    {
        uint8_t before = axk_power_ch_get_commanded_mask();
        uint8_t after;

        rc = axk_power_ch_set(idx, (uint8_t)in);
        if (rc != AXK_OK) {
            return axk_ddcp_ch_error(rc);   /* 校准忙返回 -32003，未初始化/失败 -32005 */
        }
        after = axk_power_ch_get_commanded_mask();
        axk_ddcp_note_host_mask_change(before, after);
        *out = (int16_t)after;
    }

    return AXK_OK;
}

/**
 * @brief 组装健康位图（纯只读，不改变任何状态）
 *
 * @return int16_t AXK_POWER_HEALTH_* 位图
 * @note  遥测新鲜度由 snapshot API 检查；ADC/校准状态用于区分“真 0 mA”和“尚未就绪”。
 */
static int16_t axk_ddcp_health(void)
{
    uint16_t health = 0U;
    int32_t  flg;
    axk_power_current_t snap;

    if (axk_clock_get_src() != AXK_CLOCK_SRC_HSE) {
        health |= (uint16_t)AXK_POWER_HEALTH_CLOCK_HSI;
    }
    if (axk_power_ch_usb_present() != 0U) {
        health |= (uint16_t)AXK_POWER_HEALTH_USB_PRESENT;
    }
    if (axk_power_current_is_calibrated() != 0U) {
        health |= (uint16_t)AXK_POWER_HEALTH_CAL_OK;
    }
    if (axk_power_current_get_snapshot(&snap, NULL) == AXK_OK) {
        health |= (uint16_t)AXK_POWER_HEALTH_TELEMETRY_OK;
    }
    if (axk_power_adc_is_ready() != 0U) {
        health |= (uint16_t)AXK_POWER_HEALTH_ADC_OK;
    }
    flg = axk_power_ch_get_fault();
    if (flg > 0) {
        health |= (uint16_t)AXK_POWER_HEALTH_U13_FAULT;
    }

    return (int16_t)health;
}

/**
 * @brief 能力 1.1：CH1 开关
 *
 * @param[in]  in   1=开 / 0=关
 * @param[out] *out 操作后的命令态掩码，不可为空
 * @return     int32_t 见 axk_ddcp_set_ch
 */
static int32_t axk_cap_ch1(int16_t in, int16_t *out)
{
    return axk_ddcp_set_ch(0U, in, out);
}
/**
 * @brief 能力 1.2：CH2 开关
 *
 * @param[in]  in   1=开 / 0=关
 * @param[out] *out 操作后的命令态掩码，不可为空
 * @return     int32_t 见 axk_ddcp_set_ch
 */
static int32_t axk_cap_ch2(int16_t in, int16_t *out)
{
    return axk_ddcp_set_ch(1U, in, out);
}
/**
 * @brief 能力 1.3：CH3 开关
 *
 * @param[in]  in   1=开 / 0=关
 * @param[out] *out 操作后的命令态掩码，不可为空
 * @return     int32_t 见 axk_ddcp_set_ch
 */
static int32_t axk_cap_ch3(int16_t in, int16_t *out)
{
    return axk_ddcp_set_ch(2U, in, out);
}
/**
 * @brief 能力 1.4：CH4 开关
 *
 * @param[in]  in   1=开 / 0=关
 * @param[out] *out 操作后的命令态掩码，不可为空
 * @return     int32_t 见 axk_ddcp_set_ch
 */
static int32_t axk_cap_ch4(int16_t in, int16_t *out)
{
    return axk_ddcp_set_ch(3U, in, out);
}
/**
 * @brief 能力 1.5：CH5 开关
 *
 * @param[in]  in   1=开 / 0=关
 * @param[out] *out 操作后的命令态掩码，不可为空
 * @return     int32_t 见 axk_ddcp_set_ch
 */
static int32_t axk_cap_ch5(int16_t in, int16_t *out)
{
    return axk_ddcp_set_ch(4U, in, out);
}
/**
 * @brief 能力 1.6：CH6 开关
 *
 * @param[in]  in   1=开 / 0=关
 * @param[out] *out 操作后的命令态掩码，不可为空
 * @return     int32_t 见 axk_ddcp_set_ch
 */
static int32_t axk_cap_ch6(int16_t in, int16_t *out)
{
    return axk_ddcp_set_ch(5U, in, out);
}

/**
 * @brief 能力 1.7：复用只读访问
 *
 * @param[in]  in  0~29；0~5 瞬时电流mA、6 U13故障、7 外部输入mV、8 负载在位位图、
 *                 9 命令态掩码、10 ADC满轨位图、11 健康位图、12~17 CH1~CH6滑动平均mA、
 *                 18~23 同一3s窗口最大值mA、24~29 同一窗口最小值mA
 * @param[out] *out 对应读数，不可为空
 * @return     int32_t AXK_OK / AXK_DDCP_E_APP_RANGE / AXK_DDCP_E_APP_FAULT
 * @note  电流/平均/外部ADC/在位图都要求快照成功且新鲜；电流/平均或外部ADC正满轨(Vout可能
 *        已达 ADC 3.3V 上限) 时返回 -32005，不把饱和码当真实值。读取命令态/健康/
 *        故障不需要遥测，因此采样任务暂时停摆也能诊断。
 */
static int32_t axk_cap_read(int16_t in, int16_t *out)
{
    axk_power_current_t snap;
    int32_t rc;
    int32_t flg;

    if ((in >= 0) && (in < (int16_t)AXK_CURRENT_CH_NUM)) {
        rc = axk_power_current_get_snapshot(&snap, NULL);
        if (rc != AXK_OK) {
            return AXK_DDCP_E_APP_FAULT;
        }
        if ((snap.overrange_mask & (uint8_t)(1U << (uint8_t)in)) != 0U) {
            return AXK_DDCP_E_APP_FAULT;
        }
        *out = axk_ddcp_clamp_i16(snap.ma[(uint8_t)in]);
        return AXK_OK;
    }
    if ((in >= (int16_t)AXK_POWER_READ_AVG_BASE) && (in <= (int16_t)AXK_POWER_READ_AVG_END)) {
        uint8_t ch = (uint8_t)(in - (int16_t)AXK_POWER_READ_AVG_BASE);
        rc = axk_power_current_get_snapshot(&snap, NULL);
        if (rc != AXK_OK) {
            return AXK_DDCP_E_APP_FAULT;
        }
        if ((snap.overrange_mask & (uint8_t)(1U << ch)) != 0U) {
            return AXK_DDCP_E_APP_FAULT;
        }
        *out = axk_ddcp_clamp_i16((int32_t)snap.ma_avg[ch]);
        return AXK_OK;
    }
    if ((in >= (int16_t)AXK_POWER_READ_MAX_BASE) && (in <= (int16_t)AXK_POWER_READ_MAX_END)) {
        uint8_t ch = (uint8_t)(in - (int16_t)AXK_POWER_READ_MAX_BASE);
        rc = axk_power_current_get_snapshot(&snap, NULL);
        if (rc != AXK_OK) {
            return AXK_DDCP_E_APP_FAULT;
        }
        if ((snap.overrange_mask & (uint8_t)(1U << ch)) != 0U) {
            return AXK_DDCP_E_APP_FAULT;
        }
        *out = axk_ddcp_clamp_i16((int32_t)snap.ma_max[ch]);
        return AXK_OK;
    }
    if ((in >= (int16_t)AXK_POWER_READ_MIN_BASE) && (in <= (int16_t)AXK_POWER_READ_MIN_END)) {
        uint8_t ch = (uint8_t)(in - (int16_t)AXK_POWER_READ_MIN_BASE);
        rc = axk_power_current_get_snapshot(&snap, NULL);
        if (rc != AXK_OK) {
            return AXK_DDCP_E_APP_FAULT;
        }
        if ((snap.overrange_mask & (uint8_t)(1U << ch)) != 0U) {
            return AXK_DDCP_E_APP_FAULT;
        }
        *out = axk_ddcp_clamp_i16((int32_t)snap.ma_min[ch]);
        return AXK_OK;
    }
    switch (in) {
    case AXK_POWER_READ_FAULT:
        flg = axk_power_ch_get_fault();
        if (flg < 0) {
            return AXK_DDCP_E_APP_FAULT;
        }
        *out = (int16_t)flg;
        return AXK_OK;
    case AXK_POWER_READ_EXP:
        rc = axk_power_current_get_snapshot(&snap, NULL);
        if (rc != AXK_OK) {
            return AXK_DDCP_E_APP_FAULT;
        }
        if ((snap.overrange_mask & AXK_CURRENT_EXP_OVERRANGE_BIT) != 0U) {
            return AXK_DDCP_E_APP_FAULT;
        }
        *out = axk_ddcp_clamp_i16((int32_t)snap.exp_input_mv);
        return AXK_OK;
    case AXK_POWER_READ_PLUGGED:
        rc = axk_power_current_get_snapshot(&snap, NULL);
        if (rc != AXK_OK) {
            return AXK_DDCP_E_APP_FAULT;
        }
        *out = (int16_t)axk_power_ddcp_plugged();
        return AXK_OK;
    case AXK_POWER_READ_MASK:
        *out = (int16_t)axk_power_ch_get_commanded_mask();
        return AXK_OK;
    case AXK_POWER_READ_OVERRANGE:
        rc = axk_power_current_get_snapshot(&snap, NULL);
        if (rc != AXK_OK) {
            return AXK_DDCP_E_APP_FAULT;
        }
        *out = (int16_t)snap.overrange_mask;
        return AXK_OK;
    case AXK_POWER_READ_HEALTH:
        *out = axk_ddcp_health();
        return AXK_OK;
    default:
        return AXK_DDCP_E_APP_RANGE;
    }
}

/**
 * @brief 能力 1.8：一次设置六路软件命令掩码
 *
 * @param[in]  in   0~63（bit0=CH1）
 * @param[out] *out 应用后的命令态掩码，不可为空
 * @return     int32_t AXK_OK / AXK_DDCP_E_APP_RANGE / AXK_DDCP_E_APP_BUSY / AXK_DDCP_E_APP_FAULT
 */
static int32_t axk_cap_mask(int16_t in, int16_t *out)
{
    int32_t rc;
    uint8_t before;
    uint8_t after;

    if ((in < 0) || (in > 63)) {
        return AXK_DDCP_E_APP_RANGE;
    }
    before = axk_power_ch_get_commanded_mask();
    rc = axk_power_ch_set_mask((uint32_t)in);
    if (rc != AXK_OK) {
        return axk_ddcp_ch_error(rc);
    }
    after = axk_power_ch_get_commanded_mask();
    axk_ddcp_note_host_mask_change(before, after);
    *out = (int16_t)after;

    return AXK_OK;
}

/**
 * @brief 能力表由共享头 AXK_POWER_DDCP_CAP_LIST 展开，显示名/量程/描述/working_current单一来源
 *
 * alias 是设备端显示名（power.ch1..6/read/mask）；wire协议 name 仍是 "1.1".."1.8"，不可混用。
 * working_current=20mA是用户提供的真实实测工作电流；详见 axk_power_ddcp_caps.h。
 */
#define AXK_POWER_DDCP_CAP_INIT(id, nm, kd, hmin, minv, hmax, maxv, unitv, descv, hwc, wcv, execv) \
    { .plugin_id = AXK_DDCP_PLUGIN_ID, .cap_id = (id), .alias = (nm), .exec = (execv), \
      .kind = (kd), .has_kind = 1U, .has_min = (hmin), .min = (minv), .has_max = (hmax), .max = (maxv), \
      .unit = (unitv), .desc = (descv), .has_working_current = (hwc), .working_current = (wcv) },
static const axk_ddcp_plugin_cap_t s_axk_caps[AXK_DDCP_CAP_CNT] = {
    AXK_POWER_DDCP_CAP_LIST(AXK_POWER_DDCP_CAP_INIT)
};
#undef AXK_POWER_DDCP_CAP_INIT

/**
 * @brief DDCP 发送回调：将一行（正文+换行）原子入 TX 队列
 *
 * @param[in] ctx 未使用
 * @param[in] *buf 正文（不含换行），不可为空
 * @param[in] len 字节数
 * @return    int32_t len 入队成功；-1 队列满/未初始化（插件计 errors，不阻塞接收）
 * @note  旧实现逐字节阻塞等待 TC，导致处理期间丢入站整行；现由 axk_ddcp_line_write_frame
 *        一次预留整帧并入队，TXE 中断后台发送。此函数不再改写/截断 buf。
 */
static int32_t axk_power_ddcp_write(void *ctx, const uint8_t *buf, uint16_t len)
{
    (void)ctx;

#if (AXK_DEBUG_TRACE != 0U)
    axk_ddcp_trace_rec(s_axk_tr_tx, &s_axk_tr_tx_len, &s_axk_tr_tx_full, (const char *)buf, len);
    s_axk_tr_seq++;
#endif
    if (axk_ddcp_line_write_frame((const char *)buf, len) != AXK_OK) {
        return -1;
    }

    return (int32_t)len;
}

/**
 * @brief 插件总线整行分发：JSON 走 DDCP，其他只在台架构建交命令台
 *
 * @param[in] *line 行内容，不可为空
 * @param[in] len   行长度
 * @return    void
 * @note  正式构建 AXK_CONSOLE_ENABLE=0 时，非 '{' 行直接丢弃，绝不回 ASCII。
 */
static void axk_power_ddcp_on_line(const char *line, uint16_t len)
{
    const char *p;

    if ((line == NULL) || (len == 0U)) {
        return;
    }
#if (AXK_DEBUG_TRACE != 0U)
    axk_ddcp_trace_rec(s_axk_tr_rx, &s_axk_tr_rx_len, &s_axk_tr_rx_full, line, len);
    s_axk_tr_seq++;
#endif

    p = line;
    while ((*p == ' ') || (*p == '\t')) {
        p++;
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
 * @brief 初始化 DDCP 插件并注册整行分发
 *
 * @return int32_t AXK_OK / AXK_ERROR / AXK_ERR_STATE
 * @note  必须在 axk_ddcp_line_init 与驱动初始化之后调用。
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
 * @brief 把最近一条收/发报文打到日志（仅 AXK_DEBUG_TRACE!=0 时存在；状态任务调用）
 *
 * @return void
 */
void axk_power_ddcp_dump_trace(void)
{
#if (AXK_DEBUG_TRACE != 0U)
    static char s_axk_dump_rx[AXK_DDCP_TRACE_LEN + 1U];
    static char s_axk_dump_tx[AXK_DDCP_TRACE_LEN + 1U];
    uint16_t rl;
    uint16_t tl;

    if (s_axk_tr_seq == s_axk_tr_done) {
        return;
    }

    taskENTER_CRITICAL();
    (void)memcpy(s_axk_dump_rx, s_axk_tr_rx, AXK_DDCP_TRACE_LEN + 1U);
    (void)memcpy(s_axk_dump_tx, s_axk_tr_tx, AXK_DDCP_TRACE_LEN + 1U);
    rl = s_axk_tr_rx_len;
    tl = s_axk_tr_tx_len;
    s_axk_tr_done = s_axk_tr_seq;
    taskEXIT_CRITICAL();

    printf("[BUS] rx %uB%s: %s\r\n", (unsigned)rl,
           (s_axk_tr_rx_full > AXK_DDCP_TRACE_LEN) ? "(截断)" : "", s_axk_dump_rx);
    printf("[BUS] tx %uB%s: %s\r\n", (unsigned)tl,
           (s_axk_tr_tx_full > AXK_DDCP_TRACE_LEN) ? "(截断)" : "", s_axk_dump_tx);
#endif
}

/**
 * @brief 读取 DDCP 统计（用于 USART1 日志）
 *
 * @param[out] *req   可空；已处理请求数
 * @param[out] *err   可空；坏行/应答失败数
 * @param[out] *ready 可空；是否收到 notifications/initialized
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
 * @brief 检测负载在位边沿并挂起事件（只对主机已开出/自动上电的通道判在位）
 *
 * @param[in] *ma 六路电流 mA 数组，不可为空
 * @return void
 * @note  >7 mA 立即置“在位”，<5 mA 连续2次(约0.5 s)才清“在位”，5~7mA保持。命令OFF的通道
 *        不据此报插入/拔出：主机tools/call关断时状态已静默清除；tools/call开机后首帧由
 *        s_axk_plug_suppress抑制插入事件（有载静默置在位，确认空载则撤销抑制，后续真实
 *        插拔恢复上报）。这样主机控制电源不产生插入/拔出事件。
 *        状态任务与总线任务通过临界区共享状态；每次边沿写evt_val/evt_mask，握手前保留补发。
 */
void axk_power_ddcp_poll_plugs(const int32_t *ma)
{
    uint8_t ch;
    uint8_t bit;
    uint8_t commanded;

    if (ma == NULL) {
        return;
    }

    taskENTER_CRITICAL();
    commanded = axk_power_ch_get_commanded_mask() & 0x3FU;
    for (ch = 0U; ch < AXK_BOARD_CH_NUM; ch++) {
        bit = (uint8_t)(1U << ch);

        if ((commanded & bit) == 0U) {
            /* 通道由主机/系统关断：不把命令关断或关断期间无电流当作拔出/插入。 */
            s_axk_plugged &= (uint8_t)~bit;
            s_axk_evt_mask &= (uint8_t)~bit;
            s_axk_plug_quiet[ch] = 0U;
            s_axk_plug_suppress &= (uint8_t)~bit;
            continue;
        }

        if ((s_axk_plug_suppress & bit) != 0U) {
            /* 主机刚开通道：有载静默置位；连续低确认无载后清除抑制，后续物理插拔照常报。 */
            if (ma[ch] > (int32_t)AXK_PLUG_ON_MA) {
                s_axk_plug_quiet[ch] = 0U;
                s_axk_plugged |= bit;
                s_axk_plug_suppress &= (uint8_t)~bit;
            } else if (ma[ch] < (int32_t)AXK_PLUG_OFF_MA) {
                if (s_axk_plug_quiet[ch] < AXK_PLUG_QUIET) {
                    s_axk_plug_quiet[ch]++;
                }
                if (s_axk_plug_quiet[ch] >= AXK_PLUG_QUIET) {
                    s_axk_plug_quiet[ch] = 0U;
                    s_axk_plug_suppress &= (uint8_t)~bit;
                }
            } else {
                s_axk_plug_quiet[ch] = 0U;
            }
            continue;
        }

        if (ma[ch] > (int32_t)AXK_PLUG_ON_MA) {
            s_axk_plug_quiet[ch] = 0U;
            if ((s_axk_plugged & bit) == 0U) {
                s_axk_plugged |= bit;
                s_axk_evt_val[ch] = 1;
                s_axk_evt_mask |= bit;
            }
        } else if ((s_axk_plugged & bit) != 0U) {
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
                s_axk_evt_val[ch] = 0;
                s_axk_evt_mask |= bit;
            }
        } else {
            s_axk_plug_quiet[ch] = 0U;
        }
    }
    taskEXIT_CRITICAL();
}

/**
 * @brief 把挂起事件送入异步发送队列（总线任务每轮一条）
 *
 * @return void
 * @note  plugin_send_event 现在只入 TX 队列不阻塞；成功才清 bit，队列满返回错误则下轮
 *        重试。未握手前不发送但保留位图，握手后自动补发当前在位。
 */
void axk_power_ddcp_service(void)
{
    uint8_t ch;
    uint8_t bit;

    if (s_axk_ddcp_plugin.initialized == 0U) {
        return;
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
            s_axk_evt_mask &= (uint8_t)~bit;
            taskEXIT_CRITICAL();
        }
        return;
    }
}

/**
 * @brief 读取六路负载在位位图
 *
 * @return uint8_t bit0..5=CH1..CH6 1=负载在位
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
 * @param[in] cap_id 能力编号
 * @param[in] value  事件值
 * @return int32_t AXK_OK / AXK_ERROR
 * @note 仅允许在总线任务上下文调用（插件实例非重入）。
 */
int32_t axk_power_ddcp_send_event(uint8_t cap_id, int16_t value)
{
    return axk_ddcp_plugin_send_event(&s_axk_ddcp_plugin, AXK_DDCP_PLUGIN_ID, cap_id, value);
}
