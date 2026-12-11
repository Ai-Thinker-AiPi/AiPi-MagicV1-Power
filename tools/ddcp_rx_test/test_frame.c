#include <stdio.h>
#include <string.h>

#include "axk_ddcp_frame.h"

static int g_fail;

static void expect(int cond, const char *what)
{
    if (cond) {
        printf("  PASS  %s\n", what);
    } else {
        printf("  FAIL  %s\n", what);
        g_fail++;
    }
}

/* 逐字节喂入，返回成行次数 */
static int feed(axk_ddcp_frame_t *f, const char *s)
{
    int n = 0;
    for (const char *p = s; *p != '\0'; p++) {
        n += (int)axk_ddcp_frame_push(f, (uint8_t)*p);
    }
    return n;
}

int main(void)
{
    axk_ddcp_frame_t f;
    const char *json = "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\","
                       "\"params\":{\"name\":\"1.1\",\"arguments\":{\"value\":1}}}";

    printf("== 1. 正常一行（JSON 94 字节）\n");
    axk_ddcp_frame_reset(&f);
    int n = feed(&f, json);
    expect(n == 0, "没有换行时不交付");
    n = feed(&f, "\n");
    expect(n == 1, "换行后交付一次");
    expect(f.deliver_len == strlen(json), "行长正确");
    expect(strcmp(f.line, json) == 0, "内容完整一致");
    expect(f.delivered == 1 && f.drops == 0, "计数正确");

    printf("== 2. CRLF 与空行\n");
    axk_ddcp_frame_reset(&f);
    n = feed(&f, "{\"id\":1}\r\n");
    expect(n == 1, "CRLF 只交付一次");
    expect(strcmp(f.line, "{\"id\":1}") == 0, "\\r 被去掉");
    n = feed(&f, "\n");
    expect(n == 1, "空行也算一行（长度 0）");
    expect(f.deliver_len == 0, "空行长 0");

    printf("== 3. 一次喂整段（含多条）\n");
    axk_ddcp_frame_reset(&f);
    n = feed(&f, "{\"id\":1}\n{\"id\":2}\n{\"id\":3}\n");
    expect(n == 3, "三条各交付一次");
    expect(f.delivered == 3, "交付计数 3");

    printf("== 4. 恰好 512 字节\n");
    axk_ddcp_frame_reset(&f);
    for (int i = 0; i < (int)AXK_DDCP_LINE_MAX; i++) {
        (void)axk_ddcp_frame_push(&f, (uint8_t)'a');
    }
    expect(f.len == AXK_DDCP_LINE_MAX, "512 字节全部收下");
    n = (int)axk_ddcp_frame_push(&f, (uint8_t)'\n');
    expect(n == 1, "512 字节可成行");
    expect(f.deliver_len == AXK_DDCP_LINE_MAX, "交付长度 512");

    printf("== 5. 513 字节超长\n");
    axk_ddcp_frame_reset(&f);
    for (int i = 0; i < (int)AXK_DDCP_LINE_MAX + 1; i++) {
        (void)axk_ddcp_frame_push(&f, (uint8_t)'b');
    }
    n = (int)axk_ddcp_frame_push(&f, (uint8_t)'\n');
    expect(n == 0, "超长行不交付");
    expect(f.drops == 1 && f.delivered == 0, "记一次丢弃");
    expect(f.len == 0, "状态复位");

    printf("== 6. 超长后紧接正常行\n");
    n = feed(&f, "{\"id\":9}\n");
    expect(n == 1, "下一条正常交付");
    expect(strcmp(f.line, "{\"id\":9}") == 0, "内容正确（未被上一条污染）");

    printf("== 7. 半行超时\n");
    axk_ddcp_frame_reset(&f);
    (void)feed(&f, "{\"id\":7}");
    expect(axk_ddcp_frame_timeout(&f) == 1, "超时丢弃半行");
    expect(f.drops == 1, "丢弃计数 +1");
    expect(axk_ddcp_frame_timeout(&f) == 0, "没有半行时不再计");

    printf("== 8. 超时后再来正常行\n");
    n = feed(&f, "{\"id\":8}\n");
    expect(n == 1, "正常交付");
    expect(strcmp(f.line, "{\"id\":8}") == 0, "内容干净");

    printf("\n%s（失败 %d 项）\n", g_fail == 0 ? "全部通过" : "有失败", g_fail);
    return g_fail == 0 ? 0 : 1;
}
