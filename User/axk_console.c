/**
 * @file    axk_console.c
 * @brief   台架调试命令台实现（电源控制 + 电流读取的带外验证）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 * @note    命令：help / stat / ch <1-6> <0|1> / mask <0-63> / adc / cal
 */

#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

#include "axk_console.h"
#include "axk_ddcp_line.h"
#include "axk_power_ch.h"
#include "axk_power_current.h"
#include "axk_power_ddcp.h"

#if (AXK_CONSOLE_ENABLE != 0U)

static char s_axk_cmd[AXK_CONSOLE_CMD_MAX + 1U];    /**< 命令行工作副本 */
static char s_axk_out[96U];                        /**< 应答拼装缓冲 */

/**
 * @brief 按空格切分命令行为若干 token
 *
 * @param[in,out] *line     命令行（会被就地写入 '\0'），不可为空
 * @param[out]    *tok      输出 token 指针数组，不可为空
 * @param[in]     max       数组容量，必须大于 0
 * @return        uint8_t   实际 token 数
 */
static uint8_t axk_console_split(char *line, char **tok, uint8_t max)
{
    uint8_t cnt = 0U;
    char   *ptr = line;

    while ((*ptr != '\0') && (cnt < max)) {
        while (*ptr == ' ') {
            ptr++;
        }
        if (*ptr == '\0') {
            break;
        }
        tok[cnt] = ptr;
        cnt++;
        while ((*ptr != '\0') && (*ptr != ' ')) {
            ptr++;
        }
        if (*ptr == ' ') {
            *ptr = '\0';
            ptr++;
        }
    }

    return cnt;
}

/**
 * @brief 解析十进制无符号数
 *
 * @param[in]  *text    数字文本，不可为空
 * @param[out] *value   解析结果，不可为空
 * @return     int32_t  操作状态
 *              - AXK_OK: 解析成功
 *              - AXK_ERR_PARAM: 含非数字字符或为空串
 *              - AXK_ERR_RANGE: 超过 3 位十进制
 */
static int32_t axk_console_parse_u32(const char *text, uint32_t *value)
{
    uint32_t result = 0U;
    uint8_t  digit_cnt = 0U;

    if ((text == NULL) || (text[0] == '\0')) {
        return AXK_ERR_PARAM;
    }

    while (*text != '\0') {
        if ((*text < '0') || (*text > '9')) {
            return AXK_ERR_PARAM;
        }
        if (digit_cnt >= 3U) {
            return AXK_ERR_RANGE;
        }
        result = (result * 10U) + (uint32_t)(*text - '0');
        digit_cnt++;
        text++;
    }

    *value = result;

    return AXK_OK;
}

/**
 * @brief 打印命令清单
 *
 * @return void
 */
static void axk_console_help(void)
{
    (void)axk_ddcp_line_write_line("OK help: stat | ch <1-6> <0|1> | mask <0-63> | adc | cal");
}

/**
 * @brief 打印通道状态
 *
 * @return void
 */
static void axk_console_stat(void)
{
    int32_t flg = axk_power_ch_get_fault();

    (void)snprintf(s_axk_out, sizeof(s_axk_out), "OK stat mask=0x%02X flg=%d drop=%u",
                   (unsigned)axk_power_ch_get_commanded_mask(), (int)flg,
                   (unsigned)axk_ddcp_line_drop_count());
    (void)axk_ddcp_line_write_line(s_axk_out);
}

/**
 * @brief 设置单路通道
 *
 * @param[in] *ch_text      通道号文本（1~6）
 * @param[in] *state_text   状态文本（0/1）
 * @return    void
 */
static void axk_console_set_ch(const char *ch_text, const char *state_text)
{
    uint32_t ch = 0U;
    uint32_t state = 0U;

    if ((axk_console_parse_u32(ch_text, &ch) != AXK_OK) ||
        (axk_console_parse_u32(state_text, &state) != AXK_OK)) {
        (void)axk_ddcp_line_write_line("ERR param");
        return;
    }
    if ((ch < 1U) || (ch > AXK_BOARD_CH_NUM) || (state > 1U)) {
        (void)axk_ddcp_line_write_line("ERR range");
        return;
    }

    {
        uint8_t before = (uint8_t)axk_power_ch_get_commanded_mask();
        uint8_t after;
        int32_t rc = axk_power_ch_set((uint8_t)(ch - 1U), (uint8_t)state);
        if (rc != AXK_OK) {
            (void)snprintf(s_axk_out, sizeof(s_axk_out), "ERR ch set rc=%d", (int)rc);
            (void)axk_ddcp_line_write_line(s_axk_out);
            return;
        }
        after = (uint8_t)axk_power_ch_get_commanded_mask();
        axk_power_ddcp_note_command_change(before, after);
    }
    (void)snprintf(s_axk_out, sizeof(s_axk_out), "OK ch%u=%u mask=0x%02X", (unsigned)ch, (unsigned)state,
                   (unsigned)axk_power_ch_get_commanded_mask());
    (void)axk_ddcp_line_write_line(s_axk_out);
}

/**
 * @brief 批量设置通道掩码
 *
 * @param[in] *mask_text    掩码文本（0~63）
 * @return    void
 */
