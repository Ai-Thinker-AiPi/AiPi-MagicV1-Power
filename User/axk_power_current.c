/**
 * @file    axk_power_current.c
 * @brief   电流驱动实现：零漂校准、过采样原码、INA180 物理量换算与原子遥测
 * @author  Ai-Thinker AiPi
 * @date    2026-12-14
 */

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

#include "axk_power_adc.h"
#include "axk_power_ch.h"
#include "axk_power_current.h"
#include "axk_power_math.h"

axk_power_current_t g_axk_telemetry;             /**< 最近一次采样（供 SWD 观察，读取须走快照 API） */
volatile uint32_t g_axk_telemetry_cnt;           /**< 成功发布计数，SWD 心跳用 */

static uint32_t s_axk_zero_q16[AXK_CURRENT_CH_NUM]; /**< 每路零电流平均 ADC 码（Q16） */
/**
 * @brief 每通道系统级线性校准（2026-12-15，当前测试板恒流负载四点标定）
 *
 * 点：14mA / 40mA / 200mA / 1500mA。方法：每通道四点做普通最小二乘 `I_true=a*I_raw+b`。
 * 仅当 CMake 显式开启 AXK_POWER_BENCH_CALIBRATION=ON 才编入这组本板台架系数；
 * 正式默认 OFF（全0恒等映射，只使用规格书公式与通用零点）。换板必须重新标定，不得直接套用。
 */
#if (AXK_POWER_BENCH_CALIBRATION != 0U)
typedef struct {
    int32_t gain_ppm;
    int32_t offset_ua;
} axk_cur_cal_t;
static const axk_cur_cal_t s_axk_cur_cal[AXK_CURRENT_CH_NUM] = {
    { -3110,    -4 },   /* CH1 */
    { -2235,   776 },   /* CH2 */
    { -4024,  3305 },   /* CH3 */
    { -2227, -1478 },   /* CH4 */
    {  -231,   378 },   /* CH5 */
    {   686, -1321 }    /* CH6 */
};
/** @brief 各通道14mA标定节点的原始µA（由恒流14mA实测固件均值得到） */
static const uint16_t s_axk_cur_raw_knee_ua[AXK_CURRENT_CH_NUM] = {
    13975U, 13021U, 10683U, 15252U, 13620U, 15336U
};
/** @brief 各通道14mA节点在拟合直线上的校准µA（与零点连线，保证低端0→0且节点连续） */
static const uint16_t s_axk_cur_cal_knee_ua[AXK_CURRENT_CH_NUM] = {
    13928U, 13768U, 13945U, 13740U, 13995U, 14026U
};
#endif
static volatile uint8_t s_axk_cal_req;          /**< 1=有待执行的零漂校准请求 */
static uint8_t s_axk_cur_inited;                /**< 校准有效标志 */
static TickType_t s_axk_snapshot_tick;          /**< 最新发布时的 tick */
/* 常规滑动平均：每路最近12个有效快照的mA=3s@4Hz（uint16足够：12位ADC满轨≤约3.3A）。 */
static uint16_t s_axk_ma_hist[AXK_CURRENT_CH_NUM][AXK_CURRENT_AVG_WINDOW];
static uint32_t s_axk_ma_sum[AXK_CURRENT_CH_NUM];
static uint8_t  s_axk_ma_pos[AXK_CURRENT_CH_NUM];
static uint8_t  s_axk_ma_fill[AXK_CURRENT_CH_NUM];

/**
 * @brief 把四舍五入的微伏值转成饱和的毫伏（uint16）
 *
 * @param[in] uv 微伏（应 >=0）
 * @return uint16_t 毫伏，超过 65535 饱和
 */
static uint16_t axk_cur_uv_to_mv(uint32_t uv)
{
    uint32_t mv = (uv + 500UL) / 1000UL;

    return (mv > 0xFFFFUL) ? 0xFFFFU : (uint16_t)mv;
}

