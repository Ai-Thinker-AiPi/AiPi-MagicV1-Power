/**
 * @file    axk_ddcp_line.h
 * @brief   DDCP 插件总线（USART2）按行分帧：USART2 RX/TX 中断 + 双向流
 * @author  Ai-Thinker AiPi
 * @date    2026-12-14
 * @note    本模块只做物理层与分帧，不解析 JSON；发送为 768 B 环形队列、TXE 中断排空，
 *          接收仍为 RXNE 中断逐字节组行 + 双缓冲交接。这样处理和发回包不再长时间阻塞
 *          下一帧接收。行上限 512 B 与第三方 AXK_DDCP_LINE_MAX 一致。
 */

#ifndef AXK_DDCP_LINE_H
#define AXK_DDCP_LINE_H

#include "axk_board.h"

#define AXK_DDCP_LINE_MAX            512U   /**< 单行上限（不含 '\n'），超限整行丢弃 */
#define AXK_POWER_DDCP_IDLE_MS       20U    /**< 半行空闲超时（ms）：从最后字节起算，超时锁存丢到换行 */
#define AXK_POWER_DDCP_TX_BUF_SIZE   768U   /**< TX 环形队列长度（可放两个 379 B 的 tools/list 应答） */

/**
 * @brief 整行回调
 *
 * @param[in] *line  行内容，已补 '\0'，不含 '\r'/'\n'，在任务上下文执行
 * @param[in]  len   行长度（字节）
 */
typedef void (*axk_ddcp_line_handler_t)(const char *line, uint16_t len);

/**
 * @brief 初始化 USART2（115200 8N1）、RXNE/TXE 中断与收发状态
 *
 * @return int32_t 操作状态；当前恒为 AXK_OK
 * @note  PA2=TX、PA3=RX（EXT_TXD/EXT_RXD）；初始化先清状态再放中断，TX 队列为空,
 *        不使能 TXE，直到应用真正入队。需先调用 axk_ddcp_line_init 再挂 handler。
 */
int32_t axk_ddcp_line_init(void);

/**
 * @brief 注册整行回调（拒绝重复注册不同处理器）
 *
 * @param[in]  handler  回调函数，NULL 表示取消
 * @return     int32_t  AXK_OK；AXK_ERR_STATE=已有其它处理器
 */
int32_t axk_ddcp_line_set_handler(axk_ddcp_line_handler_t handler);

/**
 * @brief 把一段字节原子入 TX 环形队列（不自动加换行，不阻塞等发送）
 *
 * @param[in]  *data    数据，不可为空
 * @param[in]  len      字节数，0 表示成功空操作
 * @return     int32_t  AXK_OK / AXK_ERR_PARAM / AXK_ERR_STATE / AXK_ERR_BUSY(空间不足，未入队任何字节)
 * @note  入队后由 TXE 中断异步发送；队列满不拆包、不阻塞接收，由上层超时重试。
 */
int32_t axk_ddcp_line_write(const char *data, uint16_t len);

/**
 * @brief 原子入队“正文 + 换行”(末尾 '\n')，等价于一条完整行
 *
 * @param[in] *text  行正文，不含 '\n'，不可为空
 * @param[in] len    正文长度，0~AXK_DDCP_LINE_MAX
 * @return int32_t   AXK_OK / AXK_ERR_PARAM / AXK_ERR_RANGE / AXK_ERR_STATE / AXK_ERR_BUSY
 * @note  必须一次性预留 len+1 字节，避免只发出上半行、换行被挤掉导致对端残帧。
 */
int32_t axk_ddcp_line_write_frame(const char *text, uint16_t len);

/**
 * @brief 发送以 '\0' 结尾的一行文本（自动补换行，原子入队）
 *
 * @param[in] *text 文本，不可为空，长度不超过 AXK_DDCP_LINE_MAX
 * @return    int32_t AXK_OK / AXK_ERR_PARAM / AXK_ERR_RANGE / AXK_ERR_STATE / AXK_ERR_BUSY
 */
int32_t axk_ddcp_line_write_line(const char *text);

/**
 * @brief 任务轮询：交付已就绪整行、判定半行空闲超时
 *
 * @return void
 * @note  由 pwr_bus 任务周期调用（当前 5 ms）。回调返回很快（仅组包/入队），
 *        不再在回调里阻塞等 UART 发送完毕。
 */
void axk_ddcp_line_poll(void);

/**
 * @brief 读取整行分帧层丢弃计数（超长、已就绪时被覆盖、半行超时、发送队列满等）
 *
 * @return uint32_t 累计丢弃/失败整行数
 */
uint32_t axk_ddcp_line_drop_count(void);

/**
 * @brief 读取 RX 字节总数（验收接线用）
 *
 * @return uint32_t 自启动以来 USART2 RXNE 收到的字节数
 */
uint32_t axk_ddcp_line_rx_bytes(void);

#endif /* AXK_DDCP_LINE_H */
