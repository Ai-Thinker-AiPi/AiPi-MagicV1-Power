/**
 * @file    axk_power_math.h
 * @brief   Power 板电流/电压换算的纯整数算法（无硬件、无 RTOS 依赖）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-14
 * @note    物理链路：I_load -> Rshunt(10 mΩ) -> INA180A3(增益 100) -> ADC1(12 位, VDDA=3300 mV)
 *          换算全程用 Q16 的 ADC 码保持平均后的小数位，避免先取整 mV 再换算造成精度损失。
 */

#ifndef AXK_POWER_MATH_H
#define AXK_POWER_MATH_H

#include <stdint.h>

#define AXK_POWER_MATH_ADC_FULL_SCALE   4096U   /**< 12 位 ADC 转换码满量程（LSB=VREF/4096） */
#define AXK_POWER_MATH_Q16_ONE          65536U  /**< Q16 定点小数 1.0 */
#define AXK_POWER_MATH_VREF_MV          3300U   /**< 标称 ADC 参考 VDDA（mV），可逐板校准 */
#define AXK_POWER_MATH_SHUNT_MOHM       10U     /**< 每路分流电阻 R22/R26/R28/R30/R32/R34（mΩ） */
#define AXK_POWER_MATH_INA_GAIN         100U    /**< INA180A3 的固定增益（V/V） */

/**
 * @brief 将多次转换的原始累加和换算为 Q16 平均 ADC 码
 *
 * @param[in]  sum       已做硬件校准补偿的 12 位转换码累加和（每码 0~4095）
 * @param[in]  count     累加次数，不可为 0
 * @return     uint32_t  四舍五入后的 Q16 平均码（1.0 码 = 65536）
 * @note       使用 Q16 保留去极值平均后的小数位，避免先取整带来截断误差。
 */
uint32_t axk_power_math_mean_q16(uint32_t sum, uint16_t count);

/**
 * @brief 将 Q16 ADC 码换算为 INA180 输出端电压（微伏）
 *
 * @param[in]  code_q16   Q16 ADC 码（带符号；相对零漂的差值也可为负）
 * @param[in]  vref_mv    ADC 参考电压（mV）
 * @return     int32_t    四舍五入后的电压（µV）
 * @note       V = code × VREF / 4096；中间乘法用 64 位，避免溢出与截断。
 */
int32_t axk_power_math_code_q16_to_uv(int32_t code_q16, uint32_t vref_mv);

/**
 * @brief 由零漂校正后的 ADC 码差计算负载电流
 *
 * @param[in]  delta_code_q16  当前平均码减零电流平均码（Q16，可负）
 * @param[in]  vref_mv         ADC 参考电压（mV）
 * @param[in]  shunt_mohm       分流电阻（mΩ）
 * @param[in]  ina_gain         电流检测放大器增益（V/V）
 * @return     int32_t          四舍五入后的电流（µA），带符号
 * @note       I = (V_ina - V_zero) / (Rshunt × Gain)；
 *             µA = VµV × 1000 / (R_mΩ × Gain)。
 */
int32_t axk_power_math_delta_to_ua(int32_t delta_code_q16, uint32_t vref_mv,
                                    uint32_t shunt_mohm, uint32_t ina_gain);

/**
 * @brief 系统级线性校准：把原始µA电流换算为校准后µA
 *
 * @param[in] ua        规格书公式算出的原始µA（带符号）
 * @param[in] gain_ppm  增益修正，单位ppm（1e6=1.0；例如-4024=-0.4024%）
 * @param[in] offset_ua 零点偏移修正（µA，可负）
 * @return int32_t      校准后µA（四舍五入，饱和到int32范围）
 * @note   I_cal = ua + round(ua × gain_ppm / 1e6) + offset_ua。
 *         校准系数按通道由恒流负载14/40/200/1500mA四点最小二乘得到，仅代表当前测试板；
 *         调用方只在通道导通时应用，通道关闭保持0。
 */
int32_t axk_power_math_calibrate_ua(int32_t ua, int32_t gain_ppm, int32_t offset_ua);

/**
 * @brief 低端0~14mA分段：以零点和14mA标定节点做连续线性映射
 *
 * @param[in] ua          原始µA（带符号）
 * @param[in] raw_knee_ua 14mA标定点对应的原始µA（>0）
 * @param[in] cal_knee_ua 该点校准后的µA
 * @return int32_t        0~cal_knee_ua之间的线性映射；ua<=0返回0
 * @note  仅用于导通通道且原始值小于等于14mA节点时，使0→0、节点连续，避免正截距在低端造成跳变。
 */
int32_t axk_power_math_calibrate_low_ua(int32_t ua, uint32_t raw_knee_ua, uint32_t cal_knee_ua);

/**
 * @brief 毫秒转 RTOS tick：向上取整且正毫秒至少 1 tick
 *
 * @param[in] ms       延时毫秒
 * @param[in] tick_hz  RTOS tick 频率（Hz）
 * @return    uint32_t 所需 tick 数（0 ms 可为 0）
 * @note  FreeRTOS 的 pdMS_TO_TICKS 向下取整，200 Hz 时 2 ms 会变 0；本函数用于硬件建立
 *        时间等不可静默丢失的延时。200 Hz/2 ms 得 1 tick（实际 5 ms，长于需求）。
 */
uint32_t axk_power_math_ms_to_ticks_ceil(uint32_t ms, uint32_t tick_hz);

#endif /* AXK_POWER_MATH_H */
