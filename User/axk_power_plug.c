/**
 * @file    axk_power_plug.c
 * @brief   Power 六路电流推断负载在位状态机实现（纯整数，无硬件/RTOS依赖）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-18
 */
#include <stddef.h>
#include "axk_power_plug.h"

#define AXK_POWER_PLUG_MASK   0x3FU

/**
 * @brief 将通道置为初始化：清已确认位/去抖计数，之后两路稳定样本静默建基线
 *
 * @param[in,out] *st  状态机，不可为空
 * @param[in]     ch   通道0~5
 * @return void
 */
static void axk_power_plug_enter_init(axk_power_plug_state_t *st, uint8_t ch)
{
    st->mode[ch] = AXK_POWER_PLUG_ST_INIT;
    st->quiet[ch] = 0U;
    st->trend[ch] = 0U;
    st->present_mask &= (uint8_t)~(1U << ch);
}

void axk_power_plug_apply_mask(axk_power_plug_state_t *st, uint8_t before, uint8_t after)
{
    uint8_t changed;
    uint8_t ch;

    if (st == NULL) {
        return;
    }
    before &= AXK_POWER_PLUG_MASK;
    after &= AXK_POWER_PLUG_MASK;
    changed = (uint8_t)(before ^ after);
    for (ch = 0U; ch < AXK_POWER_PLUG_CH_NUM; ch++) {
        if ((changed & (uint8_t)(1U << ch)) == 0U) {
            continue;
        }
        if ((after & (uint8_t)(1U << ch)) != 0U) {
            axk_power_plug_enter_init(st, ch);
        } else {
            st->mode[ch] = AXK_POWER_PLUG_ST_OFF;
            st->quiet[ch] = 0U;
            st->trend[ch] = 0U;
            st->present_mask &= (uint8_t)~(1U << ch);
        }
    }
}

uint8_t axk_power_plug_poll(axk_power_plug_state_t *st, const int32_t *ma,
                           uint8_t commanded_mask)
{
    uint8_t events = 0U;
    uint8_t commanded;
    uint8_t ch;

    if ((st == NULL) || (ma == NULL)) {
        return 0U;
    }
    commanded = (uint8_t)(commanded_mask & AXK_POWER_PLUG_MASK);
    for (ch = 0U; ch < AXK_POWER_PLUG_CH_NUM; ch++) {
        uint8_t bit = (uint8_t)(1U << ch);

        if ((commanded & bit) == 0U) {
            /* OFF时电流无观测意义：read8=0，不把0当拔出；清计数避免陈旧资格。 */
            st->mode[ch] = AXK_POWER_PLUG_ST_OFF;
            st->quiet[ch] = 0U;
            st->trend[ch] = 0U;
            st->present_mask &= (uint8_t)~bit;
            continue;
        }
        if (st->mode[ch] == AXK_POWER_PLUG_ST_OFF) {
            /* 自动boot-on等非tools/call路径首次看到ON：同样静默初始化。 */
            axk_power_plug_enter_init(st, ch);
        }

        if (st->mode[ch] == AXK_POWER_PLUG_ST_INIT) {
            if (ma[ch] > (int32_t)AXK_PLUG_ON_MA) {
                if (st->trend[ch] != 1U) {
                    st->trend[ch] = 1U;     /* 高/低方向必须连续同向，反向先清零 */
                    st->quiet[ch] = 0U;
                }
                if (st->quiet[ch] < AXK_PLUG_ON_QUIET) {
                    st->quiet[ch]++;
                }
                if (st->quiet[ch] >= AXK_PLUG_ON_QUIET) {
                    st->mode[ch] = AXK_POWER_PLUG_ST_PRESENT;
                    st->quiet[ch] = 0U;
                    st->trend[ch] = 0U;
                    st->present_mask |= bit;   /* 静默建立基线，不产生事件 */
                }
            } else if (ma[ch] < (int32_t)AXK_PLUG_OFF_MA) {
                if (st->trend[ch] != 2U) {
                    st->trend[ch] = 2U;
                    st->quiet[ch] = 0U;
                }
                if (st->quiet[ch] < AXK_PLUG_QUIET) {
                    st->quiet[ch]++;
                }
                if (st->quiet[ch] >= AXK_PLUG_QUIET) {
                    st->mode[ch] = AXK_POWER_PLUG_ST_ABSENT;
                    st->quiet[ch] = 0U;
                    st->trend[ch] = 0U;        /* 同样是静默基线，不产生事件 */
                }
            } else {
                st->quiet[ch] = 0U;            /* 5~7mA带内：保持未知，不凭带内值定性 */
                st->trend[ch] = 0U;
            }
            continue;
        }

        if (st->mode[ch] == AXK_POWER_PLUG_ST_PRESENT) {
            if (ma[ch] < (int32_t)AXK_PLUG_OFF_MA) {
                if (st->quiet[ch] < AXK_PLUG_QUIET) {
                    st->quiet[ch]++;
                }
                if (st->quiet[ch] >= AXK_PLUG_QUIET) {
                    st->mode[ch] = AXK_POWER_PLUG_ST_ABSENT;
                    st->quiet[ch] = 0U;
                    st->present_mask &= (uint8_t)~bit;
                    events |= bit;
                }
            } else if (ma[ch] > (int32_t)AXK_PLUG_ON_MA) {
                st->quiet[ch] = 0U;            /* 仍强有载：清掉短暂低计数 */
            } else {
                st->quiet[ch] = 0U;            /* 带内保持当前确认状态 */
            }
        } else { /* AXK_POWER_PLUG_ST_ABSENT */
            if (ma[ch] > (int32_t)AXK_PLUG_ON_MA) {
                if (st->quiet[ch] < AXK_PLUG_ON_QUIET) {
                    st->quiet[ch]++;
                }
                if (st->quiet[ch] >= AXK_PLUG_ON_QUIET) {
                    st->mode[ch] = AXK_POWER_PLUG_ST_PRESENT;
                    st->quiet[ch] = 0U;
                    st->present_mask |= bit;
                    events |= bit;
                }
            } else {
                st->quiet[ch] = 0U;
            }
        }
    }
    return events;
}

uint8_t axk_power_plug_present_mask(const axk_power_plug_state_t *st)
{
    return (st == NULL) ? 0U : st->present_mask;
}
