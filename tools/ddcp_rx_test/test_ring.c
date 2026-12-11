/* 环形缓冲 + 分帧的联合回归：模拟 DMA 生产、任务消费，随机分片 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "axk_ddcp_frame.h"

#define RING 256U
#define MASK (RING - 1U)

static int g_fail;

static void check(int cond, const char *what)
{
    if (!cond) { printf("  FAIL  %s\n", what); g_fail++; }
}

int main(void)
{
    static uint8_t ring[RING];
    axk_ddcp_frame_t f;
    uint16_t wr = 0, rd = 0;
    int delivered = 0, mismatch = 0;
    char expect_buf[64];

    axk_ddcp_frame_reset(&f);
    srand(12345);

    for (int msg = 0; msg < 500; msg++) {
        snprintf(expect_buf, sizeof(expect_buf), "{\"id\":%d}", msg);
        size_t len = strlen(expect_buf);
        const uint8_t *src = (const uint8_t *)expect_buf;

        /* 逐段写入（模拟 DMA 一段一段搬），每段后消费一次 */
        size_t off = 0;
        while (off < len) {
            size_t chunk = (size_t)(1 + rand() % 7);
            if (chunk > len - off) { chunk = len - off; }
            for (size_t i = 0; i < chunk; i++) {
                ring[wr] = src[off + i];
                wr = (uint16_t)((wr + 1U) & MASK);
            }
            off += chunk;

            /* 消费：与固件里 poll() 的写法一致 */
            uint16_t avail = axk_ddcp_ring_avail(wr, rd, RING);
            while (avail-- > 0U) {
                uint8_t byte = ring[rd];
                rd = (uint16_t)((rd + 1U) & MASK);
                if (axk_ddcp_frame_push(&f, byte) == 1) {
                    delivered++;
                    if (strcmp(f.line, expect_buf) != 0) {
                        if (mismatch < 3) {
                            printf("  不对：期望 %s 实际 %s\n", expect_buf, f.line);
                        }
                        mismatch++;
                    }
                }
            }
        }
        /* 换行在其后单独送出 */
        ring[wr] = '\n';
        wr = (uint16_t)((wr + 1U) & MASK);
        uint16_t avail = axk_ddcp_ring_avail(wr, rd, RING);
        while (avail-- > 0U) {
            uint8_t byte = ring[rd];
            rd = (uint16_t)((rd + 1U) & MASK);
            if (axk_ddcp_frame_push(&f, byte) == 1) {
                delivered++;
                if (strcmp(f.line, expect_buf) != 0) { mismatch++; }
            }
        }
    }

    check(delivered == 500, "500 条全部交付");
    check(mismatch == 0, "内容全部正确");
    printf("交付 %d 条，内容不符 %d 条\n", delivered, mismatch);
    printf("%s\n", g_fail == 0 ? "全部通过" : "有失败");
    return g_fail ? 1 : 0;
}
