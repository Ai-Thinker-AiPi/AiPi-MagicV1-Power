/**
 * @file    axk_clock.c
 * @brief   系统时钟初始化实现（HSE 优先，120 MHz）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 */

#include "axk_clock.h"

/**
 * @brief 空转等待（不依赖 SysTick，时钟切换前后都能用）
 *
 * @param[in]  loops    最长空转次数（8 MHz HSI 下每轮约 1.1 us，180 k ≈ 200 ms）
 * @return     uint8_t  1: 已起振，0: 超时未起振
 * @note  每轮先查 HSERDY，起振就提前退出，正常情况只等几 ms
 */
static uint8_t axk_clock_wait_hse(uint32_t loops)
{
    uint32_t cnt;

    for (cnt = 0U; cnt < loops; cnt++) {
        if ((RCC->CTLR & RCC_HSERDY) != 0U) {
            return 1U;      /* 起振了就不用再等 */
        }
        __asm volatile ("nop");
    }

    return ((RCC->CTLR & RCC_HSERDY) != 0U) ? 1U : 0U;
}

/**
 * @brief 等待 PLL 锁定
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 已锁定
 *              - AXK_ERR_TIMEOUT: 超时
 */
static int32_t axk_clock_wait_pll(void)
{
    uint32_t guard = 1000000U;

    while ((RCC->CTLR & RCC_PLLRDY) == 0U) {
        if (--guard == 0U) {
            return AXK_ERR_TIMEOUT;
        }
    }

    return AXK_OK;
}

/**
 * @brief 按给定来源配置 PLL 到 120 MHz 并切换系统时钟
 *
 * @param[in]  use_hse  1: PLL 取自 HSE（8 MHz x15），0: 取自 HSI（8 MHz x15）
 * @return     int32_t  操作状态
 *              - AXK_OK: 切换成功
 *              - AXK_ERR_TIMEOUT: PLL 锁定或时钟切换超时
 * @note  AHB/1、APB2/2、APB1/2；切换前 PLL 先关断，避免改分频时抖动
 */
static int32_t axk_clock_set_pll(int use_hse)
{
    uint32_t cfgr;
    uint32_t guard = 1000000U;

    /* 1) 先切回 HSI、关 PLL，才能安全改分频与倍频 */
    RCC->CFGR0 &= ~RCC_SW;
    while ((RCC->CFGR0 & RCC_SWS) != 0U) {
        if (--guard == 0U) {
            return AXK_ERR_TIMEOUT;
        }
    }
    RCC->CTLR &= ~RCC_PLLON;
    guard = 1000000U;
    while ((RCC->CTLR & RCC_PLLRDY) != 0U) {
        if (--guard == 0U) {
            return AXK_ERR_TIMEOUT;
        }
    }

    /* 2) 分频：AHB=/1、APB2=/2、APB1=/2 */
    cfgr  = RCC->CFGR0;
    cfgr &= ~(RCC_HPRE | RCC_PPRE1 | RCC_PPRE2);
    cfgr |= (RCC_HPRE_DIV1 | RCC_PPRE2_DIV2 | RCC_PPRE1_DIV2);
    cfgr &= ~(RCC_PLLSRC | RCC_PLLXTPRE | RCC_PLLMULL);
    if (use_hse != 0) {
        cfgr |= (RCC_PLLSRC_HSE | RCC_PLLXTPRE_HSE | RCC_PLLMULL15);
    } else {
        /* HSI 不分频（8 MHz）后 x15 */
        EXTEN->EXTEN_CTR |= EXTEN_PLL_HSI_PRE;
        cfgr |= RCC_PLLMULL15;
    }
    RCC->CFGR0 = cfgr;

    /* 3) 开 PLL 并等待锁定 */
    RCC->CTLR |= RCC_PLLON;
    if (axk_clock_wait_pll() != AXK_OK) {
        return AXK_ERR_TIMEOUT;
    }

    /* 4) 切 SYSCLK 到 PLL 并确认 */
    RCC->CFGR0 = (RCC->CFGR0 & ~RCC_SW) | RCC_SW_PLL;
    guard = 1000000U;
    while ((RCC->CFGR0 & RCC_SWS) != 0x08U) {
        if (--guard == 0U) {
            return AXK_ERR_TIMEOUT;
        }
    }

    return AXK_OK;
}

/**
 * @brief 初始化系统时钟：HSE x15 = 120 MHz，失败回落 HSI x15 = 120 MHz
 *
 * @return int32_t 实际使用的时钟源
 *              - AXK_CLOCK_SRC_HSE: 外置晶振起振，PLL 取自 HSE
 *              - AXK_CLOCK_SRC_HSI: 晶振未起振，PLL 取自内部 RC
 *              - AXK_ERR_TIMEOUT: PLL 未能锁定（不应发生，属严重异常）
 * @note  分频：AHB = 120 MHz、APB2 = 60 MHz、APB1 = 60 MHz；
 *        APB2 取 /2 是为了让 ADC 时钟 = 72/8 = 7.5 MHz（器件上限 14 MHz）。
 *        必须在 FreeRTOS 调度器启动前调用
 */
int32_t axk_clock_init(void)
{
    int32_t  ret;
    uint8_t  hse_ok;
    uint32_t wait_loops = AXK_CLOCK_HSE_WAIT_MS * 900U;     /* 8 MHz 下每轮约 1.1 us → 200 ms */

    /* 1) 拉起外置晶振，给足起振时间（厂商默认只等几 ms，冷启动常不够） */
    RCC->CTLR |= RCC_HSEON;
    hse_ok = axk_clock_wait_hse(wait_loops);

    /* 2) 起振成功用 HSE，否则用 HSI（两者都是 8 MHz x15 = 120 MHz） */
    if (hse_ok != 0U) {
        ret = axk_clock_set_pll(1);
        if (ret == AXK_OK) {
            return AXK_CLOCK_SRC_HSE;
        }
    }

    ret = axk_clock_set_pll(0);
    if (ret != AXK_OK) {
        return ret;
    }

    return AXK_CLOCK_SRC_HSI;
}

/**
 * @brief 读取当前实际时钟源（按寄存器判断，不看缓存值）
 *
 * @return axk_clock_src_t 时钟源
 */
axk_clock_src_t axk_clock_get_src(void)
{
    uint32_t cfgr = RCC->CFGR0;

    /* 必须同时看 SWS 实际状态与 PLL 源：仅看 PLLSRC 会把“请求用 HSE 但未切过去”误报。 */
    if (((cfgr & RCC_SWS) == RCC_SWS_PLL) && ((cfgr & RCC_PLLSRC) != 0U)) {
        return AXK_CLOCK_SRC_HSE;
    }

    return AXK_CLOCK_SRC_HSI;
}