/**
 * @brief 把微安的带符号电流换算为整数 mA（负值归零）
 *
 * @param[in] ua 由 Q16 码差换算出的电流（µA）
 * @return int32_t 0 或四舍五入后的 mA
 */
static int32_t axk_cur_ua_to_ma(int32_t ua)
{
    uint32_t positive;

    if (ua <= 0) {
        return 0;
    }
    positive = ((uint32_t)ua + 500UL) / 1000UL;

    return (positive > 0x7FFFFFFFUL) ? 0x7FFFFFFF : (int32_t)positive;
}

/**
 * @brief 把 Q16 平均 ADC 码换算为平均码（四舍五入）
 *
 * @param[in] mean_q16 Q16 平均码
 * @return uint16_t 12 位平均码
 */
static uint16_t axk_cur_mean_q16_to_code(uint32_t mean_q16)
{
    uint32_t code = (mean_q16 + (AXK_POWER_MATH_Q16_ONE / 2U)) >> 16;

    return (code > AXK_BOARD_ADC_MAX_CODE) ? (uint16_t)AXK_BOARD_ADC_MAX_CODE : (uint16_t)code;
}

/**
 * @brief 申请/持有通道校准锁并执行一次全零漂采集
 *
 * @return int32_t AXK_OK / AXK_ERR_STATE / AXK_ERR_TIMEOUT / AXK_ERR_RANGE / AXK_ERR_BUSY
 * @note  先拿锁再全采；偏移存临时数组，全部成功后统一提交，任何失败不写旧值。
 *        锁期间 pwr_bus 的通道命令被拒绝，保证零漂不会采到负载电流。
 */
int32_t axk_power_current_calibrate(void)
{
    uint32_t sum;
    uint32_t mean_q16;
    uint16_t kept;
    uint16_t mv;
    int32_t  uv;
    int32_t  rc;
    uint8_t  sat;
    uint8_t  temp_ok = 1U;
    uint8_t  ch;
    uint32_t temp_zero[AXK_CURRENT_CH_NUM];

    if (axk_power_adc_is_ready() == 0U) {
        return AXK_ERR_STATE;
    }
    if (axk_power_ch_is_ready() == 0U) {
        return AXK_ERR_STATE;
    }

    rc = axk_power_ch_lock_for_calibration();
    if (rc != AXK_OK) {
        return rc;
    }

    for (ch = 0U; ch < AXK_CURRENT_CH_NUM; ch++) {
        rc = axk_power_adc_read_trimmed(ch, AXK_CURRENT_CAL_CNT, &sum, &kept, &sat);
        if (rc != AXK_OK) {
            temp_ok = 0U;
            break;
        }
        if (sat != 0U) {
            rc = AXK_ERR_RANGE;
            temp_ok = 0U;
            break;
        }
        mean_q16 = axk_power_math_mean_q16(sum, kept);
        uv = axk_power_math_code_q16_to_uv((int32_t)mean_q16, AXK_BOARD_ADC_VREF_MV);
        if (uv < 0) {
            uv = 0;
        }
        mv = axk_cur_uv_to_mv((uint32_t)uv);
        if (mv > AXK_CURRENT_CAL_MAX_MV) {
            rc = AXK_ERR_RANGE;       /* 带载校准/异常满轨：拒绝写入 */
            temp_ok = 0U;
            break;
        }
        temp_zero[ch] = mean_q16;
    }

    if (temp_ok != 0U) {
        /* 本函数会被调度器启动前的 init 调用：不能用依赖 uxCriticalNesting 的
         * taskENTER_CRITICAL（初值 0xaaaaaaaa），改用保存/恢复 mstatus 的原语。 */
        uint32_t saved = (uint32_t)portSET_INTERRUPT_MASK_FROM_ISR();
        (void)memcpy(s_axk_zero_q16, temp_zero, sizeof(temp_zero));
        s_axk_cur_inited = 1U;
        for (ch = 0U; ch < AXK_CURRENT_CH_NUM; ch++) {
            s_axk_ma_sum[ch] = 0UL;              /* 新零偏生效：旧滑动平均作废 */
            s_axk_ma_pos[ch] = 0U;
            s_axk_ma_fill[ch] = 0U;
        }
        portCLEAR_INTERRUPT_MASK_FROM_ISR(saved);
    }
    axk_power_ch_unlock_after_calibration();

    return (temp_ok != 0U) ? AXK_OK : rc;
}

