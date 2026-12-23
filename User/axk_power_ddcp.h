/**
 * @file    axk_power_ddcp.h
 * @brief   把 Power 板能力接进 DDCP（MCP server/插件端）：状态映射、事件与健康位
 * @author  Ai-Thinker AiPi
 * @date    2026-12-14
 * @note    协议实现来自 third_party/ddcp v1.6.3+local-fixes（axk_ddcp_plugin），本文件只做能力映射。
 *          plugin_id=1；8 条能力：1.1~1.6 六路开关，1.7 复用读，1.8 掩码写。
 */

#ifndef AXK_POWER_DDCP_H
#define AXK_POWER_DDCP_H

#include "axk_board.h"
#include "axk_power_ddcp_caps.h"
#include "axk_power_plug.h"

#define AXK_DDCP_PLUGIN_ID            1U      /**< 本插件编号 */
#define AXK_DDCP_SERVER_NAME          AXK_POWER_DDCP_SERVER_NAME
#define AXK_DDCP_SERVER_VER           AXK_POWER_DDCP_SERVER_VER
/** @brief 是否在 USART1 日志打印最近一收一发（0=正式固件不带 4×97 B trace 缓存） */
#ifndef AXK_DEBUG_TRACE
#define AXK_DEBUG_TRACE              0U
#endif

/** @brief 1.7 read 的合法入参范围与扩展只读索引（不增加工具条数） */
#define AXK_POWER_READ_CUR_BASE       0       /**< 0~5 = CH1~CH6 电流 mA */
#define AXK_POWER_READ_FAULT          6       /**< U13 FLG，0 正常/VBUS 不在位，1 故障 */
#define AXK_POWER_READ_EXP            7       /**< 外部 ADC 还原输入电压 mV */
#define AXK_POWER_READ_PLUGGED        8       /**< 六路负载在位位图 bit0~5 */
#define AXK_POWER_READ_MASK           9       /**< 软件命令态掩码 bit0~5（只读） */
#define AXK_POWER_READ_OVERRANGE      10      /**< ADC 满轨位图 bit0~5 电流、bit6 外部 ADC */
#define AXK_POWER_READ_HEALTH         11      /**< 健康位图，见下；0~3 为最重要的状态 */
#define AXK_POWER_READ_AVG_BASE       12      /**< 12~17=CH1~CH6 最近12个快照滑动平均电流 mA（约3s，对齐标准功耗仪） */
#define AXK_POWER_READ_AVG_END        17      /**< 平均电流索引上界 */
#define AXK_POWER_READ_MAX_BASE       18      /**< 18~23=CH1~CH6 同一12快照窗口内最大值 mA */
#define AXK_POWER_READ_MAX_END        23      /**< 最大电流索引上界 */
#define AXK_POWER_READ_MIN_BASE       24      /**< 24~29=CH1~CH6 同一12快照窗口内最小值 mA */
#define AXK_POWER_READ_MIN_END        29      /**< 最小电流索引上界 */
#define AXK_POWER_READ_LIMIT          29      /**< 可接受的最高只读索引 */

#define AXK_POWER_HEALTH_CLOCK_HSI      0x0001U /**< bit0: 1=HSE 不可用已回落 HSI */
#define AXK_POWER_HEALTH_USB_PRESENT    0x0002U /**< bit1: 1=PB5 检出 VBUS 在位 */
#define AXK_POWER_HEALTH_CAL_OK         0x0004U /**< bit2: 1=零漂校准有效 */
#define AXK_POWER_HEALTH_TELEMETRY_OK   0x0008U /**< bit3: 1=遥测快照新鲜有效 */
#define AXK_POWER_HEALTH_ADC_OK         0x0010U /**< bit4: 1=ADC 已初始化 */
#define AXK_POWER_HEALTH_U13_FAULT      0x0020U /**< bit5: 1=VBUS 在位且 U13 FLG 故障 */


/**
 * @brief 初始化 DDCP 插件并接管插件总线
 *
 * @return int32_t AXK_OK / AXK_ERROR / AXK_ERR_STATE
 * @note  必须在 axk_ddcp_line_init 与各驱动初始化后调用。
 */
int32_t axk_power_ddcp_init(void);

/**
 * @brief 上报一条事件（通道状态变化等）
 *
 * @param[in] cap_id 能力编号
 * @param[in] value  事件值
 * @return int32_t AXK_OK / AXK_ERROR
 */
int32_t axk_power_ddcp_send_event(uint8_t cap_id, int16_t value);

/**
 * @brief 用与快照同源的命令掩码推进插拔状态机并挂起基线后边沿事件
 *
 * @param[in] *ma 六路电流 mA 数组，不可为空
 * @param[in] commanded_mask 该快照锁存的命令掩码bit0~5（当前实时值不同则整帧丢弃）
 * @return void
 * @note v0.2.16起按电流变化量判定，门限/确认拍数见 axk_power_plug.h：相对参考基线
 *       ΔI≥+3mA 连续2拍→插入(value1)；ΔI≤-3mA、当前≤2mA空载带且连续2拍→拔出(value0)。
 *       read8是“当前已确认在位”的状态，不是事件历史锁存。命令ON后的初始化基线静默
 *       建立（不产生事件），初始化后的稳定真实变化才回报；OFF时read8清0但不报拔出，
 *       电流不可观测、不承诺检测OFF期间拔插。入队不受 initialized 门控：握手前发生的
 *       基线后边沿保留，service补发。
 */
void axk_power_ddcp_poll_plugs(const int32_t *ma, uint8_t commanded_mask);

/**
 * @brief 主机/台架成功改变命令掩码后的统一记账：静默切状态并丢弃变更位的旧待发事件
 *
 * @param[in] before 写入前命令掩码（bit0~5）
 * @param[in] after  写入后命令掩码（bit0~5）
 * @return void
 * @note 仅供成功写命令的调用方调用；同值重写不改状态。
 */
void axk_power_ddcp_note_command_change(uint8_t before, uint8_t after);

/**
 * @brief 把挂起的事件发出去（总线任务每轮调用，一条一次，异步入 TX 队列）
 *
 * @return void
 * @note 发送成功才清对应 bit；当前总线任务优先级高于状态任务且入队不再阻塞发送时间，
 *       无发送期间新边的覆写窗口。只有 plugin.initialized!=0 才真正发送。
 */
void axk_power_ddcp_service(void);

/**
 * @brief 读取六路负载在位位图
 *
 * @return uint8_t bit0..5=CH1..CH6 1=负载在位
 */
uint8_t axk_power_ddcp_plugged(void);

/**
 * @brief 读取 DDCP 统计
 *
 * @param[out] *req   可空；已处理请求数
 * @param[out] *err   可空；坏行/应答失败数
 * @param[out] *ready 可空；已收到 notifications/initialized
 * @return void
 */
void axk_power_ddcp_get_stats(uint32_t *req, uint32_t *err, uint8_t *ready);

/**
 * @brief 把最近一收一发打到日志（仅 AXK_DEBUG_TRACE!=0 时编译，由状态任务独占 printf）
 *
 * @return void
 */
void axk_power_ddcp_dump_trace(void);

#endif /* AXK_POWER_DDCP_H */
