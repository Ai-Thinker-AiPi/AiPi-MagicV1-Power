/**
 * @file    axk_power_adc.h
 * @brief   模拟量采样：六路电流（INA180A3 + 10 mΩ）与一路外部 ADC（门控分压）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 * @note    1 mV 采样电压 = 1 mA 负载电流；外部 ADC 采样值 ×2 为实际输入电压
 */

#ifndef AXK_POWER_ADC_H
#define AXK_POWER_ADC_H

#include "axk_board.h"

/**
 * @brief 一次完整采样的结果
 */
typedef struct {
    uint16_t raw[AXK_BOARD_ADC_NUM];    /**< 12 位原始值，下标 0~5 为 CH1~CH6，6 为外部 ADC */
    uint16_t mv[AXK_BOARD_ADC_NUM];     /**< 折算电压（mV），未做量程换算 */
} axk_adc_sample_t;

/**
 * @brief 初始化 ADC1 与模拟输入引脚，并完成自校准
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 初始化成功
 *              - AXK_ERR_TIMEOUT: 自校准超时
 * @note  ADC 时钟取 PCLK2/8（96 MHz 主频下为 12 MHz），单次软件触发、非扫描模式
 */
int32_t axk_power_adc_init(void);

/**
 * @brief 采样全部模拟量（阻塞，约 3 ms）
 *
 * @param[out] *out     采样结果，不可为空
 * @return     int32_t  操作状态
 *              - AXK_OK: 采样成功
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_STATE: 未初始化
 *              - AXK_ERR_TIMEOUT: 某一路转换超时
 * @note  外部 ADC 需要打开门控（PB0）并等待建立时间，采样完成后自动关断门控
 */
int32_t axk_power_adc_sample(axk_adc_sample_t *out);

/**
 * @brief 控制外部 ADC 门控（PB0）
 *
 * @param[in]  on       1: 接通分压电路，0: 断开
 * @return     int32_t  操作状态
 *              - AXK_OK: 设置成功
 *              - AXK_ERR_STATE: 未初始化
 *              - AXK_ERR_PARAM: on 不是 0/1
 */
int32_t axk_power_adc_exp_gate(uint8_t on);

/**
 * @brief 原始值折算为毫伏
 *
 * @param[in]  raw      12 位原始值
 * @return     uint16_t 电压（mV）
 */
uint16_t axk_power_adc_to_mv(uint16_t raw);

#endif /* AXK_POWER_ADC_H */
