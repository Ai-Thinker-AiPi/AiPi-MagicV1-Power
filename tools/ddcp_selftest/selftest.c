/**
 * @file    selftest.c
 * @brief   DDCP v1.5.2 插件应答断言自检（主机侧，不依赖板子）
 * @note    能力表别名与 firmware User/axk_power_ddcp.c 保持一致；本测试验证协议层和
 *          错误码/应答形状，不替代真实固件的能力映射/硬件集成测试。
 */
#include <stdio.h>
#include <string.h>
#include "axk/comm/axk_ddcp_plugin.h"

static unsigned int s_fail;
static char s_resp[1200];
static unsigned int s_resp_len;

static int32_t cap_stub(int16_t in, int16_t *out) { *out = (int16_t)(in + 1); return AXK_OK; }

/* 模拟 mask：>63 返回服务端错误码（v1.3.0 起可透传） */
static int32_t cap_mask_like(int16_t in, int16_t *out)
{
    if ((in < 0) || (in > 63)) { return AXK_DDCP_E_APP_RANGE; }
    *out = in;
    return AXK_OK;
}

/* 能力表别名/元数据必须与 User/axk_power_ddcp.c 保持一致（8 条上限） */
static const axk_ddcp_plugin_cap_t caps[8] = {
    { .plugin_id = 1, .cap_id = 1, .alias = "power.ch1", .exec = cap_stub,
      .kind = AXK_DDCP_TOOL_KIND_ACTUATOR, .has_kind = 1U, .has_min = 1U, .has_max = 1U,
      .unit = "", .desc = "CH1 5V输出：0=关，1=开", .min = 0, .max = 1,
      .has_working_current = 1U, .working_current = 20U },
    { .plugin_id = 1, .cap_id = 2, .alias = "power.ch2", .exec = cap_stub,
      .kind = AXK_DDCP_TOOL_KIND_ACTUATOR, .has_kind = 1U, .has_min = 1U, .has_max = 1U,
      .unit = "", .desc = "CH2 5V输出：0=关，1=开", .min = 0, .max = 1,
      .has_working_current = 1U, .working_current = 20U },
    { .plugin_id = 1, .cap_id = 3, .alias = "power.ch3", .exec = cap_stub,
      .kind = AXK_DDCP_TOOL_KIND_ACTUATOR, .has_kind = 1U, .has_min = 1U, .has_max = 1U,
      .unit = "", .desc = "CH3 5V输出：0=关，1=开", .min = 0, .max = 1,
      .has_working_current = 1U, .working_current = 20U },
    { .plugin_id = 1, .cap_id = 4, .alias = "power.ch4", .exec = cap_stub,
      .kind = AXK_DDCP_TOOL_KIND_ACTUATOR, .has_kind = 1U, .has_min = 1U, .has_max = 1U,
      .unit = "", .desc = "CH4 5V输出：0=关，1=开", .min = 0, .max = 1,
      .has_working_current = 1U, .working_current = 20U },
    { .plugin_id = 1, .cap_id = 5, .alias = "power.ch5", .exec = cap_stub,
      .kind = AXK_DDCP_TOOL_KIND_ACTUATOR, .has_kind = 1U, .has_min = 1U, .has_max = 1U,
      .unit = "", .desc = "CH5 5V输出：0=关，1=开", .min = 0, .max = 1,
      .has_working_current = 1U, .working_current = 20U },
    { .plugin_id = 1, .cap_id = 6, .alias = "power.ch6", .exec = cap_stub,
      .kind = AXK_DDCP_TOOL_KIND_ACTUATOR, .has_kind = 1U, .has_min = 1U, .has_max = 1U,
      .unit = "", .desc = "CH6 5V输出：0=关，1=开", .min = 0, .max = 1,
      .has_working_current = 1U, .working_current = 20U },
    { .plugin_id = 1, .cap_id = 7, .alias = "power.read", .exec = cap_stub,
      .kind = AXK_DDCP_TOOL_KIND_SENSOR, .has_kind = 1U,
      .desc = "读遥测索引0-29：电流mA/电压mV/位图", .has_working_current = 1U,
      .working_current = 20U },
    { .plugin_id = 1, .cap_id = 8, .alias = "power.mask", .exec = cap_mask_like,
      .kind = AXK_DDCP_TOOL_KIND_CONTROL, .has_kind = 1U, .has_min = 1U, .has_max = 1U,
      .unit = "", .desc = "设置六路开关掩码：bit0-5对应CH1-CH6", .min = 0, .max = 63,
      .has_working_current = 1U, .working_current = 20U },
};
static int32_t wr(void *ctx, const uint8_t *buf, uint16_t len)
{
    (void)ctx;
    printf("  << %.*s\n     [%u B]\n", (int)len, (const char *)buf, (unsigned)len);
    if ((size_t)len < sizeof(s_resp)) {
        memcpy(s_resp, buf, len);
        s_resp[len] = '\0';
        s_resp_len = len;
    }
    return (int32_t)len;
}

