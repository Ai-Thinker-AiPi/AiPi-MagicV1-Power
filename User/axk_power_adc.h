/**
 * @file    axk_power_adc.h
 * @brief   ADC 硬件驱动：最大采样时间、硬件校准补偿、过采样累加与 mV 折算
 * @author  Ai-Thinker AiPi
 * @date    2026-12-14
 * @note    精度设置：PCLK2=60 MHz，ADC=PCLK2/8=7.5 MHz；采样时间 239.5 周期（最长档），
 *          单次转换约 (239.5+12.5)/7.5 MHz=33.6 µs；使用 WCH 的 Get_CalibrationValue 偏移补偿，
 *          校准后打开 ADC 内部缓冲。每路默认 256 次硬件过采样，再由 axk_power_math 换算。
 */

#ifndef AXK_POWER_ADC_H
#define AXK_POWER_ADC_H

#include "axk_board.h"

#define AXK_ADC_AVG_MAX             1024U   /**< 单次累加的最大转换次数 */
#define AXK_ADC_OVERSAMPLE_CNT      256U    /**< 常规读取的过采样次数（仅当次批量，不缓存样本） */

/**
 * @brief 初始化 ADC1、模拟引脚、PB0 门控并完成硬件校准
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 初始化成功
 *              - AXK_ERR_TIMEOUT: 自校准超时
 * @note  ADC 时钟 7.5 MHz、采样时间 239.5 周期；先关闭内部缓冲校准，再用
 *        Get_CalibrationValue 取得芯片偏移补偿，最后按 WCH 官方流程打开内部缓冲。
 *        外部 ADC 门控（PB0）初始化为关断。
 */
int32_t axk_power_adc_init(void);

/**
 * @brief 单次转换一路模拟量（已加芯片偏移补偿并钳位）
 *
 * @param[in]  idx      模拟量下标：0~5=CH1~CH6 电流，6=外部 ADC
 * @param[out] *raw     12 位校准后转换码，不可为空
 * @param[out] *saturated 可空；读数为正满轨时置 1
 * @return     int32_t  操作状态
 *              - AXK_OK: 转换完成
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_RANGE: 下标越界
 *              - AXK_ERR_STATE: 未初始化
 *              - AXK_ERR_TIMEOUT: 等待 EOC 超时
 */
int32_t axk_power_adc_convert(uint8_t idx, uint16_t *raw, uint8_t *saturated);

/**
 * @brief 连续多次转换一路并返回校准后码值的整数累加和
 *
 * @param[in]  idx       模拟量下标 0~6
 * @param[in]  cnt       转换次数，1~AXK_ADC_AVG_MAX
 * @param[out] *sum      非饱和样本的 12 位校准后转换码累加和，不可为空
 * @param[out] *saturated 可空；发生过正满轨样本时置 1
 * @return     int32_t   操作状态
 *              - AXK_OK: 成功
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_RANGE: 下标或次数越界
 *              - AXK_ERR_STATE: 未初始化
 *              - AXK_ERR_TIMEOUT: 等待 EOC 超时
 * @note       首次转换仅用于切换通道后的丢弃样本，不计入 sum；保留完整累加和供 Q16 换算。
 */
int32_t axk_power_adc_read_sum(uint8_t idx, uint16_t cnt, uint32_t *sum, uint8_t *saturated);

/**
 * @brief 查询 ADC 是否初始化完成
 *
 * @return uint8_t 1=已初始化，0=未初始化
 */
uint8_t axk_power_adc_is_ready(void);

/**
 * @brief 读取芯片 ADC 硬件校准补偿值
 *
 * @return int16_t 写入每次转换码的偏移（由 WCH Get_CalibrationValue 计算）
 */
int16_t axk_power_adc_get_calibration(void);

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

#endif /* AXK_POWER_ADC_H */