/**
 * @brief 初始化电流读取：要求 ADC 与通道全关，并完成一次零漂校准
 *
 * @return int32_t AXK_OK / AXK_ERR_STATE / AXK_ERR_RANGE / AXK_ERR_TIMEOUT / AXK_ERR_BUSY
 */
int32_t axk_power_current_init(void)
{
    if (axk_power_adc_is_ready() == 0U) {
        return AXK_ERR_STATE;
    }

    return axk_power_current_calibrate();
}

/**
 * @brief 取某路当前3s滑动平均（已有样本算术平均）
 *
 * @param[in] ch 通道下标0~5
 * @return uint16_t 平均值mA；尚无有效样本时为0
 */
static uint16_t axk_cur_ma_average_get(uint8_t ch)
{
    uint8_t fill = s_axk_ma_fill[ch];

    if (fill == 0U) {
        return 0U;
    }

    return (uint16_t)((s_axk_ma_sum[ch] + (uint32_t)(fill / 2U)) / (uint32_t)fill);
}

/**
 * @brief 计算某路12点滑动窗口内的最小/最大瞬时均值
 *
 * @param[in] ch 通道下标0~5
 * @param[out] *out_min 窗口最小mA（可为0）；尚无样本时为0
 * @param[out] *out_max 窗口最大mA；尚无样本时为0
 * @note 窗口最多12个点；环形缓冲在未满时有效位置为0..fill-1，满后12个位置全部有效。
 */
static void axk_cur_window_range(uint8_t ch, uint16_t *out_min, uint16_t *out_max)
{
    uint8_t fill = s_axk_ma_fill[ch];
    uint8_t i;
    uint16_t lo;
    uint16_t hi;
    uint16_t v;

    if ((out_min == NULL) || (out_max == NULL)) {
        return;
    }
    if (fill == 0U) {
        *out_min = 0U;
        *out_max = 0U;
        return;
    }
    lo = s_axk_ma_hist[ch][0];
    hi = lo;
    for (i = 1U; i < fill; i++) {
        v = s_axk_ma_hist[ch][i];
        if (v < lo) {
            lo = v;
        }
        if (v > hi) {
            hi = v;
        }
    }
    *out_min = lo;
    *out_max = hi;
}

/**
 * @brief 把一个有效瞬时mA计入12点环形窗口并返回新的窗口平均
 *
 * @param[in] ch 通道下标0~5
 * @param[in] ma 本快照的有效mA（非饱和、已归零）
 * @return uint16_t 更新后的滑动平均mA
 * @note 固定12点环形 FIFO，O(1)更新；窗口=12×约250ms≈3s（对齐标准功耗仪）。饱和样本不调用本函数，
 *       从而不污染历史平均。
 */
static uint16_t axk_cur_ma_average_update(uint8_t ch, int32_t ma)
{
    uint16_t value = (ma <= 0) ? 0U : ((ma > 0xFFFF) ? 0xFFFFU : (uint16_t)ma);
    uint8_t  pos = s_axk_ma_pos[ch];

    if (s_axk_ma_fill[ch] < AXK_CURRENT_AVG_WINDOW) {
        s_axk_ma_fill[ch]++;
    } else {
        s_axk_ma_sum[ch] -= (uint32_t)s_axk_ma_hist[ch][pos];
    }
    s_axk_ma_hist[ch][pos] = value;
    s_axk_ma_sum[ch] += (uint32_t)value;
    pos++;
    if (pos >= AXK_CURRENT_AVG_WINDOW) {
        pos = 0U;
    }
    s_axk_ma_pos[ch] = pos;

    return axk_cur_ma_average_get(ch);
}

