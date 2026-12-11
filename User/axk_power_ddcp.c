/**
 * @file    axk_power_ddcp.c
 * @brief   Power 板的 DDCP 能力映射（15 条：六路开关 + 六路电流 + mask/FLG/外部 ADC）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 * @note    电流只读状态任务的遥测快照，不在这里驱动 ADC（避免与采样任务抢 ADC1）；
 *          以 '{' 开头的行交给 DDCP，其余行交给台架命令台（过渡期并存）
 */

#include "axk_power_ddcp.h"

#include "axk/comm/axk_ddcp_plugin.h"

#include "axk_console.h"
#include "axk_ddcp_line.h"
#include "axk_power_ch.h"
#include "axk_power_current.h"

/** @brief 能力表项数 */
#define AXK_DDCP_CAP_CNT    15U

static axk_ddcp_plugin_t s_axk_ddcp_plugin;     /**< 插件实例 */

/**
 * @brief 把 int32 电流钳到 int16 范围（DDCP 载荷只有 16 位）
 *
 * @param[in]  value    原值
 * @return     int16_t  钳位后的值
 */
static int16_t axk_ddcp_clamp_i16(int32_t value)
{
    if (value > 32767) {
        return 32767;
    }
    if (value < -32768) {
        return -32768;
    }

    return (int16_t)value;
}

/**
 * @brief 单路开关的通用实现
 *
 * @param[in]  idx      通道下标 0~5
 * @param[in]  in       1 开 / 0 关
 * @param[out] *out     操作后的通道掩码，不可为空
 * @return     int32_t  AXK_OK / AXK_ERROR
 */
static int32_t axk_ddcp_set_ch(uint8_t idx, int16_t in, int16_t *out)
{
    if ((in != 0) && (in != 1)) {
        return AXK_ERROR;
    }
    if (axk_power_ch_set(idx, (uint8_t)in) != AXK_OK) {
        return AXK_ERROR;
    }

    *out = (int16_t)axk_power_ch_get_mask();

    return AXK_OK;
}

/**
 * @brief 单路电流的通用实现（只读遥测快照）
 *
 * @param[in]  idx      通道下标 0~5
 * @param[out] *out     电流 mA，不可为空
 * @return     int32_t  AXK_OK
 */
static int32_t axk_ddcp_get_cur(uint8_t idx, int16_t *out)
{
    *out = axk_ddcp_clamp_i16(g_axk_telemetry.ma[idx]);

    return AXK_OK;
}

/**
 * @brief 能力 1.1：CH1 开关
 * @param[in] in 1=开 / 0=关；@param[out] *out 掩码
 * @return int32_t AXK_OK / AXK_ERROR
 */
static int32_t axk_cap_ch1(int16_t in, int16_t *out)
{
    return axk_ddcp_set_ch(0U, in, out);
}

/**
 * @brief 能力 1.2：CH2 开关
 * @param[in] in 1=开 / 0=关；@param[out] *out 掩码
 * @return int32_t AXK_OK / AXK_ERROR
 */
static int32_t axk_cap_ch2(int16_t in, int16_t *out)
{
    return axk_ddcp_set_ch(1U, in, out);
}

/**
 * @brief 能力 1.3：CH3 开关
 * @param[in] in 1=开 / 0=关；@param[out] *out 掩码
 * @return int32_t AXK_OK / AXK_ERROR
 */
static int32_t axk_cap_ch3(int16_t in, int16_t *out)
{
    return axk_ddcp_set_ch(2U, in, out);
}

/**
 * @brief 能力 1.4：CH4 开关
 * @param[in] in 1=开 / 0=关；@param[out] *out 掩码
 * @return int32_t AXK_OK / AXK_ERROR
 */
static int32_t axk_cap_ch4(int16_t in, int16_t *out)
{
    return axk_ddcp_set_ch(3U, in, out);
}

/**
 * @brief 能力 1.5：CH5 开关
 * @param[in] in 1=开 / 0=关；@param[out] *out 掩码
 * @return int32_t AXK_OK / AXK_ERROR
 */
static int32_t axk_cap_ch5(int16_t in, int16_t *out)
{
    return axk_ddcp_set_ch(4U, in, out);
}

/**
 * @brief 能力 1.6：CH6 开关
 * @param[in] in 1=开 / 0=关；@param[out] *out 掩码
 * @return int32_t AXK_OK / AXK_ERROR
 */
