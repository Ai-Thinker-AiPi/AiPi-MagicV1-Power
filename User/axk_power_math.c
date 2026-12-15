/**
 * @file    axk_power_math.c
 * @brief   Power 板电流/电压换算的纯整数算法实现
 * @author  Ai-Thinker AiPi
 * @date    2026-12-14
 */

#include "axk_power_math.h"

/**
 * @brief 64 位有符号除法并四舍五入到最近整数
 *
 * @param[in]  numerator    被除数
 * @param[in]  denominator  除数，必须大于 0
 * @return     int64_t      四舍五入后的商（远离 0 方向取半）
 */
static int64_t axk_power_math_div_round(int64_t numerator, int64_t denominator)
{
    if (numerator >= 0) {
        return (numerator + (denominator / 2)) / denominator;
    }

    return -(((-numerator) + (denominator / 2)) / denominator);
}

/**
 * @brief 将多次转换的原始累加和换算为 Q16 平均 ADC 码
 *
 * @param[in]  sum       12 位转换码累加和
 * @param[in]  count     累加次数，不可为 0
 * @return     uint32_t  Q16 平均码
 * @note       零每次转换的校准补偿已由调用方在累加前完成。
 */
uint32_t axk_power_math_mean_q16(uint32_t sum, uint16_t count)
{
    uint64_t numerator;

    if (count == 0U) {
        return 0U;
    }
    numerator = (((uint64_t)sum) << 16) + (uint64_t)(count / 2U);

    return (uint32_t)(numerator / (uint64_t)count);
}

/**
 * @brief 将 Q16 ADC 码换算为电压（微伏）
 *
 * @param[in]  code_q16   Q16 ADC 码（可负）
 * @param[in]  vref_mv    ADC 参考电压（mV）
 * @return     int32_t    四舍五入后的电压（µV）
 * @note       VµV = code_q16 × VREF_mV × 1000 / (4096 × 65536)。
 */
int32_t axk_power_math_code_q16_to_uv(int32_t code_q16, uint32_t vref_mv)
{
    int64_t numerator = (int64_t)code_q16 * (int64_t)vref_mv * 1000LL;
    int64_t denominator = (int64_t)AXK_POWER_MATH_ADC_FULL_SCALE * (int64_t)AXK_POWER_MATH_Q16_ONE;

    return (int32_t)axk_power_math_div_round(numerator, denominator);
}

/**
 * @brief 由零漂校正后的 ADC 码差计算负载电流
 *
 * @param[in]  delta_code_q16  当前平均码减零电流平均码（Q16，可负）
 * @param[in]  vref_mv         ADC 参考电压（mV）
 * @param[in]  shunt_mohm       分流电阻（mΩ）
 * @param[in]  ina_gain         电流检测放大器增益（V/V）
 * @return     int32_t          四舍五入后的电流（µA），带符号
 * @note       I(µA) = Vout(µV) × 1000 / (R_mΩ × Gain)；
 *             R=10 mΩ、A3 增益=100 时，1 µV 输出恰对应 1 µA。
 */
int32_t axk_power_math_delta_to_ua(int32_t delta_code_q16, uint32_t vref_mv,
                                    uint32_t shunt_mohm, uint32_t ina_gain)
{
    int32_t  uv;
    int64_t  denominator;
    int64_t  numerator;

    if ((shunt_mohm == 0U) || (ina_gain == 0U)) {
        return 0;
    }
    uv = axk_power_math_code_q16_to_uv(delta_code_q16, vref_mv);
    denominator = (int64_t)shunt_mohm * (int64_t)ina_gain;
    numerator = (int64_t)uv * 1000LL;

    return (int32_t)axk_power_math_div_round(numerator, denominator);
}

/**
 * @brief 系统级线性校准：应用每通道增益ppm和零点µA修正
 *
 * @param[in] ua        规格书公式算出的原始µA（带符号）
 * @param[in] gain_ppm  增益修正ppm
 * @param[in] offset_ua 零点修正µA
 * @return int32_t      校准后µA
 */
int32_t axk_power_math_calibrate_ua(int32_t ua, int32_t gain_ppm, int32_t offset_ua)
{
    int64_t corr = axk_power_math_div_round((int64_t)ua * (int64_t)gain_ppm, 1000000LL);
    int64_t out = (int64_t)ua + corr + (int64_t)offset_ua;

    if (out > 2147483647LL) {
        return 2147483647;
    }
    if (out < -2147483647LL - 1LL) {
        return (int32_t)(-2147483647LL - 1LL);
    }
    return (int32_t)out;
}

/**
 * @brief 低端0~14mA分段连续线性映射
 *
 * @param[in] ua          原始µA
 * @param[in] raw_knee_ua 14mA标定点原始µA
 * @param[in] cal_knee_ua 节点校准µA
 * @return int32_t        映射结果
 */
int32_t axk_power_math_calibrate_low_ua(int32_t ua, uint32_t raw_knee_ua, uint32_t cal_knee_ua)
{
    int64_t out;

    if ((ua <= 0) || (raw_knee_ua == 0U)) {
        return 0;
    }
    out = ((int64_t)ua * (int64_t)cal_knee_ua + (int64_t)(raw_knee_ua / 2U)) / (int64_t)raw_knee_ua;
    if (out > 2147483647LL) {
        return 2147483647;
    }
    return (int32_t)out;
}

/**
 * @brief 毫秒转 RTOS tick（向上取整，正毫秒至少 1 tick）
 *
 * @param[in] ms      延时毫秒
 * @param[in] tick_hz RTOS tick 频率（Hz）
 * @return    uint32_t tick 数
 */
uint32_t axk_power_math_ms_to_ticks_ceil(uint32_t ms, uint32_t tick_hz)
{
    uint64_t ticks;

    if ((ms == 0U) || (tick_hz == 0U)) {
        return 0U;
    }
    ticks = ((uint64_t)ms * (uint64_t)tick_hz + 999ULL) / 1000ULL;
    if (ticks == 0ULL) {
        ticks = 1ULL;
    }

    return (ticks > 0xFFFFFFFFULL) ? 0xFFFFFFFFUL : (uint32_t)ticks;
}
