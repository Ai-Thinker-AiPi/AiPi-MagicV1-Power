#include <stdio.h>
#include <string.h>
#include "axk/comm/axk_ddcp_plugin.h"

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
    {1,1,"ch1",cap_stub},{1,2,"ch2",cap_stub},{1,3,"ch3",cap_stub},
    {1,4,"ch4",cap_stub},{1,5,"ch5",cap_stub},{1,6,"ch6",cap_stub},
    {1,7,"read",cap_stub},{1,8,"mask",cap_mask_like},
};
static int32_t wr(void *ctx, const uint8_t *buf, uint16_t len)
{
    (void)ctx;
    printf("  << %.*s\n     [%u B]\n", (int)len, (const char *)buf, (unsigned)len);
    return (int32_t)len;
}

static void run(axk_ddcp_plugin_t *p, const char *label, const char *req)
{
    printf("== %s\n", label);
    printf("  >> %s\n", req);
    axk_ddcp_plugin_feed(p, (const uint8_t *)req, (uint32_t)strlen(req));
    axk_ddcp_plugin_feed(p, (const uint8_t *)"\n", 1U);
}

int main(void)
{
    axk_ddcp_plugin_t p;
    int rc = axk_ddcp_plugin_init(&p, caps, 8, wr, NULL, "aipi-power", "0.1.0");
    printf("init rc=%d cap_cnt=%u\n\n", rc, (unsigned)p.cap_cnt);

    run(&p, "initialize",
        "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},\"clientInfo\":{\"name\":\"bl618dg\",\"version\":\"0.1.0\"}}}");
    run(&p, "initialized",
        "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}");
    run(&p, "tools/list",
        "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{}}");
    run(&p, "tools/call 1.1 value=1",
        "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"1.1\",\"arguments\":{\"value\":1}}}");
    run(&p, "ping",
        "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"ping\"}");
    run(&p, "unknown tool 1.99",
        "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"tools/call\",\"params\":{\"name\":\"1.99\",\"arguments\":{\"value\":0}}}");
    run(&p, "mask=64 -> -32002",
        "{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"tools/call\",\"params\":{\"name\":\"1.8\",\"arguments\":{\"value\":64}}}");
    run(&p, "other plugin id 2.1 -> 静默",
        "{\"jsonrpc\":\"2.0\",\"id\":9,\"method\":\"tools/call\",\"params\":{\"name\":\"2.1\",\"arguments\":{\"value\":1}}}");
    run(&p, "missing arguments -> -32602",
        "{\"jsonrpc\":\"2.0\",\"id\":10,\"method\":\"tools/call\",\"params\":{\"name\":\"1.1\"}}");
    run(&p, "arguments as number -> -32602",
        "{\"jsonrpc\":\"2.0\",\"id\":11,\"method\":\"tools/call\",\"params\":{\"name\":\"1.1\",\"arguments\":1}}");
    run(&p, "syntax error -> -32700",
        "{\"jsonrpc\":\"2.0\",\"id\":12,\"method\":");
    run(&p, "unknown method",
        "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"tools/frobnicate\"}");
    run(&p, "bad json",
        "{\"jsonrpc\":\"2.0\",\"id\":8,\"method\":");
    printf("\nstats: requests=%u errors=%u initialized=%u\n",
           (unsigned)p.requests, (unsigned)p.errors, (unsigned)p.initialized);
    return 0;
}