static void run(axk_ddcp_plugin_t *p, const char *label, const char *req)
{
    printf("== %s\n", label);
    printf("  >> %s\n", req);
    s_resp[0] = '\0';
    s_resp_len = 0U;
    axk_ddcp_plugin_feed(p, (const uint8_t *)req, (uint32_t)strlen(req));
    axk_ddcp_plugin_feed(p, (const uint8_t *)"\n", 1U);
}

static void expect(int cond, const char *label)
{
    if (cond == 0) {
        printf("FAIL: %s (resp.len=%u, resp='%s')\n", label, s_resp_len, s_resp);
        s_fail++;
    }
}

int main(void)
{
    axk_ddcp_plugin_t p;
    int rc = axk_ddcp_plugin_init(&p, caps, 8, wr, NULL, "power", "0.2.8");
    printf("init rc=%d cap_cnt=%u\n\n", rc, (unsigned)p.cap_cnt);
    expect(rc == AXK_OK, "plugin init");

    run(&p, "initialize",
        "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},\"clientInfo\":{\"name\":\"bl618dg\",\"version\":\"0.1.0\"}}}");
    expect(strstr(s_resp, "\"serverInfo\":{\"name\":\"power\",\"version\":\"0.2.8\"}") != NULL,
           "initialize serverInfo");
    expect(p.initialized == 0U, "handshake not complete until notification");

    run(&p, "initialized", "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}");
    expect(s_resp_len == 0U && p.initialized == 1U, "initialized is silent and sets flag");

    /* v1.6全字段元数据会把8条工具分页：按nextCursor收齐并检查真实显示名/量纲/描述 */
    {
        axk_ddcp_tools_iter_t it;
        axk_ddcp_tool_t got[AXK_DDCP_TOOLS_MAX];
        uint32_t got_cnt = 0U;
        uint32_t pages = 0U;
        char req[96];
        uint32_t i;

        expect(axk_ddcp_tools_iter_init(&it) == AXK_OK, "tools iter init");
        for (;;) {
            uint32_t rlen = 0U;
            const char *cur = axk_ddcp_tools_iter_cursor(&it);
            axk_ddcp_tools_page_t page;
            axk_ddcp_tool_t one[AXK_DDCP_TOOLS_MAX];
            int32_t prc;

            expect(axk_ddcp_build_tools_list_request(req, (uint32_t)sizeof(req), (uint16_t)(200U + pages), cur, &rlen) == AXK_OK,
                   "build paged tools/list request");
            run(&p, "tools/list page", req);
            expect(s_resp_len <= 512U, "tools/list page fits 512 B wire line");
            prc = axk_ddcp_parse_tools_page(s_resp, s_resp_len, one, AXK_DDCP_TOOLS_MAX, &page);
            expect(prc == AXK_OK, "tools/list page parses");
            if (prc != AXK_OK) {
                break;
            }
            expect((page.bad_items == 0U) && (page.overflow == 0U) && (page.meta_invalid == 0U),
                   "tools/list page has no bad/dropped/meta_invalid");
            for (i = 0U; (i < page.count) && (got_cnt < (uint32_t)AXK_DDCP_TOOLS_MAX); i++) {
                got[got_cnt++] = one[i];
            }
            pages++;
            prc = axk_ddcp_tools_iter_advance(&it, &page);
            expect(prc == AXK_OK, "tools iter advance");
            if ((prc != AXK_OK) || (it.done != 0U)) {
                break;
            }
            if (pages > (uint32_t)AXK_DDCP_TOOLS_MAX) {
                expect(0, "tools paging loop guard");
                break;
            }
        }
        expect(pages > 1U, "v1.6 rich metadata is paginated");
        expect(got_cnt == 8U, "all 8 tools collected across pages");
        for (i = 0U; i < got_cnt; i++) {
            expect((got[i].has_working_current == 1U) && (got[i].working_current == 20U),
                   "Power tools declare working_current=20mA");
            if (got[i].cap_id == 1U) {
                expect(strcmp(got[i].name, "power.ch1") == 0, "tool1 real display name power.ch1");
                expect((got[i].has_kind == 1U) && (got[i].kind == AXK_DDCP_TOOL_KIND_ACTUATOR), "tool1 kind actuator");
                expect((got[i].has_unit == 1U) && (strcmp(got[i].unit, "") == 0), "tool1 unit known dimensionless");
                expect((got[i].has_min == 1U) && (got[i].min == 0) && (got[i].has_max == 1U) && (got[i].max == 1),
                       "tool1 range 0..1");
                expect((got[i].has_desc == 1U) && (strcmp(got[i].desc, "CH1 5V输出：0=关，1=开") == 0), "tool1 desc");
            }
            if (got[i].cap_id == 7U) {
                expect(strcmp(got[i].name, "power.read") == 0, "tool7 real display name power.read");
                expect((got[i].has_kind == 1U) && (got[i].kind == AXK_DDCP_TOOL_KIND_SENSOR), "tool7 kind sensor");
                expect(got[i].has_unit == 0U, "tool7 mixed-unit leaves unit unknown");
                expect((got[i].has_min == 0U) && (got[i].has_max == 0U), "tool7 mixed-range leaves range unknown");
                expect((got[i].has_desc == 1U) && (strcmp(got[i].desc, "读遥测索引0-29：电流mA/电压mV/位图") == 0), "tool7 desc");
            }
            if (got[i].cap_id == 8U) {
                expect(strcmp(got[i].name, "power.mask") == 0, "tool8 real display name power.mask");
                expect((got[i].has_kind == 1U) && (got[i].kind == AXK_DDCP_TOOL_KIND_CONTROL), "tool8 kind control");
                expect((got[i].has_min == 1U) && (got[i].min == 0) && (got[i].has_max == 1U) && (got[i].max == 63),
                       "tool8 range 0..63");
            }
        }
    }

    run(&p, "tools/call 1.1 value=1", "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"1.1\",\"arguments\":{\"value\":1}}}");
    expect(strstr(s_resp, "\"result\":{\"value\":2}") != NULL, "stub result value=in+1");

    run(&p, "ping", "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"ping\"}");
    expect(strstr(s_resp, "\"id\":4") != NULL && strstr(s_resp, "\"result\":{}") != NULL, "pong");

    run(&p, "unknown tool 1.99", "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"tools/call\",\"params\":{\"name\":\"1.99\",\"arguments\":{\"value\":0}}}");
    expect(strstr(s_resp, "\"code\":-32601") != NULL, "unknown local tool is -32601");

    run(&p, "mask=64 -> -32002", "{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"tools/call\",\"params\":{\"name\":\"1.8\",\"arguments\":{\"value\":64}}}");
    expect(strstr(s_resp, "\"code\":-32002") != NULL, "app range passthrough");

    run(&p, "other plugin id 2.1 -> silent", "{\"jsonrpc\":\"2.0\",\"id\":9,\"method\":\"tools/call\",\"params\":{\"name\":\"2.1\",\"arguments\":{\"value\":1}}}");
    expect(s_resp_len == 0U, "foreign plugin stays silent");

    run(&p, "missing arguments -> -32602", "{\"jsonrpc\":\"2.0\",\"id\":10,\"method\":\"tools/call\",\"params\":{\"name\":\"1.1\"}}");
    expect(strstr(s_resp, "\"id\":10") != NULL && strstr(s_resp, "\"code\":-32602") != NULL, "missing arguments no exec");

    run(&p, "arguments as number -> -32602", "{\"jsonrpc\":\"2.0\",\"id\":11,\"method\":\"tools/call\",\"params\":{\"name\":\"1.1\",\"arguments\":1}}");
    expect(strstr(s_resp, "\"id\":11") != NULL && strstr(s_resp, "\"code\":-32602") != NULL, "arguments type error");

    run(&p, "syntax error -> -32700", "{\"jsonrpc\":\"2.0\",\"id\":12,\"method\":");
    expect(strstr(s_resp, "\"id\":12") != NULL && strstr(s_resp, "\"code\":-32700") != NULL, "parse error echoes id");

    run(&p, "unknown method", "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"tools/frobnicate\"}");
    expect(strstr(s_resp, "\"id\":7") != NULL && strstr(s_resp, "\"code\":-32601") != NULL, "unknown method -32601");

    run(&p, "bad json", "{\"jsonrpc\":\"2.0\",\"id\":8,\"method\":");
    expect(strstr(s_resp, "\"id\":8") != NULL && strstr(s_resp, "\"code\":-32700") != NULL, "bad json id echo");
    expect(p.errors > 0U && p.requests > 0U, "counters updated");

    printf("\nstats: requests=%u errors=%u initialized=%u fails=%u\n",
           (unsigned)p.requests, (unsigned)p.errors, (unsigned)p.initialized, s_fail);
    if (s_fail != 0U) {
        return 1;
    }
    printf("ddcp_selftest: ALL PASS\n");
    return 0;
}
