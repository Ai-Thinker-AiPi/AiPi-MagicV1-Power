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

/* 能力表别名必须与 User/axk_power_ddcp.c 保持一致（8 条上限） */
static const axk_ddcp_plugin_cap_t caps[8] = {
    {1,1,"ch1 on/off",cap_stub},{1,2,"ch2 on/off",cap_stub},{1,3,"ch3 on/off",cap_stub},
    {1,4,"ch4 on/off",cap_stub},{1,5,"ch5 on/off",cap_stub},{1,6,"ch6 on/off",cap_stub},
    {1,7,"read 0-11",cap_stub},{1,8,"mask 0-63",cap_mask_like},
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
    int rc = axk_ddcp_plugin_init(&p, caps, 8, wr, NULL, "aipi-power", "0.2.0");
    printf("init rc=%d cap_cnt=%u\n\n", rc, (unsigned)p.cap_cnt);
    expect(rc == AXK_OK, "plugin init");

    run(&p, "initialize",
        "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},\"clientInfo\":{\"name\":\"bl618dg\",\"version\":\"0.1.0\"}}}");
    expect(strstr(s_resp, "\"serverInfo\":{\"name\":\"aipi-power\",\"version\":\"0.2.0\"}") != NULL,
           "initialize serverInfo");
    expect(p.initialized == 0U, "handshake not complete until notification");

    run(&p, "initialized", "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}");
    expect(s_resp_len == 0U && p.initialized == 1U, "initialized is silent and sets flag");

    run(&p, "tools/list", "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{}}");
    expect(strstr(s_resp, "\"name\":\"1.7\",\"description\":\"read 0-11\"") != NULL, "read alias in tools/list");
    expect(strstr(s_resp, "\"name\":\"1.8\",\"description\":\"mask 0-63\"") != NULL, "mask alias in tools/list");
    expect(s_resp_len <= 512U, "tools/list fits 512 B wire line");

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
