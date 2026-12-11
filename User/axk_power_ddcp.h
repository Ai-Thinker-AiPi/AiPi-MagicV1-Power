/**
 * @file    axk_power_ddcp.h
 * @brief   把 Power 板的能力接进 DDCP（MCP server / 插件端）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 * @note    协议实现来自子模块 third_party/ddcp（axk_ddcp_plugin），本文件只做能力映射与接线
 */

#ifndef AXK_POWER_DDCP_H
#define AXK_POWER_DDCP_H

#include "axk_board.h"

#define AXK_DDCP_PLUGIN_ID      1U      /**< 本插件编号（工具名 p.c 的 p） */
#define AXK_DDCP_SERVER_NAME    "aipi-power"
#define AXK_DDCP_SERVER_VER     "0.1.0"

/**
 * @brief 初始化 DDCP 插件并接管插件总线
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 初始化成功
 *              - AXK_ERROR: 能力表或回调非法
 *              - AXK_ERR_STATE: 总线未初始化
 * @note  必须在 axk_ddcp_line_init() 与各驱动初始化之后调用；
 *        注册的整行处理器会把以 '{' 开头的行交给 DDCP，其余交给台架命令台
 */
int32_t axk_power_ddcp_init(void);

/**
 * @brief 上报一条事件（通道状态变化等）
 *
 * @param[in]  cap_id   能力编号
 * @param[in]  value    事件值
 * @return     int32_t  AXK_OK / AXK_ERROR
 * @note  频率需 ≤10 Hz，只在状态变化时发
 */
int32_t axk_power_ddcp_send_event(uint8_t cap_id, int16_t value);

/**
 * @brief 读取 DDCP 统计（联调时看总线是否真有报文进来）
 *
 * @param[out] *req     已处理请求数，可空
 * @param[out] *err     应答失败/坏行数，可空
 * @param[out] *ready   是否已收到 notifications/initialized，可空
 * @return     void
 */
/**
 * @brief 读取 DDCP 统计（联调时看总线是否真有报文进来）
 *
 * @param[out] *req     已处理请求数，可空
 * @param[out] *err     应答失败/坏行数，可空
 * @param[out] *ready   是否已收到 notifications/initialized，可空
 * @return     void
 */
void axk_power_ddcp_get_stats(uint32_t *req, uint32_t *err, uint8_t *ready);

/**
 * @brief 把最近一条收/发报文打到日志（由状态任务调用，避免与总线任务抢 printf）
 *
 * @return void
 * @note  只在有新收发时输出，联调期用来确认主机到底发了什么、我们回了什么
 */
void axk_power_ddcp_dump_trace(void);

#endif /* AXK_POWER_DDCP_H */