static int32_t axk_cap_ch6(int16_t in, int16_t *out)
{
    return axk_ddcp_set_ch(5U, in, out);
}

/**
 * @brief 能力 1.7：读 CH1 电流
 * @param[out] *out mA
 * @return int32_t AXK_OK
 */
static int32_t axk_cap_cur1(int16_t in, int16_t *out)
{
    (void)in;
    return axk_ddcp_get_cur(0U, out);
}

/**
 * @brief 能力 1.8：读 CH2 电流
 * @param[out] *out mA
 * @return int32_t AXK_OK
 */
static int32_t axk_cap_cur2(int16_t in, int16_t *out)
{
    (void)in;
    return axk_ddcp_get_cur(1U, out);
}

/**
 * @brief 能力 1.9：读 CH3 电流
 * @param[out] *out mA
 * @return int32_t AXK_OK
 */
static int32_t axk_cap_cur3(int16_t in, int16_t *out)
{
    (void)in;
    return axk_ddcp_get_cur(2U, out);
}

/**
 * @brief 能力 1.10：读 CH4 电流
 * @param[out] *out mA
 * @return int32_t AXK_OK
 */
static int32_t axk_cap_cur4(int16_t in, int16_t *out)
{
    (void)in;
    return axk_ddcp_get_cur(3U, out);
}

/**
 * @brief 能力 1.11：读 CH5 电流
 * @param[out] *out mA
 * @return int32_t AXK_OK
 */
static int32_t axk_cap_cur5(int16_t in, int16_t *out)
{
    (void)in;
    return axk_ddcp_get_cur(4U, out);
}

/**
 * @brief 能力 1.12：读 CH6 电流
 * @param[out] *out mA
 * @return int32_t AXK_OK
 */
static int32_t axk_cap_cur6(int16_t in, int16_t *out)
{
    (void)in;
    return axk_ddcp_get_cur(5U, out);
}

/**
 * @brief 能力 1.13：一次设置六路掩码
 *
 * @param[in]  in       0~63（bit0=CH1）
 * @param[out] *out     操作后的掩码，不可为空
 * @return     int32_t  AXK_OK / AXK_ERROR
 */
static int32_t axk_cap_mask(int16_t in, int16_t *out)
{
    if ((in < 0) || (in > 63)) {
        return AXK_ERROR;
    }
    if (axk_power_ch_set_mask((uint32_t)in) != AXK_OK) {
        return AXK_ERROR;
    }

    *out = (int16_t)axk_power_ch_get_mask();

    return AXK_OK;
}

/**
 * @brief 能力 1.14：读 U13 故障标志
 *
 * @param[out] *out 0 正常 / 1 故障
 * @return     int32_t AXK_OK
 */
static int32_t axk_cap_flg(int16_t in, int16_t *out)
{
    (void)in;

    *out = (int16_t)axk_power_ch_get_fault();

    return AXK_OK;
}

/**
 * @brief 能力 1.15：读外部 ADC 还原电压
 *
 * @param[out] *out 电压 mV（超 int16 时饱和）
 * @return     int32_t AXK_OK
 */
static int32_t axk_cap_exp(int16_t in, int16_t *out)
{
    (void)in;

    *out = axk_ddcp_clamp_i16((int32_t)g_axk_telemetry.exp_input_mv);

    return AXK_OK;
}

/**
 * @brief 能力表：plugin_id=1，cap_id 1..15
 */
static const axk_ddcp_plugin_cap_t s_axk_caps[AXK_DDCP_CAP_CNT] = {
    { AXK_DDCP_PLUGIN_ID, 1U,  "ch1",  axk_cap_ch1  },
    { AXK_DDCP_PLUGIN_ID, 2U,  "ch2",  axk_cap_ch2  },
    { AXK_DDCP_PLUGIN_ID, 3U,  "ch3",  axk_cap_ch3  },
    { AXK_DDCP_PLUGIN_ID, 4U,  "ch4",  axk_cap_ch4  },
    { AXK_DDCP_PLUGIN_ID, 5U,  "ch5",  axk_cap_ch5  },
    { AXK_DDCP_PLUGIN_ID, 6U,  "ch6",  axk_cap_ch6  },
    { AXK_DDCP_PLUGIN_ID, 7U,  "cur1", axk_cap_cur1 },
    { AXK_DDCP_PLUGIN_ID, 8U,  "cur2", axk_cap_cur2 },
    { AXK_DDCP_PLUGIN_ID, 9U,  "cur3", axk_cap_cur3 },
    { AXK_DDCP_PLUGIN_ID, 10U, "cur4", axk_cap_cur4 },
    { AXK_DDCP_PLUGIN_ID, 11U, "cur5", axk_cap_cur5 },
    { AXK_DDCP_PLUGIN_ID, 12U, "cur6", axk_cap_cur6 },
    { AXK_DDCP_PLUGIN_ID, 13U, "mask", axk_cap_mask },
    { AXK_DDCP_PLUGIN_ID, 14U, "flg",  axk_cap_flg  },
    { AXK_DDCP_PLUGIN_ID, 15U, "exp",  axk_cap_exp  },
};

