/**
 * @file    axk_clock.h
 * @brief   系统时钟初始化：优先外置晶振，满频 120 MHz
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 * @note    不复用厂商 SetSysClock()：本板实测其 HSE 分支不生效。此处自行配置并校验
 *          实际 SWS 状态；HSE 失败安全回落 HSI，并通过 DDCP 健康位上报降级
 */

#ifndef AXK_CLOCK_H
#define AXK_CLOCK_H

#include "axk_board.h"

#define AXK_CLOCK_TARGET_HZ     120000000U  /**< 实测可用最高主频（PLL x15） */
#define AXK_CLOCK_HSE_WAIT_MS   200U        /**< 冷启动等晶振起振的上限（ms） */

/**
 * @brief 时钟源
 */
typedef enum {
    AXK_CLOCK_SRC_HSE = 0,  /**< 外置晶振（精确） */
    AXK_CLOCK_SRC_HSI = 1   /**< 内部 RC（晶振未起振时的回落） */
} axk_clock_src_t;

/**
 * @brief 初始化系统时钟：HSE x15 = 120 MHz，失败回落 HSI x15 = 120 MHz
 *
 * @return int32_t 实际使用的时钟源
 *              - AXK_CLOCK_SRC_HSE: 外置晶振起振，PLL 取自 HSE
 *              - AXK_CLOCK_SRC_HSI: 晶振未起振，PLL 取自内部 RC
 *              - AXK_ERR_TIMEOUT: PLL 未能锁定（不应发生，属严重异常）
 * @note  分频：AHB = 120 MHz、APB2 = 60 MHz、APB1 = 60 MHz；
 *        APB2 取 /2 后 ADC 再 /8，ADC 时钟 = 60/8 = 7.5 MHz（器件上限 14 MHz）。
 *        必须在 FreeRTOS 调度器启动前调用
 */
int32_t axk_clock_init(void);

/**
 * @brief 读取当前实际时钟源（按寄存器判断，不看缓存值）
 *
 * @return axk_clock_src_t 时钟源
 */
axk_clock_src_t axk_clock_get_src(void);

#endif /* AXK_CLOCK_H */
