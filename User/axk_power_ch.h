/**
 * @file    axk_power_ch.h
 * @brief   六路 5V 负载开关控制（SY6280AAC 使能 + AP22814 故障回读）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 * @note    通道下标 0~5 对应 CH1~CH6；对外接口一律幂等，重复设置同一状态无副作用
 */

#ifndef AXK_POWER_CH_H
#define AXK_POWER_CH_H

#include "axk_board.h"

/**
 * @brief 初始化六路使能引脚与故障回读脚，默认全部关断
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 初始化成功
 * @note  使能脚配置为推挽输出并先置低，与板上 10 kΩ 下拉一致
 */
int32_t axk_power_ch_init(void);

/**
 * @brief 设置单路负载开关状态（幂等）
 *
 * @param[in]  idx      通道下标，0~5 对应 CH1~CH6
 * @param[in]  on       1: 导通，0: 关断
 * @return     int32_t  操作状态
 *              - AXK_OK: 设置成功（状态未变化也返回成功）
 *              - AXK_ERR_RANGE: 下标越界
 *              - AXK_ERR_PARAM: on 不是 0/1
 */
int32_t axk_power_ch_set(uint8_t idx, uint8_t on);

/**
 * @brief 批量设置六路状态（幂等）
 *
 * @param[in]  mask     位掩码，bit0~bit5 对应 CH1~CH6，1 为导通
 * @return     int32_t  操作状态
 *              - AXK_OK: 设置成功
 */
int32_t axk_power_ch_set_mask(uint32_t mask);

/**
 * @brief 读取单路状态
 *
 * @param[in]  idx      通道下标，0~5 对应 CH1~CH6
 * @return     int32_t  1 导通 / 0 关断
 *              - AXK_ERR_RANGE: 下标越界
 */
int32_t axk_power_ch_get(uint8_t idx);

/**
 * @brief 查询驱动是否已初始化
 *
 * @return uint8_t 1 = 已初始化，0 = 未初始化
 * @note  供其他模块做前置判断（例如零漂校准），不带副作用
 */
uint8_t axk_power_ch_is_ready(void);

/**
 * @brief 关断全部通道（幂等）
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 设置成功
 *              - AXK_ERR_STATE: 未初始化
 * @note  零漂校准前必须调用，保证采样值里没有负载电流
 */
int32_t axk_power_ch_all_off(void);

/**
 * @brief 读取六路状态掩码
 *
 * @return uint32_t 位掩码，bit0~bit5 对应 CH1~CH6，1 为导通
 */
uint32_t axk_power_ch_get_mask(void);

/**
 * @brief 读取 USB→+5V 负载开关故障标志
 *
 * @return int32_t 0 正常 / 1 故障（FLG 为开漏低有效，已做反相）
 *              - AXK_ERR_STATE: 引脚未初始化
 */
int32_t axk_power_ch_get_fault(void);

#endif /* AXK_POWER_CH_H */
