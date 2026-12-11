/**
 * @file    axk_power_adc.h
 * @brief   ADC 硬件驱动：7 路模拟量单次/平均转换与电压折算（不含业务换算）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 * @note    本层只负责"把引脚上的电压变成数字"；电流换算、零漂校准在
 *          axk_power_current.c，开关控制在 axk_power_ch.c
 *          日志口 USART1（PA9）只发不收；PA10 作 CH4 使能，不用作 USART1_RX
 */

#ifndef AXK_POWER_ADC_H
#define AXK_POWER_ADC_H

#include "axk_board.h"

#define AXK_ADC_AVG_MAX     16U     /**< 单次平均的最大采样次数 */

/**
 * @brief 初始化 ADC1 与模拟输入引脚，并完成自校准
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 初始化成功
 *              - AXK_ERR_TIMEOUT: 自校准超时
 * @note  ADC 时钟取 PCLK2/8（120 MHz 主频下为 7.5 MHz），单次软件触发、非扫描模式；
 *        外部 ADC 门控（PB0）初始化为关断
 */
int32_t axk_power_adc_init(void);

/**
 * @brief 单次转换一路模拟量
 *
 * @param[in]  idx      模拟量下标：0~5 = CH1~CH6 电流，6 = 外部 ADC
 * @param[out] *raw     12 位原始值，不可为空
 * @return     int32_t  操作状态
 *              - AXK_OK: 转换完成
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_RANGE: 下标越界
 *              - AXK_ERR_STATE: 未初始化
 *              - AXK_ERR_TIMEOUT: 等待 EOC 超时
 */
int32_t axk_power_adc_convert(uint8_t idx, uint16_t *raw);

/**
 * @brief 平均转换一路模拟量
 *
 * @param[in]  idx      模拟量下标：0~5 = CH1~CH6 电流，6 = 外部 ADC
 * @param[in]  cnt      采样次数，1~AXK_ADC_AVG_MAX
 * @param[out] *raw     平均后的 12 位原始值，不可为空
 * @return     int32_t  操作状态
 *              - AXK_OK: 转换完成
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_RANGE: 下标或次数越界
 *              - AXK_ERR_STATE: 未初始化
 *              - AXK_ERR_TIMEOUT: 等待 EOC 超时
 * @note  算术平均，不做中值滤波；调用方按需要决定次数
 */
int32_t axk_power_adc_read_avg(uint8_t idx, uint8_t cnt, uint16_t *raw);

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