/**
 * @brief DDCP 发送回调：把一行报文写到插件总线
 *
 * @param[in] ctx 未使用
 * @param[in] *buf 报文正文（不含换行），不可为空
 * @param[in] len 字节数
 * @return    int32_t 发送长度；< 0 表示失败
 * @note  由 axk_ddcp_plugin 在成行时同步调用，必须补 '\n'
 */
static int32_t axk_power_ddcp_write(void *ctx, const uint8_t *buf, uint16_t len)
{
    (void)ctx;

    if (axk_ddcp_line_write((const char *)buf, len) != AXK_OK) {
        return -1;
    }
    if (axk_ddcp_line_write("\n", 1U) != AXK_OK) {
        return -1;
    }

    return (int32_t)len;
}

/**
 * @brief 插件总线整行分发：JSON 走 DDCP，其余走台架命令台
 *
 * @param[in] *line 行内容，不可为空
 * @param[in] len   行长度
 * @return    void
 * @note  过渡期并存：接 DDCP 客户端时用 JSON，台架时用 ASCII 命令；
 *        正式交付前应把台架命令台关掉（AXK_CONSOLE_ENABLE=0）
 */
static void axk_power_ddcp_on_line(const char *line, uint16_t len)
{
    if ((line != NULL) && (len > 0U) && (line[0] == '{')) {
        (void)axk_ddcp_plugin_feed(&s_axk_ddcp_plugin, (const uint8_t *)line, (uint32_t)len);
        (void)axk_ddcp_plugin_feed(&s_axk_ddcp_plugin, (const uint8_t *)"\n", 1U);
        return;
    }

    axk_console_handle_line(line, len);
}

/**
 * @brief 初始化 DDCP 插件并接管插件总线
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 初始化成功
 *              - AXK_ERROR: 能力表或回调非法
 * @note  必须在 axk_ddcp_line_init() 与各驱动初始化之后调用
 */
int32_t axk_power_ddcp_init(void)
{
    int32_t rc;

    rc = axk_ddcp_plugin_init(&s_axk_ddcp_plugin, s_axk_caps, AXK_DDCP_CAP_CNT,
                              axk_power_ddcp_write, NULL,
                              AXK_DDCP_SERVER_NAME, AXK_DDCP_SERVER_VER);
    if (rc != AXK_OK) {
        return rc;
    }

    return axk_ddcp_line_set_handler(axk_power_ddcp_on_line);
}

/**
 * @brief 读取 DDCP 统计（联调时看总线是否真有报文进来）
 *
 * @param[out] *req     已处理请求数，可空
 * @param[out] *err     应答失败/坏行数，可空
 * @param[out] *ready   是否已收到 notifications/initialized，可空
 * @return     void
 */
void axk_power_ddcp_get_stats(uint32_t *req, uint32_t *err, uint8_t *ready)
{
    if (req != NULL) {
        *req = s_axk_ddcp_plugin.requests;
    }
    if (err != NULL) {
        *err = s_axk_ddcp_plugin.errors;
    }
    if (ready != NULL) {
        *ready = s_axk_ddcp_plugin.initialized;
    }
}

/**
 * @brief 上报一条事件（通道状态变化等）
 *
 * @param[in]  cap_id   能力编号
 * @param[in]  value    事件值
 * @return     int32_t  AXK_OK / AXK_ERROR
 * @note  频率需 ≤10 Hz，只在状态变化时发
 */
int32_t axk_power_ddcp_send_event(uint8_t cap_id, int16_t value)
{
    return axk_ddcp_plugin_send_event(&s_axk_ddcp_plugin, AXK_DDCP_PLUGIN_ID, cap_id, value);
}
