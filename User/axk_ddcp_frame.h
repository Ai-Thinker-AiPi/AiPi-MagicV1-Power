/**
 * @file    axk_ddcp_frame.h
 * @brief   按行分帧的纯逻辑状态机（不依赖硬件，可在主机上做单元测试）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 * @note    把"字节 → 一行"的判定从硬件接收层里拆出来，
 *          这样换 DMA / 中断 / 阻塞读的实现都不影响分帧语义，也能在 PC 上跑用例
 */

#ifndef AXK_DDCP_FRAME_H
#define AXK_DDCP_FRAME_H

#include <stdint.h>

/** @brief 单行上限（与 DDCP 契约一致；axk_ddcp_line.h 里也有同名宏，二选一生效） */
#ifndef AXK_DDCP_LINE_MAX
#define AXK_DDCP_LINE_MAX   512U
#endif

/**
 * @brief 分帧状态
 */
typedef struct axk_ddcp_frame {
    char     line[AXK_DDCP_LINE_MAX + 1U];  /**< 组行缓冲（成行后以 '\0' 结尾） */
    uint16_t len;                           /**< 当前行（组行中）长度 */
    uint16_t deliver_len;                   /**< 最近一次交付的行长（成行后读取） */
    uint8_t  dropping;                      /**< 1 = 当前行超长，丢到下一个换行 */
    uint32_t delivered;                     /**< 成行计数（诊断） */
    uint32_t drops;                         /**< 丢弃行计数 */
} axk_ddcp_frame_t;

/**
 * @brief 复位分帧状态
 *
 * @param[out] *f 状态，不可为空
 * @return     void
 */
void axk_ddcp_frame_reset(axk_ddcp_frame_t *f);

/**
 * @brief 送入一个字节
 *
 * @param[in,out] *f    状态，不可为空
 * @param[in]      byte 字节
 * @return         int32_t
 *                 - 1: 本字节凑成一行，`f->line` / `f->len` 有效（下一次调用前可读）
 *                 - 0: 还没成行，或有字节被丢弃
 * @note  '\r' 被忽略；'\n' 结束一行；超长行整行作废（不截断交付）
 */
int32_t axk_ddcp_frame_push(axk_ddcp_frame_t *f, uint8_t byte);

/**
 * @brief 半行超时：丢弃当前未完成的行
 *
 * @param[in,out] *f 状态，不可为空
 * @return         int32_t 1 = 确实丢了一行，0 = 本来就没有半行
 */
int32_t axk_ddcp_frame_timeout(axk_ddcp_frame_t *f);

/**
 * @brief 环形缓冲中"已产生但未被消费"的字节数
 *
 * @param[in] write_pos 生产者写入位置（0..size-1）
 * @param[in] read_pos  消费者读取位置（0..size-1）
 * @param[in] size      环形缓冲大小（2 的幂）
 * @return    uint16_t  可消费字节数
 * @note  抽成纯函数便于主机单元测试；size 必须是 2 的幂
 */
uint16_t axk_ddcp_ring_avail(uint16_t write_pos, uint16_t read_pos, uint16_t size);

#endif /* AXK_DDCP_FRAME_H */
