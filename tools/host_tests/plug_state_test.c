/**
 * @file    plug_state_test.c
 * @brief   Power六路插拔纯状态机宿主断言（不依赖板子/RTOS）
 * @note    v0.2.16：电流变化量 + 2拍确认 + 空载底噪带回拔。
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "axk_power_plug.h"

static unsigned int s_checks;
static unsigned int s_fail;

static void check(int cond, const char *name)
{
    s_checks++;
    if (cond == 0) {
        printf("FAIL %s\n", name);
        s_fail++;
    }
}

static void fill(int32_t ma[AXK_POWER_PLUG_CH_NUM], int32_t v)
{
    unsigned int i;
    for (i = 0U; i < AXK_POWER_PLUG_CH_NUM; i++) {
        ma[i] = v;
    }
}

static uint8_t poll(axk_power_plug_state_t *st, int32_t v, uint8_t mask)
{
    int32_t ma[AXK_POWER_PLUG_CH_NUM];
    fill(ma, v);
    return axk_power_plug_poll(st, ma, mask);
}

int main(void)
{
    axk_power_plug_state_t s;
    const uint8_t m1 = 0x01U;
    const uint8_t m2 = 0x03U;
    int32_t mix[AXK_POWER_PLUG_CH_NUM];
    uint8_t ev;
    int ok;

    /* 1) 核心：空载→插入3mA（低于旧7/5mA绝对门限）→拔出。变化量3mA、连续2拍确认。 */
    memset(&s, 0, sizeof(s));
    check(axk_power_plug_present_mask(&s) == 0U, "init read8=0");
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(s.mode[0] == AXK_POWER_PLUG_ST_INIT, "host-on enters INIT");
    check(poll(&s, 0, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_INIT && s.present_mask == 0U,
          "low: first idle snapshot is baseline draft only");
    check(poll(&s, 0, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_ABSENT && s.present_mask == 0U,
          "low: second consistent idle snapshot establishes ABSENT silently");
    check(poll(&s, AXK_PLUG_DELTA_MA, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_ABSENT &&
          s.present_mask == 0U, "low: first +DELTA snapshot is candidate only, no event");
    ev = poll(&s, AXK_PLUG_DELTA_MA, m1);
    check(ev == m1 && s.mode[0] == AXK_POWER_PLUG_ST_PRESENT && s.present_mask == m1,
          "low: second +DELTA snapshot confirms insert below old 7mA threshold");
    check(poll(&s, AXK_PLUG_DELTA_MA, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_PRESENT,
          "low: steady new level no duplicate event");
    check(poll(&s, 0, m1) == 0U && s.present_mask == m1 && s.mode[0] == AXK_POWER_PLUG_ST_PRESENT,
          "low: first drop snapshot is removal candidate only");
    ev = poll(&s, 0, m1);
    check(ev == m1 && s.present_mask == 0U && s.mode[0] == AXK_POWER_PLUG_ST_ABSENT,
          "low: second drop snapshot confirms removal (read8=0)");

    /* 1b) 空载底噪1mA时，+3mA到4mA再回1mA，Δ相对基线仍为3mA。 */
    memset(&s, 0, sizeof(s));
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 1, m1) == 0U && poll(&s, 1, m1) == 0U &&
          s.mode[0] == AXK_POWER_PLUG_ST_ABSENT, "idle floor 1mA establishes ABSENT");
    check(poll(&s, 4, m1) == 0U && poll(&s, 4, m1) == m1 && s.present_mask == m1,
          "delta +3mA above 1mA idle baseline confirms insert");
    check(poll(&s, 1, m1) == 0U && poll(&s, 1, m1) == m1 && s.present_mask == 0U,
          "delta -3mA back to 1mA idle baseline confirms removal");

    /* 2) 上电ON时已带4mA低电流负载（旧固件>7mA才认）：静默建立PRESENT，拔出不发假插入。 */
    memset(&s, 0, sizeof(s));
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 4, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_INIT &&
          s.present_mask == 0U, "pre-attached 4mA: INIT draft silent");
    ev = poll(&s, 4, m1);
    check(ev == 0U && s.mode[0] == AXK_POWER_PLUG_ST_PRESENT && s.present_mask == m1,
          "pre-attached 4mA baseline classified PRESENT silently (old threshold would say absent)");
    check(poll(&s, 4, m1) == 0U && s.present_mask == m1, "pre-attached steady no event");
    check(poll(&s, 0, m1) == 0U && s.present_mask == m1, "pre-attached removal first low no event");
    ev = poll(&s, 0, m1);
    check(ev == m1 && s.present_mask == 0U && s.mode[0] == AXK_POWER_PLUG_ST_ABSENT,
          "pre-attached low load removal reports value0 after confirmation");

    /* 3) 低于变化门限的2mA缓/阶跃不被当作插入；基线慢慢跟随而不积累假事件。 */
    memset(&s, 0, sizeof(s));
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 0, m1) == 0U && poll(&s, 0, m1) == 0U, "sub-delta: idle baseline ABSENT");
    ok = 1;
    for (int i = 0; i < 8; i++) {
        ev = poll(&s, 2, m1);
        if (ev != 0U || s.present_mask != 0U || s.mode[0] != AXK_POWER_PLUG_ST_ABSENT) {
            ok = 0;
        }
    }
    check(ok, "sub-delta +2mA step stays ABSENT (below 3mA sensitivity)");
    check(poll(&s, 0, m1) == 0U && s.present_mask == 0U, "return from sub-delta no event");

    /* 4) 单次尖峰/毛刺不触发，反向一拍即取消候选。 */
    memset(&s, 0, sizeof(s));
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 5, m1) == 0U && poll(&s, 5, m1) == 0U &&
          s.mode[0] == AXK_POWER_PLUG_ST_PRESENT, "spike base 5mA PRESENT");
    check(poll(&s, 0, m1) == 0U && s.present_mask == m1 && s.mode[0] == AXK_POWER_PLUG_ST_PRESENT,
          "single low spike while PRESENT only candidate, no event");
    check(poll(&s, 5, m1) == 0U && s.present_mask == m1,
          "return to level cancels removal candidate");
    check(poll(&s, 10, m1) == 0U && s.present_mask == m1,
          "single high spike while PRESENT produces no insert event");
    check(poll(&s, 5, m1) == 0U && s.present_mask == m1 && s.mode[0] == AXK_POWER_PLUG_ST_PRESENT,
          "return from high spike is not treated as removal");
    memset(&s, 0, sizeof(s));
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 0, m1) == 0U && poll(&s, 0, m1) == 0U, "spike base idle ABSENT");
    check(poll(&s, 10, m1) == 0U && s.present_mask == 0U, "single high spike while ABSENT only candidate");
    check(poll(&s, 0, m1) == 0U && s.present_mask == 0U, "return to idle cancels insert candidate");
    ok = 1;
    for (int i = 0; i < 8; i++) {
        ev = poll(&s, (i & 1) ? 0 : 10, m1);
        if (ev != 0U || s.present_mask != 0U) {
            ok = 0;
        }
    }
    check(ok, "alternating high/idle spikes never form two consecutive same-direction candidates");

    /* 5) 候选必须连续同向：中间一拍未达门限就作废，下一拍重新从1计数。 */
    memset(&s, 0, sizeof(s));
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 0, m1) == 0U && poll(&s, 0, m1) == 0U, "candidate: idle baseline ABSENT");
    check(poll(&s, 5, m1) == 0U && s.pending[0] == 1U && s.mode[0] == AXK_POWER_PLUG_ST_ABSENT,
          "candidate: first high opens candidate");
    check(poll(&s, 1, m1) == 0U && s.pending[0] == 0U && s.mode[0] == AXK_POWER_PLUG_ST_ABSENT,
          "candidate: one non-candidate sample cancels without event");
    check(poll(&s, 5, m1) == 0U && s.pending[0] == 1U, "candidate: restarts at count1");
    ev = poll(&s, 5, m1);
    check(ev == m1 && s.present_mask == m1, "candidate: two immediate same-direction samples confirm");
    check(poll(&s, 0, m1) == 0U && s.present_mask == m1, "candidate: present first low candidate");
    check(poll(&s, 5, m1) == 0U && s.present_mask == m1 && s.pending[0] == 0U,
          "candidate: recovery sample cancels removal qualification");
    check(poll(&s, 0, m1) == 0U && s.present_mask == m1, "candidate: low again only starts new count");
    ev = poll(&s, 0, m1);
    check(ev == m1 && s.present_mask == 0U, "candidate: second consecutive low then confirms removal");

    /* 6) INIT两拍须一致（差<DELTA）；方向切换/大幅跳变重新取基准，不产生事件。 */
    memset(&s, 0, sizeof(s));
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 0, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_INIT && s.pending[0] == 1U,
          "init: first snapshot is draft only");
    check(poll(&s, AXK_PLUG_DELTA_MA, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_INIT &&
          s.pending[0] == 1U && s.present_mask == 0U,
          "init: large jump re-anchors draft, still INIT no event");
    check(poll(&s, AXK_PLUG_DELTA_MA, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_PRESENT &&
          s.present_mask == m1,
          "init: next consistent snapshot commits PRESENT baseline silently");
    memset(&s, 0, sizeof(s));
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 10, m1) == 0U && poll(&s, 0, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_INIT &&
          s.pending[0] == 1U, "init: high->low jump re-anchors draft, not yet classified");
    check(poll(&s, 0, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_ABSENT &&
          s.present_mask == 0U, "init: low consistent pair commits ABSENT silently");

    /* 7) 主机控电静默语义保持：OFF/ON不产生通知、不残留跨控电候选。 */
    memset(&s, 0, sizeof(s));
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 10, m1) == 0U && poll(&s, 10, m1) == 0U &&
          s.mode[0] == AXK_POWER_PLUG_ST_PRESENT, "host: ON with load establishes PRESENT silently");
    axk_power_plug_apply_mask(&s, m1, 0U);
    check(s.present_mask == 0U && s.mode[0] == AXK_POWER_PLUG_ST_OFF,
          "host-off clears read8 and baseline silently");
    check(poll(&s, 10, 0U) == 0U && poll(&s, 0, 0U) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_OFF &&
          s.present_mask == 0U, "host-off ignores current changes no events");
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(s.mode[0] == AXK_POWER_PLUG_ST_INIT && s.pending[0] == 0U && s.present_mask == 0U &&
          s.base_q4[0] == 0, "host-on re-enters INIT and clears old baseline/candidate");
    check(poll(&s, 10, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_INIT,
          "host re-on first sample is fresh baseline draft only");
    check(poll(&s, 10, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_PRESENT && s.present_mask == m1,
          "host re-on with load establishes silent PRESENT (no delayed insert/remove)");
    check(poll(&s, 10, m1) == 0U && s.present_mask == m1, "host re-on steady no duplicate");

    /* 7b) OFF期间拔出、ON空载：只静默建ABSENT基线，不补发value=0；之后真实插入报一次。 */
    axk_power_plug_apply_mask(&s, m1, 0U);
    (void)poll(&s, 0, 0U);
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 0, m1) == 0U && poll(&s, 0, m1) == 0U &&
          s.mode[0] == AXK_POWER_PLUG_ST_ABSENT && s.present_mask == 0U,
          "off-period removal: ON empty re-baselines ABSENT silently (no stale insert)");
    check(poll(&s, 10, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_ABSENT,
          "off-period removal: later insert first candidate no event");
    ev = poll(&s, 10, m1);
    check(ev == m1 && s.present_mask == m1, "off-period removal: later insert confirms value1");

    /* 7c) 候选等待期间主机控电：旧候选必须失效，重ON后的基线静默。 */
    memset(&s, 0, sizeof(s));
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 0, m1) == 0U && poll(&s, 0, m1) == 0U, "pending-clear: idle ABSENT");
    check(poll(&s, 10, m1) == 0U && s.pending[0] == 1U, "pending-clear: first high candidate pending");
    axk_power_plug_apply_mask(&s, m1, 0U);
    (void)poll(&s, 10, 0U);
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(s.mode[0] == AXK_POWER_PLUG_ST_INIT && s.pending[0] == 0U && s.present_mask == 0U,
          "pending-clear: mask change drops pending candidate");
    check(poll(&s, 10, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_INIT, "pending-clear: re-on draft only");
    ev = poll(&s, 10, m1);
    check(ev == 0U && s.mode[0] == AXK_POWER_PLUG_ST_PRESENT && s.present_mask == m1,
          "pending-clear: old pending cannot leak as insert event after re-on");

    /* 7d) 同值重写no-op；部分mask只影响变更位，通道互相独立。 */
    memset(&s, 0, sizeof(s));
    check(poll(&s, 10, m2) == 0U && poll(&s, 10, m2) == 0U && s.present_mask == m2,
          "two channels establish PRESENT silently");
    axk_power_plug_apply_mask(&s, m2, m2);
    check(s.present_mask == m2 && s.mode[0] == AXK_POWER_PLUG_ST_PRESENT &&
          s.mode[1] == AXK_POWER_PLUG_ST_PRESENT, "no-op mask write keeps PRESENT state/baseline");
    axk_power_plug_apply_mask(&s, m2, 0x01U);
    check(s.present_mask == 0x01U && s.mode[1] == AXK_POWER_PLUG_ST_OFF &&
          s.mode[0] == AXK_POWER_PLUG_ST_PRESENT, "partial mask only OFF changed channel");
    fill(mix, 10);
    mix[1] = 0;
    ev = axk_power_plug_poll(&s, mix, 0x01U);
    check(ev == 0U && s.present_mask == 0x01U, "ch1 unaffected; OFF ch2 current ignored");
    fill(mix, 10);
    ev = axk_power_plug_poll(&s, mix, m2);
    check(ev == 0U && s.present_mask == 0x01U && s.mode[1] == AXK_POWER_PLUG_ST_INIT,
          "re-enabled ch2 starts INIT with first draft, no event");
    ev = axk_power_plug_poll(&s, mix, m2);
    check(ev == 0U && s.present_mask == m2, "ch2 baseline completes silently");

    /* 8) 动态负载（类呼吸灯6~17mA）的自身起伏不能当拔出/插入；真正拔到0仍应报出。 */
    {
        static const int32_t wave[] = { 17, 16, 14, 12, 10, 8, 6, 7, 9, 11, 13, 15 };
        unsigned int i;
        unsigned int n;

        memset(&s, 0, sizeof(s));
        axk_power_plug_apply_mask(&s, 0U, m1);
        check(poll(&s, 17, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_INIT,
              "breathing: first high is INIT draft");
        check(poll(&s, 16, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_PRESENT &&
              s.present_mask == m1, "breathing: second stable high commits PRESENT silently");
        ok = 1;
        for (n = 0U; n < 3U; n++) {
            for (i = 0U; i < (unsigned int)(sizeof(wave) / sizeof(wave[0])); i++) {
                ev = poll(&s, wave[i], m1);
                if (ev != 0U || s.present_mask != m1 || s.mode[0] != AXK_POWER_PLUG_ST_PRESENT) {
                    ok = 0;
                }
            }
        }
        check(ok, "breathing-like 6..17mA self-modulation creates no false plug events");
        check(poll(&s, 0, m1) == 0U && s.present_mask == m1 &&
              s.mode[0] == AXK_POWER_PLUG_ST_PRESENT, "breathing then unplug: first low is candidate only");
        ev = poll(&s, 0, m1);
        check(ev == m1 && s.present_mask == 0U && s.mode[0] == AXK_POWER_PLUG_ST_ABSENT,
              "breathing then unplug: sustained near-zero confirms removal");
    }

    /* 9) 无载通道的极缓上漂由EMA基线跟随，不能积累成假插入；之后真实阶跃照常报出。 */
    memset(&s, 0, sizeof(s));
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 0, m1) == 0U && poll(&s, 0, m1) == 0U, "drift: idle ABSENT");
    ok = 1;
    for (int step = 0; step <= 60; step++) {
        int32_t v = step / 4;                 /* 0→15mA，约0.25mA/250ms≈1mA/s */
        for (int rep = 0; rep < 4; rep++) {
            ev = poll(&s, v, m1);
            if (ev != 0U || s.present_mask != 0U || s.mode[0] != AXK_POWER_PLUG_ST_ABSENT) {
                ok = 0;
            }
        }
    }
    check(ok, "slow 0->15mA upward drift is tracked by baseline, no false insert event");
    check(poll(&s, 18, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_ABSENT,
          "drift then real +3mA step opens insert candidate");
    ev = poll(&s, 18, m1);
    check(ev == m1 && s.present_mask == m1 && s.mode[0] == AXK_POWER_PLUG_ST_PRESENT,
          "drift then real step confirms insert against adapted baseline");

    /* 10) 在位负载缓慢下漂不误报拔出；真正跌到空载底噪带才报。 */
    memset(&s, 0, sizeof(s));
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 20, m1) == 0U && poll(&s, 20, m1) == 0U &&
          s.mode[0] == AXK_POWER_PLUG_ST_PRESENT, "present drift base 20mA");
    ok = 1;
    for (int step = 0; step <= 36; step++) {
        int32_t v = 20 - step / 4;            /* 20→11mA，约1mA/s慢下漂 */
        for (int rep = 0; rep < 4; rep++) {
            ev = poll(&s, v, m1);
            if (ev != 0U || s.present_mask != m1 || s.mode[0] != AXK_POWER_PLUG_ST_PRESENT) {
                ok = 0;
            }
        }
    }
    check(ok, "slow downward drift 20->11mA while still conducting produces no false removal");
    check(poll(&s, 0, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_PRESENT,
          "after drift, abrupt near-zero first sample is candidate only");
    ev = poll(&s, 0, m1);
    check(ev == m1 && s.present_mask == 0U && s.mode[0] == AXK_POWER_PLUG_ST_ABSENT,
          "after drift, sustained near-zero confirms removal");

    /* 11) 负值/超大 defensive clamp：不应产生跳变或事件。 */
    memset(&s, 0, sizeof(s));
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 5, m1) == 0U && poll(&s, 5, m1) == 0U, "clamp: baseline PRESENT");
    check(poll(&s, -100, m1) == 0U && s.present_mask == m1, "clamp: negative reading treated as zero for candidate");
    check(poll(&s, -100, m1) == m1 && s.present_mask == 0U, "clamp: second zero-like reading confirms removal");

    printf("power_plug_state_test: %u checks, %u failed\n", s_checks, s_fail);
    return (s_fail == 0U) ? 0 : 1;
}
