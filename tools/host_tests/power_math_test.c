/**
 * @file    power_math_test.c
 * @brief   Power 板纯整数测量算法的宿主断言测试（不依赖板子）
 */
#include <stdio.h>
#include <stdint.h>
#include "axk_power_math.h"

static unsigned int s_fail;
static unsigned int s_checks;

static void check(int cond, const char *name)
{
    s_checks++;
    if (cond == 0) {
        printf("FAIL %s\n", name);
        s_fail++;
    }
}

static int near(int32_t got, int32_t want, int32_t tol)
{
    int32_t d = got - want;
    return (d >= -tol) && (d <= tol);
}

int main(void)
{
    const uint32_t vref = 3300U;
    const int32_t  one_amp_code_q16 = 81344078;   /* 1.000 A 经 10 mΩ*100 的理想 1.000 V */
    const int32_t  delta = one_amp_code_q16;       /* 已扣零漂后的码差 */
    const int32_t  zero6mv_q16 = 488064;          /* 6 mV 零漂 ≈7.447 码的 Q16 值 */
    int32_t ua;

    check(AXK_POWER_MATH_ADC_FULL_SCALE == 4096U, "12-bit full scale is 4096 codes");
    check(AXK_POWER_MATH_SHUNT_MOHM == 10U && AXK_POWER_MATH_INA_GAIN == 100U, "BOM constants");
    check(axk_power_math_mean_q16(4095U * 256U, 256U) == (4095U << 16), "max mean q16 exact");
    check(axk_power_math_mean_q16(1241U * 256U + 128U, 256U) == 1241U * 65536U + 32768U,
          "half-code fraction survives averaging");
    check(axk_power_math_mean_q16(123U, 0U) == 0U, "zero count safe");
    check(axk_power_math_code_q16_to_uv(4095 << 16, vref) == 3299194, "full-scale voltage rounds");
    check(axk_power_math_code_q16_to_uv(65536, vref) == 806, "positive 1 code uv");
    check(axk_power_math_code_q16_to_uv(-65536, vref) == -806, "negative 1 code uv");
    ua = axk_power_math_delta_to_ua(delta, vref, 10U, 100U);
    check(near(ua, 1000000, 1), "1.000 A delta -> 1000000 uA");
    ua = axk_power_math_delta_to_ua((one_amp_code_q16 + zero6mv_q16) - zero6mv_q16,
                                    vref, 10U, 100U);
    check(near(ua, 1000000, 1), "zero-offset subtraction restores actual current");
    ua = axk_power_math_delta_to_ua(delta, vref, 20U, 50U);
    check(near(ua, 1000000, 1), "same R*G product gives same current");
    ua = axk_power_math_delta_to_ua(delta, vref, 10U, 200U);
    check(near(ua, 500000, 1), "doubling gain halves current for same Vout");
    ua = axk_power_math_delta_to_ua(-65536, vref, 10U, 100U);
    check(near(ua, -806, 1), "negative delta remains signed for caller clamp");
    check(axk_power_math_delta_to_ua(delta, vref, 0U, 100U) == 0, "zero shunt safe");
    check(axk_power_math_calibrate_ua(1000000, 0, 0) == 1000000, "cal identity");
    check(axk_power_math_calibrate_ua(1000000, 100000, 500) == 1100500, "cal +10%/+500uA");
    check(axk_power_math_calibrate_ua(1000000, -100000, -500) == 899500, "cal -10%/-500uA");
    check(axk_power_math_calibrate_ua(10683, -4024, 3305) == 13945, "CH3 10.683mA -> 13.945mA calibrated");
    check(axk_power_math_calibrate_low_ua(0, 10683U, 13945U) == 0, "low cal zero stays zero");
    check(axk_power_math_calibrate_low_ua(10683, 10683U, 13945U) == 13945, "low cal reaches 14mA knee");
    check(axk_power_math_calibrate_low_ua(5342, 10683U, 13945U) == 6973, "low cal midpoint monotonic");
    check(axk_power_math_ms_to_ticks_ceil(2U, 200U) == 1U, "2ms at 200Hz must be 1 tick");
    check(axk_power_math_ms_to_ticks_ceil(20U, 200U) == 4U, "20ms at 200Hz = 4 ticks");
    check(axk_power_math_ms_to_ticks_ceil(250U, 200U) == 50U, "250ms at 200Hz = 50 ticks");
    check(axk_power_math_ms_to_ticks_ceil(0U, 200U) == 0U, "0ms = 0 ticks");
    check(axk_power_math_ms_to_ticks_ceil(1U, 1000U) == 1U, "1ms at 1kHz = 1 tick");

    if (s_fail != 0U) {
        printf("power_math_test: %u FAILED\n", s_fail);
        return 1;
    }
    printf("power_math_test: all %u checks passed\n", s_checks);
    return 0;
}