/**
 * @brief 读取全部六路电流与外部 ADC 电压（64轮高速交错扫描约116ms+外部ADC），更新12点/3s滑动平均
 *
 * @param[out] *out     读取结果，不可为空
 * @return     int32_t   AXK_OK / AXK_ERR_PARAM / AXK_ERR_STATE / AXK_ERR_TIMEOUT
 * @note  每路512个有效样（64轮×8，换道首样丢弃）以Q16平均后相减零漂，再按
 *        I=(Vout−Vzero)/(R×G) 换算为 µA/四舍五入 mA。样本分布在约116ms窗口而非
 *        单个8.6ms突发，专门解决呼吸灯/PWM动态负载漏峰值造成的均值偏低。
 *        内部不发布快照（调用方决定是否成功）；ADC 正满轨时置 overrange_mask 对应位。
 *        PB0 建立等待用向上取整，1 tick=5 ms，满足 2 ms 要求；任何路径都关闸。
 */
int32_t axk_power_current_read_all(axk_power_current_t *out)
{
    uint32_t sum = 0UL;
    uint16_t kept = 0U;
    uint32_t mean_q16;
    int32_t  uv;
    int32_t  ua;
    int32_t  delta_q16;
    int32_t  rc = AXK_OK;
    uint8_t  sat;
    uint8_t  ch;
    TickType_t settle_ticks;
    uint32_t scan_sum[AXK_CURRENT_CH_NUM];
    uint16_t scan_count[AXK_CURRENT_CH_NUM];
    uint8_t  scan_sat[AXK_CURRENT_CH_NUM];
    uint16_t scan_round;
    uint8_t  scan_group;
    uint16_t scan_raw;
    uint8_t  scan_one_sat;
    uint32_t mask_snapshot;

    if (out == NULL) {
        return AXK_ERR_PARAM;
    }
    if (s_axk_cur_inited == 0U) {
        return AXK_ERR_STATE;
    }

    out->overrange_mask = 0U;
    mask_snapshot = axk_power_ch_get_commanded_mask() & 0x3FU;
    for (ch = 0U; ch < AXK_CURRENT_CH_NUM; ch++) {
        scan_sum[ch] = 0UL;
        scan_count[ch] = 0U;
        scan_sat[ch] = 0U;
    }

    /* 高速交错扫描（v0.2.2）：不再每路连采256次只占8.6ms后等241ms，而是
     * 64轮×6路×（1次换道丢弃+8次有效）连续覆盖约116ms；每路512个有效样。
     * 对呼吸灯/PWM瞬态，这能覆盖多个脉动/调制周期并把真实峰值计入均值。
     * 每路平均约512次（Q16保留小数），再用同一套零点/规格书公式换算。 */
    for (scan_round = 0U; scan_round < AXK_CURRENT_SCAN_ROUNDS; scan_round++) {
        for (ch = 0U; ch < AXK_CURRENT_CH_NUM; ch++) {
            (void)axk_power_adc_convert(ch, &scan_raw, &scan_one_sat); /* 换道首样丢弃 */
            for (scan_group = 0U; scan_group < AXK_CURRENT_SCAN_GROUP; scan_group++) {
                rc = axk_power_adc_convert(ch, &scan_raw, &scan_one_sat);
                if (rc != AXK_OK) {
                    return rc;
                }
                scan_sum[ch] += (uint32_t)scan_raw;
                scan_count[ch]++;
                scan_sat[ch] |= scan_one_sat;
            }
        }
    }

    /* 扫描期间若有开/关命令到达，平均码会混合两种状态：整帧作废，下一周期重测。 */
    if ((axk_power_ch_get_commanded_mask() & 0x3FU) != mask_snapshot) {
        return AXK_ERR_BUSY;
    }

    out->commanded_mask = (uint8_t)mask_snapshot;   /* 与六路ma同一完整扫描窗口；未成功不发布 */
    for (ch = 0U; ch < AXK_CURRENT_CH_NUM; ch++) {
        mean_q16 = axk_power_math_mean_q16(scan_sum[ch], scan_count[ch]);
        out->raw[ch] = axk_cur_mean_q16_to_code(mean_q16);
        uv = axk_power_math_code_q16_to_uv((int32_t)mean_q16, AXK_BOARD_ADC_VREF_MV);
        out->mv[ch] = axk_cur_uv_to_mv((uint32_t)(uv > 0 ? uv : 0));
        delta_q16 = (int32_t)mean_q16 - (int32_t)s_axk_zero_q16[ch];
        ua = axk_power_math_delta_to_ua(delta_q16, AXK_BOARD_ADC_VREF_MV,
                                        AXK_BOARD_SHUNT_MOHM, AXK_BOARD_INA_GAIN);
#if (AXK_POWER_BENCH_CALIBRATION != 0U)
        /* 仅对扫描期间快照为ON的通道应用本板台架校准；OFF保持0。
         * 0~14mA用(0,0)到(raw_knee,cal_knee)的连续线性段，14mA以上用四点拟合直线，
         * 消除正截距在低端造成的0→数mA跳变；仍只对14~1500mA作精度声明。 */
        if (((mask_snapshot & (1UL << ch)) != 0UL) && (ua > 0)) {
            if (ua <= (int32_t)s_axk_cur_raw_knee_ua[ch]) {
                ua = axk_power_math_calibrate_low_ua(ua, s_axk_cur_raw_knee_ua[ch],
                                                     s_axk_cur_cal_knee_ua[ch]);
            } else {
                ua = axk_power_math_calibrate_ua(ua, s_axk_cur_cal[ch].gain_ppm,
                                                 s_axk_cur_cal[ch].offset_ua);
            }
        }
#endif
        out->ma[ch] = axk_cur_ua_to_ma(ua);
        if (scan_sat[ch] != 0U) {
            out->overrange_mask |= (uint8_t)(1U << ch);
        }
        if (scan_sat[ch] == 0U) {
            out->ma_avg[ch] = axk_cur_ma_average_update(ch, out->ma[ch]);
        } else {
            out->ma_avg[ch] = axk_cur_ma_average_get(ch);
        }
        axk_cur_window_range(ch, &out->ma_min[ch], &out->ma_max[ch]);
    }

    /* 外部 ADC：接通分压网络 → 至少 2 ms 的整 tick 等待 → 256次普通平均 → 关闸 */
    (void)axk_power_adc_exp_gate(1U);
    /* 200 Hz 下 pdMS_TO_TICKS(2)==0 的回归在此规避：向上取整至少 1 tick（实际 5 ms）。 */
    settle_ticks = (TickType_t)axk_power_math_ms_to_ticks_ceil(AXK_BOARD_EXP_SETTLE_MS,
                                                               (uint32_t)configTICK_RATE_HZ);
    vTaskDelay(settle_ticks);
    rc = axk_power_adc_read_trimmed(AXK_BOARD_ADC_EXP_IDX, AXK_CURRENT_OVERSAMPLE_CNT, &sum, &kept, &sat);
    (void)axk_power_adc_exp_gate(0U);
    if (rc != AXK_OK) {
        return rc;
    }
    mean_q16 = axk_power_math_mean_q16(sum, kept);
    out->exp_raw = axk_cur_mean_q16_to_code(mean_q16);
    uv = axk_power_math_code_q16_to_uv((int32_t)mean_q16, AXK_BOARD_ADC_VREF_MV);
    out->exp_mv = axk_cur_uv_to_mv((uint32_t)(uv > 0 ? uv : 0));
    /* exp_input_mv = 2×引脚微伏，直接按 2*µV 舍入一次，避免两次舍入 */
    out->exp_input_mv = axk_cur_uv_to_mv((uint32_t)(uv > 0 ? uv : 0) * 2UL);
    if (sat != 0U) {
        out->overrange_mask |= AXK_CURRENT_EXP_OVERRANGE_BIT;
    }

    return AXK_OK;
}

