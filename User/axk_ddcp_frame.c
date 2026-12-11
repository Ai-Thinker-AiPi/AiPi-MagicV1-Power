/**
 * @file    axk_ddcp_frame.c
 * @brief   按行分帧的纯逻辑状态机实现
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 * @note    只做"字节 → 行"的判定，不碰任何外设；因此可以用主机单元测试覆盖边界
 */

#include <stddef.h>

#include "axk_ddcp_frame.h"

/**
 * @brief 复位分帧状态
 *
 * @param[out] *f 状态，不可为空
 * @return     void
 */
void axk_ddcp_frame_reset(axk_ddcp_frame_t *f)
{
    if (f == NULL) {
        return;
    }

    f->len         = 0U;
    f->deliver_len = 0U;
    f->dropping    = 0U;
    f->delivered = 0U;
    f->drops     = 0U;
    f->line[0]   = '\0';
}

/**
 * @brief 送入一个字节
 *
 * @param[in,out] *f    状态，不可为空
 * @param[in]      byte 字节
 * @return         int32_t 1 = 成行，0 = 未成行
 * @note  '\r' 忽略；'\n' 结束一行；超过 AXK_DDCP_LINE_MAX 的行整行作废
 */
int32_t axk_ddcp_frame_push(axk_ddcp_frame_t *f, uint8_t byte)
{
    if (f == NULL) {
        return 0;
    }

    if (byte == (uint8_t)'\n') {
        if (f->dropping != 0U) {
            f->dropping = 0U;               /* 超长行到此结束：整行作废 */
            f->drops++;
            f->len = 0U;
            return 0;
        }
        f->line[f->len] = '\0';
        f->deliver_len  = f->len;
        f->delivered++;
        f->len = 0U;                    /* 关键：交付后必须复位，否则下一行会拼在本行后面 */
        return 1;
    }

    if (byte == (uint8_t)'\r') {
        return 0;                           /* 忽略回车 */
    }

    if (f->dropping != 0U) {
        return 0;                           /* 超长行：丢到下一个换行 */
    }

    if (f->len >= AXK_DDCP_LINE_MAX) {
        f->dropping = 1U;                   /* 超限：不截断交付 */
        return 0;
    }

    f->line[f->len] = (char)byte;
    f->len++;

    return 0;
}

/**
 * @brief 半行超时：丢弃当前未完成的行
 *
 * @param[in,out] *f 状态，不可为空
 * @return         int32_t 1 = 确实丢了一行，0 = 本来就没有半行
 */
int32_t axk_ddcp_frame_timeout(axk_ddcp_frame_t *f)
{
    if (f == NULL) {
        return 0;
    }
    if ((f->len == 0U) && (f->dropping == 0U)) {
        return 0;
    }

    f->len      = 0U;
    f->dropping = 0U;
    f->drops++;

    return 1;
}

/**
 * @brief 环形缓冲中"已产生但未被消费"的字节数
 *
 * @param[in] write_pos 生产者写入位置（0..size-1）
 * @param[in] read_pos  消费者读取位置（0..size-1）
 * @param[in] size      环形缓冲大小（2 的幂）
 * @return    uint16_t  可消费字节数
 */
uint16_t axk_ddcp_ring_avail(uint16_t write_pos, uint16_t read_pos, uint16_t size)
{
    uint16_t mask = (uint16_t)(size - 1U);

    return (uint16_t)((write_pos - read_pos) & mask);
}