static void axk_console_set_mask(const char *mask_text)
{
    uint32_t mask = 0U;

    if (axk_console_parse_u32(mask_text, &mask) != AXK_OK) {
        (void)axk_ddcp_line_write_line("ERR param");
        return;
    }
    if (mask >= (1UL << AXK_BOARD_CH_NUM)) {
        (void)axk_ddcp_line_write_line("ERR range");
        return;
    }

    {
        uint8_t before = (uint8_t)axk_power_ch_get_commanded_mask();
        uint8_t after;
        int32_t rc = axk_power_ch_set_mask(mask);
        if (rc != AXK_OK) {
            (void)snprintf(s_axk_out, sizeof(s_axk_out), "ERR mask set rc=%d", (int)rc);
            (void)axk_ddcp_line_write_line(s_axk_out);
            return;
        }
        after = (uint8_t)axk_power_ch_get_commanded_mask();
        axk_power_ddcp_note_command_change(before, after);
    }
    (void)snprintf(s_axk_out, sizeof(s_axk_out), "OK mask=0x%02X", (unsigned)axk_power_ch_get_commanded_mask());
    (void)axk_ddcp_line_write_line(s_axk_out);
}

/**
 * @brief 读取并打印六路电流与外部 ADC 电压
 *
 * @return void
 * @note  电流单位为 mA（已扣零漂），外部 ADC 同时给出采样电压与还原输入电压
 */
static void axk_console_read_current(void)
{
    /* 只读状态任务发布的原子快照；ADC1 单所有者，console 不直接采样 */
    axk_power_current_t cur;
    uint32_t            age_ms = 0U;
    int32_t             rc = axk_power_current_get_snapshot(&cur, &age_ms);

    if (rc == AXK_ERR_STATE) {
        (void)axk_ddcp_line_write_line("ERR current not ready");
        return;
    }
    if (rc != AXK_OK) {
        (void)axk_ddcp_line_write_line("ERR current stale");
        return;
    }

    (void)snprintf(s_axk_out, sizeof(s_axk_out),
                   "OK adc mA=%d,%d,%d,%d,%d,%d exp=%umV in=%umV ovf=0x%02X age=%ums",
                   (int)cur.ma[0], (int)cur.ma[1], (int)cur.ma[2],
                   (int)cur.ma[3], (int)cur.ma[4], (int)cur.ma[5],
                   (unsigned)cur.exp_mv, (unsigned)cur.exp_input_mv,
                   (unsigned)cur.overrange_mask, (unsigned)age_ms);
    (void)axk_ddcp_line_write_line(s_axk_out);
}

/**
 * @brief 重新校准零漂（要求六路全关）
 *
 * @return void
 */
static void axk_console_calibrate(void)
{
    if (axk_power_ch_get_commanded_mask() != 0UL) {
        (void)axk_ddcp_line_write_line("ERR need mask=0");
        return;
    }

    /* ADC1 只能有一个所有者：这里只挂请求，由状态任务在采样间隙执行（评审 🔴 P0） */
    axk_power_current_cal_request();
    (void)axk_ddcp_line_write_line("OK cal pending");
}

/**
 * @brief 总线整行回调：解析并执行台架命令
 *
 * @param[in] *line     行内容，不可为空
 * @param[in]  len      行长度
 * @return    void
 */
void axk_console_handle_line(const char *line, uint16_t len)
{
    char   *tok[4];
    uint8_t cnt;

    if ((line == NULL) || (len == 0U)) {
        return;
    }
    if (len > AXK_CONSOLE_CMD_MAX) {
        (void)axk_ddcp_line_write_line("ERR too long");
        return;
    }

    (void)memcpy(s_axk_cmd, line, len);
    s_axk_cmd[len] = '\0';

    cnt = axk_console_split(s_axk_cmd, tok, 4U);
    if (cnt == 0U) {
        return;
    }

    if (strcmp(tok[0], "help") == 0) {
        axk_console_help();
    } else if (strcmp(tok[0], "stat") == 0) {
        axk_console_stat();
    } else if ((strcmp(tok[0], "ch") == 0) && (cnt == 3U)) {
        axk_console_set_ch(tok[1], tok[2]);
    } else if ((strcmp(tok[0], "mask") == 0) && (cnt == 2U)) {
        axk_console_set_mask(tok[1]);
    } else if (strcmp(tok[0], "adc") == 0) {
        axk_console_read_current();
    } else if (strcmp(tok[0], "cal") == 0) {
        axk_console_calibrate();
    } else {
        (void)axk_ddcp_line_write_line("ERR cmd");
    }
}

/**
 * @brief 注册命令台为插件总线的整行处理器
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 注册成功
 *              - AXK_ERR_STATE: 总线未初始化
 * @note  需在 axk_ddcp_line_init() 之后调用
 */
int32_t axk_console_init(void)
{
    return axk_ddcp_line_set_handler(axk_console_handle_line);
}

#else

/**
 * @brief 命令台关闭时的空实现
 *
 * @return int32_t 始终返回 AXK_OK
 */
int32_t axk_console_init(void)
{
    return AXK_OK;
}

/**
 * @brief 命令台关闭时的整行处理空实现
 *
 * @param[in] *line  行内容（未使用）
 * @param[in]  len   行长度（未使用）
 * @return     void
 */
void axk_console_handle_line(const char *line, uint16_t len)
{
    (void)line;
    (void)len;
}

#endif /* AXK_CONSOLE_ENABLE */
