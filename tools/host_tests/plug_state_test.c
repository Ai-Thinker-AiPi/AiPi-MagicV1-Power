/**
 * @file    plug_state_test.c
 * @brief   Power六路插拔纯状态机宿主断言（不依赖板子/RTOS）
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

    /* 1) 控电ON带载：不报插入，read8最终如实为1；之后真实拔出/插入各报一次。 */
    memset(&s, 0, sizeof(s));
    check(axk_power_plug_present_mask(&s) == 0U, "init read8=0");
    check(poll(&s, 10, m1) == 0U && s.present_mask == 0U, "host-on baseline first high silent pending");
    check(poll(&s, 10, m1) == 0U && s.present_mask == m1, "host-on baseline high x2 silent present read8=1");
    check(poll(&s, 10, m1) == 0U, "present stays high no event");
    check(poll(&s, 4, m1) == 0U && s.present_mask == m1, "remove first low no event yet");
    ev = poll(&s, 4, m1);
    check(ev == m1 && s.present_mask == 0U, "physical remove low x2 -> event0 read8=0");
    check(poll(&s, 10, m1) == 0U, "insert first high no immediate event");
    ev = poll(&s, 10, m1);
    check(ev == m1 && s.present_mask == m1, "physical insert high x2 -> event1 read8=1");

    /* 2) 主机OFF：read8清0但绝不生成事件；OFF期间拔插无事件；再ON静默重定基线。 */
    axk_power_plug_apply_mask(&s, m1, 0U);
    check(s.present_mask == 0U && s.mode[0] == AXK_POWER_PLUG_ST_OFF, "host-off clears read8 silently");
    check(poll(&s, 0, 0U) == 0U && poll(&s, 10, 0U) == 0U && poll(&s, 4, 0U) == 0U,
          "off ignores current changes no events");
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(s.present_mask == 0U && s.mode[0] == AXK_POWER_PLUG_ST_INIT, "off->on enters INIT silently");
    check(poll(&s, 0, m1) == 0U && poll(&s, 0, m1) == 0U, "on absent baseline low x2 silent");
    check(s.mode[0] == AXK_POWER_PLUG_ST_ABSENT && s.present_mask == 0U, "on baseline absent established");
    check(poll(&s, 10, m1) == 0U && poll(&s, 10, m1) == m1 && s.present_mask == m1,
          "after absent baseline, real insert reports once");

    /* 3) 已上报在位→主机OFF→ON带载：不产生延迟拔出/再插入。 */
    axk_power_plug_apply_mask(&s, m1, 0U);
    check(s.present_mask == 0U, "known present host-off read8=0 (0 is OFF not unplug event)");
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 10, m1) == 0U && poll(&s, 10, m1) == 0U && s.present_mask == m1,
          "re-on with load: silent initial baseline, no removal/insert");
    check(poll(&s, 10, m1) == 0U, "re-on steady load no delayed event");

    /* 4) 已上报在位OFF期间拔掉，ON空载：只静默建立ABSENT基线，不补发value=0。 */
    axk_power_plug_apply_mask(&s, m1, 0U);
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 0, m1) == 0U && poll(&s, 0, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_ABSENT,
          "on after off-period removal silently establishes absent (no stale event)");
    check(poll(&s, 10, m1) == 0U && poll(&s, 10, m1) == m1, "later real insert after absent reports");

    /* 5) 慢启动/初始化窗口：ON后先低2拍建ABSENT，随后高2拍算基线后的有载变化报一次。 */
    memset(&s, 0, sizeof(s));
    check(poll(&s, 0, m1) == 0U && poll(&s, 0, m1) == 0U, "boot-on auto INIT low baseline silent absent");
    check(s.mode[0] == AXK_POWER_PLUG_ST_ABSENT && s.present_mask == 0U, "boot-on baseline absent");
    check(poll(&s, 10, m1) == 0U, "slow start high first quiet");
    check(poll(&s, 10, m1) == m1 && s.present_mask == m1, "slow start high x2 reports after baseline");

    /* 6) 初始化滞回带5~7mA：保持未知不产生事件；首次确定方向静默建基线。 */
    memset(&s, 0, sizeof(s));
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 6, m1) == 0U && poll(&s, 7, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_INIT,
          "init hysteresis band stays unknown no events");
    check(poll(&s, 10, m1) == 0U && poll(&s, 10, m1) == 0U && s.present_mask == m1,
          "init exits band stable high silent baseline");
    check(poll(&s, 6, m1) == 0U && poll(&s, 6, m1) == 0U && s.present_mask == m1,
          "confirmed present band hold keeps present no event");
    check(poll(&s, 4, m1) == 0U && s.present_mask == m1 && poll(&s, 6, m1) == 0U,
          "low glitch then band resets removal qualification");
    check(poll(&s, 4, m1) == 0U && poll(&s, 4, m1) == m1 && s.present_mask == 0U,
          "present->absent stable x2 reports once");

    /* 7) 已确认ABSENT→带内保持/高单次不误报；回高稳定才报。 */
    check(poll(&s, 6, m1) == 0U && poll(&s, 6, m1) == 0U, "absent hysteresis hold no event");
    check(poll(&s, 10, m1) == 0U && s.present_mask == 0U, "absent one high no premature event");
    check(poll(&s, 6, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_ABSENT, "high glitch then band resets");
    check(poll(&s, 10, m1) == 0U && poll(&s, 10, m1) == m1 && s.present_mask == m1,
          "absent high x2 reports insert once");

    /* 8) 同值重写no-op保持已确认状态；部分mask只影响变更位，其他通道独立。 */
    memset(&s, 0, sizeof(s));
    check(poll(&s, 10, m2) == 0U && poll(&s, 10, m2) == 0U && s.present_mask == m2,
          "two channels baseline silent present");
    axk_power_plug_apply_mask(&s, m2, m2);
    check(s.present_mask == m2, "no-op mask write keeps present state");
    axk_power_plug_apply_mask(&s, m2, 0x01U);
    check(s.present_mask == 0x01U && s.mode[1] == AXK_POWER_PLUG_ST_OFF, "partial mask off only changed channel");
    fill(mix, 4);
    mix[0] = 10;
    ev = axk_power_plug_poll(&s, mix, 0x01U);
    check(ev == 0U && s.present_mask == 0x01U, "ch1 unaffected; off ch2 current ignored");
    fill(mix, 10);
    ev = axk_power_plug_poll(&s, mix, m2);
    check(ev == 0U && s.present_mask == 0x01U && s.mode[1] == AXK_POWER_PLUG_ST_INIT,
          "unchanged ch2? command now on enters init high1 no event");
    ev = axk_power_plug_poll(&s, mix, m2);
    check(ev == 0U && s.present_mask == m2, "ch2 re-on baseline completes silently high2");

    /* 8b) INIT必须同向连续：低1→高1不能凑成2；方向切换必须从该方向的第1拍重新计。 */
    memset(&s, 0, sizeof(s));
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 4, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_INIT, "init low1 stays init");
    check(poll(&s, 10, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_INIT && s.present_mask == 0U,
          "init low1->high1 must NOT complete present/absent (direction reset)");
    check(poll(&s, 10, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_PRESENT && s.present_mask == m1,
          "init low1->high2 establishes present silently");
    memset(&s, 0, sizeof(s));
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 10, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_INIT, "init high1 stays init");
    check(poll(&s, 4, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_INIT && s.present_mask == 0U,
          "init high1->low1 must NOT complete absent/present (direction reset)");
    check(poll(&s, 4, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_ABSENT && s.present_mask == 0U,
          "init high1->low2 establishes absent silently");
    memset(&s, 0, sizeof(s));
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 10, m1) == 0U && poll(&s, 6, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_INIT,
          "init high1->band resets direction stays unknown");
    check(poll(&s, 10, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_INIT,
          "init high1->band->high1 still only one same-direction count");
    check(poll(&s, 10, m1) == 0U && s.mode[0] == AXK_POWER_PLUG_ST_PRESENT && s.present_mask == m1,
          "init high2 after band establishes present silently");

    /* 9) 极简序列：OFF->ON快速切换不残留抑制，真实拔插仍上报。 */
    memset(&s, 0, sizeof(s));
    check(poll(&s, 10, m1) == 0U && poll(&s, 10, m1) == 0U, "boot present baseline");
    axk_power_plug_apply_mask(&s, m1, 0U);
    axk_power_plug_apply_mask(&s, 0U, m1);
    check(poll(&s, 0, m1) == 0U && poll(&s, 0, m1) == 0U, "rapid off/on sets init baseline absent silent");
    check(poll(&s, 10, m1) == 0U && poll(&s, 10, m1) == m1, "after rapid off/on real insert reports");
    check(poll(&s, 4, m1) == 0U && poll(&s, 4, m1) == m1 && s.present_mask == 0U,
          "after rapid off/on real remove reports");

    printf("power_plug_state_test: %u checks, %u failed\n", s_checks, s_fail);
    return (s_fail == 0U) ? 0 : 1;
}
