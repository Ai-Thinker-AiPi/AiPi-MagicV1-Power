/**
 * @file    axk_power_ddcp_caps.h
 * @brief   Power 插件 DDCP 能力元数据唯一来源（固件能力表与主机自检共用）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-16
 *
 * 本文件只定义纯元数据清单，不包含硬件/RTOS 头；固件用 X-macro 展开成 axk_ddcp_plugin_cap_t，
 * 主机自检用同一清单展开成 stub 能力表，避免别名/量程/描述/working_current 两处手抄漂移。
 * 注意：共享元数据只保证“声明契约”一致，不替代真实 ADC/开关回调的硬件测试。
 */
#ifndef AXK_POWER_DDCP_CAPS_H
#define AXK_POWER_DDCP_CAPS_H

#define AXK_POWER_DDCP_SERVER_NAME    "power"
#define AXK_POWER_DDCP_SERVER_VER     "0.2.9"

/**
 * @brief v1.7(编号更正后v1.6.1) working_current 的当前产品暂定值（mA）
 * @note  2026-12-16按需求“就写20mA”统一填入；尚无配套实测/口径/容差依据，
 *        不是已核实的逐能力典型值，不得被主控当作健康判定阈值。后续确认后逐能力修订。
 */
#define AXK_POWER_DDCP_WORKING_CURRENT_MA  20U

/**
 * @brief 8条能力的声明契约（cap_id, alias, kind, has_min, min, has_max, max, unit, desc, has_working_current, working_current, exec）
 * @note  exec 参数仅固件展开使用；主机自检展开时替换为 stub 执行器。
 *        unit为 NULL(=0) 表示未知；空串表示已知无量纲。desc 为UTF-8且≤48字节。
 */
#define AXK_POWER_DDCP_CAP_LIST(X) \
    X(1U, "power.ch1", AXK_DDCP_TOOL_KIND_ACTUATOR, 1U, 0, 1U, 1, "", "CH1 5V输出：0=关，1=开", \
      1U, AXK_POWER_DDCP_WORKING_CURRENT_MA, axk_cap_ch1) \
    X(2U, "power.ch2", AXK_DDCP_TOOL_KIND_ACTUATOR, 1U, 0, 1U, 1, "", "CH2 5V输出：0=关，1=开", \
      1U, AXK_POWER_DDCP_WORKING_CURRENT_MA, axk_cap_ch2) \
    X(3U, "power.ch3", AXK_DDCP_TOOL_KIND_ACTUATOR, 1U, 0, 1U, 1, "", "CH3 5V输出：0=关，1=开", \
      1U, AXK_POWER_DDCP_WORKING_CURRENT_MA, axk_cap_ch3) \
    X(4U, "power.ch4", AXK_DDCP_TOOL_KIND_ACTUATOR, 1U, 0, 1U, 1, "", "CH4 5V输出：0=关，1=开", \
      1U, AXK_POWER_DDCP_WORKING_CURRENT_MA, axk_cap_ch4) \
    X(5U, "power.ch5", AXK_DDCP_TOOL_KIND_ACTUATOR, 1U, 0, 1U, 1, "", "CH5 5V输出：0=关，1=开", \
      1U, AXK_POWER_DDCP_WORKING_CURRENT_MA, axk_cap_ch5) \
    X(6U, "power.ch6", AXK_DDCP_TOOL_KIND_ACTUATOR, 1U, 0, 1U, 1, "", "CH6 5V输出：0=关，1=开", \
      1U, AXK_POWER_DDCP_WORKING_CURRENT_MA, axk_cap_ch6) \
    X(7U, "power.read", AXK_DDCP_TOOL_KIND_SENSOR, 0U, 0, 0U, 0, NULL, "读遥测索引0-29：电流mA/电压mV/位图", \
      1U, AXK_POWER_DDCP_WORKING_CURRENT_MA, axk_cap_read) \
    X(8U, "power.mask", AXK_DDCP_TOOL_KIND_CONTROL, 1U, 0, 1U, 63, "", "设置六路开关掩码：bit0-5对应CH1-CH6", \
      1U, AXK_POWER_DDCP_WORKING_CURRENT_MA, axk_cap_mask)

#endif /* AXK_POWER_DDCP_CAPS_H */
