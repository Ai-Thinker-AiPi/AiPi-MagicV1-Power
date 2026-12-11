/**
 * @file    axk_ddcp_line.h
 * @brief   DDCP 插件总线（USART2）按行分帧：一行一条 JSON，'\n' 结束，上限 512 字节
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 * @note    本模块只做物理层与分帧，不解析 JSON、不实现协议语义；
 *          DDCP 协议层（initialize / tools/list / tools/call / ping）通过
 *          axk_ddcp_line_set_handler() 挂接，协议实现由外部子模块提供
 */

#ifndef AXK_DDCP_LINE_H
#define AXK_DDCP_LINE_H

#include "axk_board.h"

#define AXK_DDCP_LINE_MAX       512U    /**< 单行上限（不含 '\n'），超限整行丢弃 */
/** @brief 半行超时（ms）：距最后一个字节超过该时长即丢弃，并锁存到下一个换行
 *  @note  按时间而非轮询次数计；轮询会被应答发送阻塞，次数口径会漂移 */
#define AXK_DDCP_IDLE_MS        20U

/**
 * @brief 整行回调
 *
 * @param[in] *line     行内容，已补 '\0'，不含 '\r'/'\n'
 * @param[in]  len      行长度（字节）
 * @note  在任务上下文（axk_ddcp_line_poll 的调用者）执行，可以阻塞发送
 */
typedef void (*axk_ddcp_line_handler_t)(const char *line, uint16_t len);

/**
 * @brief 初始化 USART2（115200 8N1）与接收中断
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 初始化成功
 * @note  PA2 = TX、PA3 = RX，与板上 EXT_TXD / EXT_RXD 对应
 */
int32_t axk_ddcp_line_init(void);

/**
 * @brief 注册整行回调
 *
 * @param[in]  handler  回调函数，传 NULL 表示取消
 * @return     int32_t  操作状态
 *              - AXK_OK: 注册成功
 */
int32_t axk_ddcp_line_set_handler(axk_ddcp_line_handler_t handler);

/**
 * @brief 原样发送一段数据（阻塞，等待发送完成）
 *
 * @param[in]  *data    数据指针，不可为空
 * @param[in]  len      字节数，0 表示不发送
 * @return     int32_t  操作状态
 *              - AXK_OK: 发送完成
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_STATE: 未初始化
 */
int32_t axk_ddcp_line_write(const char *data, uint16_t len);

/**
 * @brief 发送一行文本（自动补 '\n'）
 *
 * @param[in]  *text    文本，不可为空，长度不超过 AXK_DDCP_LINE_MAX
 * @return     int32_t  操作状态
 *              - AXK_OK: 发送完成
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_RANGE: 超过单行上限
 *              - AXK_ERR_STATE: 未初始化
 */
int32_t axk_ddcp_line_write_line(const char *text);

/**
 * @brief 轮询：交付整行、判定半行超时
 *
 * @return void
 * @note  必须在任务上下文按固定周期调用（当前 2 ms 一次）；不要在中断里调用
 */
void axk_ddcp_line_poll(void);

/**
 * @brief 读取丢弃统计（超长或被覆盖的整行数）
 *
 * @return uint32_t 累计丢弃行数
 */
uint32_t axk_ddcp_line_drop_count(void);

/**
 * @brief 读取总线上收到的字节总数（不看组行是否成功）
 *
 * @return uint32_t 自启动以来 USART2 收到的字节数
 * @note  用来区分"一个字节都没进来"（接线/波特率）与"进了但没组成合法行"（协议）
 */
/**
 * @brief 读取线路错误次数（ORE/NE/FE）
 *
 * @return uint32_t 累计错误次数
 * @note  增长说明是电气/波特率问题，而不是主机组包问题
 */
uint32_t axk_ddcp_line_err_count(void);

uint32_t axk_ddcp_line_rx_bytes(void);

#endif /* AXK_DDCP_LINE_H */
