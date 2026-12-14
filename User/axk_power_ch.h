/**
 * @file    axk_power_ch.h
 * @brief   六路 5V 负载开关控制（SY6280AAC 使能 + U13 故障回读）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-14
 * @note    通道下标 0~5 对应 CH1~CH6；get 系列返回的是软件下发的“命令态”，不是引脚回读，
 *          更不是输出端真实得电/过流状态（六路 SY6280 无 FLG 回读）。事件/DDCP 文档必须照此表述。
 */

#ifndef AXK_POWER_CH_H
#define AXK_POWER_CH_H

#include "axk_board.h"

/**
 * @brief 初始化六路使能、U13 故障脚，并把 PB5 配成高阻输入以读 VBUS 在位
 *
 * @return int32_t 操作状态；当前恒为 AXK_OK
 * @note  使能脚先置 ODR 低再切推挽输出，与板上 10 kΩ 下拉一致；PB5/PB6 电压域仍依赖硬件
 *        5V 耐受能力，固件不驱动 PB5/PB6。
 */
int32_t axk_power_ch_init(void);

/**
 * @brief 设置单路负载开关状态（幂等，返回软件命令结果）
 *
 * @param[in]  idx      通道下标，0~5 对应 CH1~CH6
 * @param[in]  on       1: 导通，0: 关断
 * @return     int32_t  操作状态
 *              - AXK_OK: 设置成功
 *              - AXK_ERR_RANGE: 下标越界
 *              - AXK_ERR_PARAM: on 不是 0/1
 *              - AXK_ERR_STATE: 未初始化
 *              - AXK_ERR_BUSY: 零漂校准锁定期间拒绝改变输出
 */
int32_t axk_power_ch_set(uint8_t idx, uint8_t on);

/**
 * @brief 批量设置六路状态（幂等）
 *
 * @param[in]  mask     位掩码 bit0~bit5 对应 CH1~CH6；高位忽略
 * @return     int32_t  操作状态
 *              - AXK_OK: 设置成功
 *              - AXK_ERR_STATE: 未初始化
 *              - AXK_ERR_BUSY: 零漂校准锁定期间拒绝改变输出
 */
int32_t axk_power_ch_set_mask(uint32_t mask);

/**
 * @brief 读取单路软件命令态
 *
 * @param[in]  idx      通道下标 0~5
 * @return     int32_t  1=上次命令开，0=关，AXK_ERR_RANGE=下标非法
 */
int32_t axk_power_ch_get_commanded(uint8_t idx);

/**
 * @brief 查询驱动是否已初始化
 *
 * @return uint8_t 1=已初始化，0=未初始化
 */
uint8_t axk_power_ch_is_ready(void);

/**
 * @brief 关断全部通道（幂等）
 *
 * @return int32_t 操作状态（AXK_OK / AXK_ERR_STATE / AXK_ERR_BUSY）
 * @note  零漂校准前必须全关；此函数也要经过校准锁，不能在采集零漂过程中改变负载。
 */
int32_t axk_power_ch_all_off(void);

/**
 * @brief 读取六路软件命令态掩码
 *
 * @return uint32_t bit0~bit5=CH1~CH6 命令开，非引脚/输出端真实状态
 */
uint32_t axk_power_ch_get_commanded_mask(void);

/**
 * @brief 尝试原子地取得校准锁（要求当时六路全关）
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 已锁，校准期间其他任务开/关通道返回 AXK_ERR_BUSY
 *              - AXK_ERR_STATE: 未初始化或有通道处于命令开
 *              - AXK_ERR_BUSY: 已被其他调用者锁定
 */
int32_t axk_power_ch_lock_for_calibration(void);

/**
 * @brief 释放校准锁
 *
 * @return void
 */
void axk_power_ch_unlock_after_calibration(void);

/**
 * @brief 读取 VBUS 是否在位（PB5 分压输入的高/低）
 *
 * @return uint8_t 1=节点为高（USB VBUS 在位），0=低（纯电池或 VBUS 不足）
 * @note  PB5 同时经 R5/R4 分压驱动 U13 EN；固件只把该脚当输入，绝不驱动。
 */
uint8_t axk_power_ch_usb_present(void);

/**
 * @brief 读取 U13（USB→+5V 开关）故障标志
 *
 * @return int32_t 0=无故障或 VBUS 不在位（U13 未使能，不把悬空/无上拉读成故障）；
 *                  1=VBUS 在位且 FLG 为低（过流/过温）；
 *                  AXK_ERR_STATE=引脚未初始化
 * @note 只覆盖 U13；六路 SY6280 没有故障回读引脚。
 */
int32_t axk_power_ch_get_fault(void);

#endif /* AXK_POWER_CH_H */
