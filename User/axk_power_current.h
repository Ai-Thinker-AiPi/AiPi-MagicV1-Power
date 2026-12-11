/**
 * @file    axk_power_current.h
 * @brief   电流读取驱动：零漂校准 + 平均采样 + 负载电流换算（含外部 ADC 电压）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 * @note    换算口径：分流 10 mΩ × INA180A3 增益 100 = 1 V/A，
 *          故 1 mV 采样电压 = 1 mA 负载电流；零漂在通道全关时校准并逐路扣除
 */

#ifndef AXK_POWER_CURRENT_H
#define AXK_POWER_CURRENT_H

#include "axk_board.h"

#define AXK_CURRENT_CH_NUM      AXK_BOARD_CH_NUM    /**< 电流通道数 */
#define AXK_CURRENT_AVG_CNT     4U                  /**< 常规读取的算术平均次数 */
/** @brief 零漂合理性上限（mV）：超过判定为"带载校准"，拒绝写入 */
#define AXK_CURRENT_CAL_MAX_MV  50U

#define AXK_CURRENT_CAL_CNT     8U                  /**< 零漂校准的算术平均次数 */


/**
 * @brief 一次完整读取的结果
 */
typedef struct {
    uint16_t raw[AXK_CURRENT_CH_NUM];   /**< 平均后原始值 */
    uint16_t mv[AXK_CURRENT_CH_NUM];    /**< 采样电压（mV，未扣零漂） */
    int32_t  ma[AXK_CURRENT_CH_NUM];    /**< 负载电流（mA，已扣零漂，最小 0） */
    uint16_t exp_raw;                   /**< 外部 ADC 平均原始值 */
    uint16_t exp_mv;                    /**< 外部 ADC 采样电压（mV） */
    uint16_t exp_input_mv;              /**< 外部 ADC 还原输入电压（mV，已乘分压比） */
} axk_power_current_t;

/**
 * @brief 初始化电流读取：要求六路通道已全部关断，随后完成零漂校准
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 初始化成功
 *              - AXK_ERR_STATE: ADC 未初始化，或仍有通道处于导通状态
 *              - AXK_ERR_TIMEOUT: 采样超时
 * @note  必须在 axk_power_adc_init() 之后、任何通道打开之前调用
 */
int32_t axk_power_current_init(void);

/**
 * @brief 重新校准零漂（温度漂移后可调用）
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 校准成功
 *              - AXK_ERR_STATE: 仍有通道导通，或 ADC 未初始化
 *              - AXK_ERR_TIMEOUT: 采样超时
 * @note  校准期间负载必须全关，否则会把负载电流当作零漂
 */
int32_t axk_power_current_calibrate(void);

/**
 * @brief 读取全部六路电流与外部 ADC 电压（阻塞，约 4 ms）
 *
 * @param[out] *out     读取结果，不可为空
 * @return     int32_t  操作状态
 *              - AXK_OK: 读取成功
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_STATE: 未初始化
 *              - AXK_ERR_TIMEOUT: 采样超时
 * @note  内部会打开外部 ADC 门控并等待建立时间，只允许在任务上下文调用
 */
int32_t axk_power_current_read_all(axk_power_current_t *out);

/**
 * @brief 读取单路负载电流
 *
 * @param[in]  ch       通道下标，0~5 对应 CH1~CH6
 * @param[out] *ma      负载电流（mA），不可为空
 * @return     int32_t  操作状态
 *              - AXK_OK: 读取成功
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_RANGE: 下标越界
 *              - AXK_ERR_STATE: 未初始化
 *              - AXK_ERR_TIMEOUT: 采样超时
 */
int32_t axk_power_current_read_ch(uint8_t ch, int32_t *ma);

/**
 * @brief 读取某一路的零漂值
 *
 * @param[in]  ch       通道下标，0~5 对应 CH1~CH6
 * @param[out] *mv      零漂电压（mV），不可为空
 * @return     int32_t  操作状态
 *              - AXK_OK: 读取成功
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_RANGE: 下标越界
 *              - AXK_ERR_STATE: 未初始化（未校准）
 */
int32_t axk_power_current_get_offset(uint8_t ch, uint16_t *mv);

/* 遥测快照：由状态任务写，命令台 / SWD 只读，避免多任务并发驱动 ADC1 */
extern axk_power_current_t g_axk_telemetry;
extern volatile uint32_t   g_axk_telemetry_cnt;

/**
 * @brief 请求执行一次零漂校准（任意上下文可调用，只置位不采样）
 *
 * @return void
 * @note ADC1 只能有一个所有者：请求由状态任务在采样间隙执行
 */
void axk_power_current_cal_request(void);

/**
 * @brief 取走校准请求（状态任务调用）
 *
 * @return uint8_t 1 = 有待执行请求，0 = 无
 */
uint8_t axk_power_current_cal_take(void);

#endif /* AXK_POWER_CURRENT_H */