/**
 * @brief 读取某一路零漂电压
 *
 * @param[in]  ch  通道下标 0~5
 * @param[out] *mv 零漂电压（mV），不可为空
 * @return     int32_t AXK_OK / AXK_ERR_PARAM / AXK_ERR_RANGE / AXK_ERR_STATE
 */
int32_t axk_power_current_get_offset(uint8_t ch, uint16_t *mv)
{
    uint32_t mean_q16;
    int32_t  uv;

    if (mv == NULL) {
        return AXK_ERR_PARAM;
    }
    if (ch >= AXK_CURRENT_CH_NUM) {
        return AXK_ERR_RANGE;
    }
    if (s_axk_cur_inited == 0U) {
        return AXK_ERR_STATE;
    }

    mean_q16 = s_axk_zero_q16[ch];
    uv = axk_power_math_code_q16_to_uv((int32_t)mean_q16, AXK_BOARD_ADC_VREF_MV);
    *mv = axk_cur_uv_to_mv((uint32_t)(uv > 0 ? uv : 0));

    return AXK_OK;
}

/**
 * @brief 原子发布一次完整采样到遥测快照
 *
 * @param[in] *sample 采样结果，不可为空
 * @return void
 * @note  临界区覆盖整个结构体复制、计数递增与 tick 记录；所有读者用同一临界区读副本，
 *        从根上消除“memcpy 半途被高优先级总线任务抢占”的撕裂快照。
 */
