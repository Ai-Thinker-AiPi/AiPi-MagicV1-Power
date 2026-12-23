/**
 * @file    axk_power_plug.c
 * @brief   Power 六路电流变化推断负载在位状态机实现（纯整数，无硬件/RTOS依赖）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-23
 */
#include <stddef.h>
#include "axk_power_plug.h"

#define AXK_POWER_PLUG_MASK       0x3FU
#define AXK_POWER_PLUG_MA_MAX     4095    /* 约3.3A@10mΩ×100，已高于本板ADC满轨电流 */
#define AXK_POWER_PLUG_Q4_SHIFT   4U
#define AXK_POWER_PLUG_Q4_HALF    (1 << (AXK_POWER_PLUG_Q4_SHIFT - 1U))

/**
 * @brief 电流快照mA钳位到状态机内部可表示范围
 *
 * @param[in] ma 采样快照mA（物理上非负，防御性钳位）
 * @return int32_t 0..4095
 */
static int32_t axk_power_plug_clamp_ma(int32_t ma)
{
    if (ma < 0) {
        return 0;
    }
    if (ma > AXK_POWER_PLUG_MA_MAX) {
        return AXK_POWER_PLUG_MA_MAX;
    }
    return ma;
}

/**
 * @brief 参考基线Q4转回四舍五入的整数mA
 *
 * @param[in] *st 状态机，不可为空
 * @param[in]  ch 通道0~5
 * @return int32_t 基线mA（非负）
 */
static int32_t axk_power_plug_base_ma(const axk_power_plug_state_t *st, uint8_t ch)
{
    return (int32_t)((uint32_t)st->base_q4[ch] + (uint32_t)AXK_POWER_PLUG_Q4_HALF) >>
           AXK_POWER_PLUG_Q4_SHIFT;
}

/**
 * @brief 以1/8 EMA缓慢跟踪缓漂（Q4定点，避免整数除法的死区）；不追大幅单步
 *
 * @param[in,out] *st 状态机，不可为空
 * @param[in]     ch  通道0~5
 * @param[in]     ma  当前快照mA（已钳位）
 * @return void
 * @note 仅在无候选等待时调用。候选等待期间冻结基线，确保连续两拍用同一参考判断。
 */
static void axk_power_plug_track_base(axk_power_plug_state_t *st, uint8_t ch, int32_t ma)
{
    int32_t cur_q4 = ma << AXK_POWER_PLUG_Q4_SHIFT;
    int32_t diff = cur_q4 - (int32_t)st->base_q4[ch];
    int32_t half = 1 << (AXK_PLUG_BASE_SHIFT - 1U);
    int32_t step;

    if (diff >= 0) {
        step = (diff + half) >> AXK_PLUG_BASE_SHIFT;
    } else {
        step = -(((-diff) + half) >> AXK_PLUG_BASE_SHIFT);
    }
    st->base_q4[ch] = (uint16_t)((int32_t)st->base_q4[ch] + step);
}

/**
 * @brief 将通道置为初始化：清已确认位、候选与旧基线，等待静默建立新基线
 *
 * @param[in,out] *st  状态机，不可为空
 * @param[in]     ch   通道0~5
 * @return void
 */
static void axk_power_plug_enter_init(axk_power_plug_state_t *st, uint8_t ch)
{
    st->mode[ch] = AXK_POWER_PLUG_ST_INIT;
    st->pending[ch] = 0;
    st->base_q4[ch] = 0U;
    st->present_mask &= (uint8_t)~(1U << ch);
}

/**
 * @brief 将通道置为命令OFF：清已确认位、候选与基线
 *
 * @param[in,out] *st  状态机，不可为空
 * @param[in]     ch   通道0~5
 * @return void
 */
