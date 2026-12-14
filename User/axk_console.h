/**
 * @file    axk_console.h
 * @brief   台架调试命令台：挂在 DDCP 插件总线上，带外验证通道与采样
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 * @note    本命令台输出 **纯 ASCII**，与 DDCP「总线上只许出现 JSON」的强制约束冲突，
 *          因此只在台架阶段启用；DDCP 协议层接入后必须把 AXK_CONSOLE_ENABLE 置 0
 */

#ifndef AXK_CONSOLE_H
#define AXK_CONSOLE_H

#include "axk_board.h"

/** @brief 1=启用台架 ASCII 命令台；正式固件默认 0。仅台架构建可 -DAXK_CONSOLE_ENABLE=1，
 *         与 DDCP 共用 USART2 时会输出非 JSON 应答并允许 ch/mask 改电源状态。 */
#ifndef AXK_CONSOLE_ENABLE
#define AXK_CONSOLE_ENABLE      0U
#endif
#define AXK_CONSOLE_CMD_MAX     48U     /**< 单条命令最大长度（超出直接报错） */

/**
 * @brief 处理一条完整命令（由总线分发器调用）
 *
 * @param[in] *line  行内容，不可为空
 * @param[in]  len   行长度
 * @return     void
 * @note  只在 AXK_CONSOLE_ENABLE=1 时真正执行；否则为空实现
 */
void axk_console_handle_line(const char *line, uint16_t len);

/**
 * @brief 注册命令台为插件总线的整行处理器
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 注册成功
 *              - AXK_ERR_STATE: 总线未初始化
 * @note  需在 axk_ddcp_line_init() 之后调用
 */
int32_t axk_console_init(void);

#endif /* AXK_CONSOLE_H */