void axk_power_current_publish(const axk_power_current_t *sample)
{
    if (sample == NULL) {
        return;
    }

    taskENTER_CRITICAL();
    g_axk_telemetry = *sample;
    g_axk_telemetry_cnt++;
    s_axk_snapshot_tick = xTaskGetTickCount();
    taskEXIT_CRITICAL();
}

/**
 * @brief 获取一致且新鲜的遥测快照
 *
 * @param[out] *out    快照副本，不可为空
 * @param[out] *age_ms 可空；快照年龄（ms）
 * @return     int32_t AXK_OK / AXK_ERR_PARAM / AXK_ERR_STATE / AXK_ERR_TIMEOUT
 */
int32_t axk_power_current_get_snapshot(axk_power_current_t *out, uint32_t *age_ms)
{
    TickType_t age_ticks;

    if (out == NULL) {
        return AXK_ERR_PARAM;
    }

    taskENTER_CRITICAL();
    if (g_axk_telemetry_cnt == 0UL) {
        taskEXIT_CRITICAL();
        return AXK_ERR_STATE;
    }
    *out = g_axk_telemetry;
    age_ticks = xTaskGetTickCount() - s_axk_snapshot_tick;
    taskEXIT_CRITICAL();

    if (age_ms != NULL) {
        *age_ms = (uint32_t)age_ticks * (uint32_t)portTICK_PERIOD_MS;
    }
    if (age_ticks > pdMS_TO_TICKS(AXK_CURRENT_SNAPSHOT_STALE_MS)) {
        return AXK_ERR_TIMEOUT;
    }

    return AXK_OK;
}

/**
 * @brief 查询零漂校准是否有效
 *
 * @return uint8_t 1=已校准，0=未校准
 */
uint8_t axk_power_current_is_calibrated(void)
{
    return s_axk_cur_inited;
}

/**
 * @brief 请求执行一次零漂校准（只置位）
 *
 * @return void
 * @note 与 cal_take 共用临界区，避免“取走并清零”之间丢请求。
 */
void axk_power_current_cal_request(void)
{
    taskENTER_CRITICAL();
    s_axk_cal_req = 1U;
    taskEXIT_CRITICAL();
}

/**
 * @brief 原子地取走校准请求
 *
 * @return uint8_t 1=有待执行请求，0=无
 */
uint8_t axk_power_current_cal_take(void)
{
    uint8_t req;

    taskENTER_CRITICAL();
    req = s_axk_cal_req;
    s_axk_cal_req = 0U;
    taskEXIT_CRITICAL();

    return req;
}