static void axk_power_plug_enter_off(axk_power_plug_state_t *st, uint8_t ch)
{
    st->mode[ch] = AXK_POWER_PLUG_ST_OFF;
    st->pending[ch] = 0;
    st->base_q4[ch] = 0U;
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
            axk_power_plug_enter_off(st, ch);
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
        int32_t cur;
        int32_t delta;
        int8_t cand = 0;              /* 0=无候选，+1=ΔI上升，-1=ΔI下降且落回底噪 */

        if ((commanded & bit) == 0U) {
            /* OFF时电流无观测意义：read8=0，不把0当拔出；清基线避免陈旧资格。 */
            axk_power_plug_enter_off(st, ch);
            continue;
        }
        if (st->mode[ch] == AXK_POWER_PLUG_ST_OFF) {
            /* 自动boot-on等非tools/call路径首次看到ON：同样静默初始化。 */
            axk_power_plug_enter_init(st, ch);
        }

        cur = axk_power_plug_clamp_ma(ma[ch]);

        if (st->mode[ch] == AXK_POWER_PLUG_ST_INIT) {
            if (st->pending[ch] == 0) {
                st->base_q4[ch] = (uint16_t)(cur << AXK_POWER_PLUG_Q4_SHIFT);
                st->pending[ch] = 1;
                continue;
            }
            /* 第二拍与首拍差≥DELTA：视为仍在大幅变动，重新以本拍为基准首拍。 */
            delta = cur - axk_power_plug_base_ma(st, ch);
            if ((delta >= AXK_PLUG_INIT_STABLE_MA) || (-delta >= AXK_PLUG_INIT_STABLE_MA)) {
                st->base_q4[ch] = (uint16_t)(cur << AXK_POWER_PLUG_Q4_SHIFT);
                st->pending[ch] = 1;
                continue;
            }
            /* 两拍一致：取Q4均值作静默基线，仅用于初始化分档，不产生通知。 */
            st->base_q4[ch] = (uint16_t)(((uint32_t)st->base_q4[ch] +
                                          ((uint32_t)cur << AXK_POWER_PLUG_Q4_SHIFT) + 1U) >> 1);
            st->pending[ch] = 0;
            if (axk_power_plug_base_ma(st, ch) >= AXK_PLUG_DELTA_MA) {
                st->mode[ch] = AXK_POWER_PLUG_ST_PRESENT;
                st->present_mask |= bit;
            } else {
                st->mode[ch] = AXK_POWER_PLUG_ST_ABSENT;
                st->present_mask &= (uint8_t)~bit;
            }
            continue;
        }

        delta = cur - axk_power_plug_base_ma(st, ch);
        if (st->mode[ch] == AXK_POWER_PLUG_ST_ABSENT) {
            if (delta >= AXK_PLUG_DELTA_MA) {
                cand = 1;             /* 相对基线显著上升：插入候选 */
            }
        } else { /* AXK_POWER_PLUG_ST_PRESENT */
            /* 相对基线显著下降且已回落到空载底噪带才算拔出候选；负载自身电流起伏不误报。 */
            if ((delta <= -AXK_PLUG_DELTA_MA) && (cur <= AXK_PLUG_IDLE_MA)) {
                cand = -1;            /* 显著下降并落到空载带：拔出候选 */
            }
        }

        if (cand != 0) {
            if (cand > 0) {
                if (st->pending[ch] > 0) {
                    if (st->pending[ch] < 127) {
                        st->pending[ch]++;
                    }
                } else {
                    st->pending[ch] = 1;
                }
            } else {
                if (st->pending[ch] < 0) {
                    if (st->pending[ch] > -127) {
                        st->pending[ch]--;
                    }
                } else {
                    st->pending[ch] = -1;
                }
            }
            if (((st->pending[ch] > 0) ? (int32_t)st->pending[ch] : -(int32_t)st->pending[ch]) >=
                (int32_t)AXK_PLUG_CONFIRM_CNT) {
                st->pending[ch] = 0;
                if (cand > 0) {
                    st->mode[ch] = AXK_POWER_PLUG_ST_PRESENT;
                    st->present_mask |= bit;
                } else {
                    st->mode[ch] = AXK_POWER_PLUG_ST_ABSENT;
                    st->present_mask &= (uint8_t)~bit;
                }
                st->base_q4[ch] = (uint16_t)(cur << AXK_POWER_PLUG_Q4_SHIFT);
                events |= bit;
            }
            continue;                   /* 等待确认期间冻结基线：两拍必须相对同一参考 */
        }

        /* 无候选：清掉未成立的旧候选，仅让基线缓慢跟随温漂/小波动（不追单步）。 */
        st->pending[ch] = 0;
        axk_power_plug_track_base(st, ch, cur);
    }
    return events;
}

uint8_t axk_power_plug_present_mask(const axk_power_plug_state_t *st)
{
    return (st == NULL) ? 0U : st->present_mask;
}
