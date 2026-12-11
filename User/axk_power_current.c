/**
 * @file    axk_power_current.c
 * @brief   电流读取驱动实现
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 */

#include "FreeRTOS.h"
#include "task.h"

#include "axk_power_adc.h"
#include "axk_power_ch.h"
#include "axk_power_current.h"

static uint16_t s_axk_cur_offset[AXK_CURRENT_CH_NUM];
static volatile uint8_t s_axk_cal_req;              /**< 1 = 有待执行的零漂校准请求 */   /**< 逐路零漂（mV） */
static uint8_t  s_axk_cur_inited;                       /**< 校准完成标志 */

/**
 * @brief 把采样电压换算成负载电流
 *
 * @param[in]  mv       采样电压（mV）
 * @param[in]  offset   该路零漂（mV）
 * @return     int32_t  负载电流（mA），最小 0
 * @note  1 mV = 1 mA；小于零漂的读数视为噪声，归零
 */
static int32_t axk_cur_mv_to_ma(uint16_t mv, uint16_t offset)
{
    int32_t delta;

    if (mv <= offset) {
        return 0;
    }

    delta = (int32_t)mv - (int32_t)offset;

    return delta / (int32_t)AXK_BOARD_CURRENT_MV_PER_MA;
}

/**
 * @brief 重新校准零漂（温度漂移后可调用）
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 校准成功
 *              - AXK_ERR_STATE: 仍有通道导通，或 ADC 未初始化
 *              - AXK_ERR_TIMEOUT: 采样超时
 * @note  校准期间负载必须全关，否则会把负载电流当作零漂
 */
void axk_power_current_cal_request(void)
{
    s_axk_cal_req = 1U;
}

/**
 * @brief 取走校准请求
 *
 * @return uint8_t 1 = 有待执行请求，0 = 无
 */
uint8_t axk_power_current_cal_take(void)
{
    uint8_t req = s_axk_cal_req;

    s_axk_cal_req = 0U;

    return req;
}

int32_t axk_power_current_calibrate(void)
{
    uint16_t raw = 0U;
    uint16_t mv  = 0U;
    int32_t  ret;
    uint8_t  ch;

    /* 前置条件必须由调用方满足：通道驱动已初始化，且六路确实全关。
     * 这里只**拒绝**，不替调用方关通道——校准顺手切断负载不是固件该做的决定。 */
    if (axk_power_ch_is_ready() == 0U) {
        return AXK_ERR_STATE;
    }
    if (axk_power_ch_get_mask() != 0UL) {
        return AXK_ERR_STATE;
    }

    for (ch = 0U; ch < AXK_CURRENT_CH_NUM; ch++) {
        ret = axk_power_adc_read_avg(ch, AXK_CURRENT_CAL_CNT, &raw);
        if (ret != AXK_OK) {
            return ret;
        }
        mv = axk_power_adc_to_mv(raw);
        if (mv > AXK_CURRENT_CAL_MAX_MV) {
            return AXK_ERR_RANGE;       /* 带载时校准：拒绝写脏零漂 */
        }
        s_axk_cur_offset[ch] = mv;
    }

    s_axk_cur_inited = 1U;

    return AXK_OK;
}

/**
 * @brief 初始化电流读取：要求六路通道已全部关断，随后完成零漂校准
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 初始化成功
 *              - AXK_ERR_STATE: ADC 未初始化，或仍有通道处于导通状态
 *              - AXK_ERR_TIMEOUT: 采样超时
 * @note  必须在 axk_power_adc_init() 之后、任何通道打开之前调用
 */
int32_t axk_power_current_init(void)
{
    /* 先确认 ADC 可用：读一次通道 0，未初始化会直接返回状态错误 */
    return axk_power_current_calibrate();
}

/**
 * @brief 读取全部六路电流与外部 ADC 电压（阻塞，约 4 ms）
 *
 * @param[out] *out     读取结果，不可为空
 * @return     int32_t  操作状态
 *              - AXK_OK: 读取成功
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_STATE: 未初始化
 *              - AXK_ERR_TIMEOUT: 采样超时
 * @note  内部会打开外部 ADC 门控并等待建立时间，只允许在任务上下文调用
 */
int32_t axk_power_current_read_all(axk_power_current_t *out)
{
    uint16_t raw = 0U;
    int32_t  ret;
    uint8_t  ch;
    uint32_t input_mv;

    if (out == NULL) {
        return AXK_ERR_PARAM;
    }
    if (s_axk_cur_inited == 0U) {
        return AXK_ERR_STATE;
    }

    for (ch = 0U; ch < AXK_CURRENT_CH_NUM; ch++) {
        ret = axk_power_adc_read_avg(ch, AXK_CURRENT_AVG_CNT, &raw);
        if (ret != AXK_OK) {
            return ret;
        }
        out->raw[ch] = raw;
        out->mv[ch]  = axk_power_adc_to_mv(raw);
        out->ma[ch]  = axk_cur_mv_to_ma(out->mv[ch], s_axk_cur_offset[ch]);
    }

    /* 外部 ADC：接通分压网络 → 等待建立 → 采样 → 关断 */
    (void)axk_power_adc_exp_gate(1U);
    vTaskDelay(pdMS_TO_TICKS(AXK_BOARD_EXP_SETTLE_MS));

    ret = axk_power_adc_read_avg(AXK_BOARD_ADC_EXP_IDX, AXK_CURRENT_AVG_CNT, &raw);
    (void)axk_power_adc_exp_gate(0U);
    if (ret != AXK_OK) {
        return ret;
    }

    out->exp_raw = raw;
    out->exp_mv  = axk_power_adc_to_mv(raw);

    /* 分压比还原，溢出饱和到 65535 mV */
    input_mv = (uint32_t)out->exp_mv * (uint32_t)AXK_BOARD_EXP_ADC_DIV;
    out->exp_input_mv = (input_mv > 0xFFFFUL) ? 0xFFFFU : (uint16_t)input_mv;

    return AXK_OK;
}

/**
 * @brief 读取单路负载电流
 *
 * @param[in]  ch       通道下标，0~5 对应 CH1~CH6
 * @param[out] *ma      负载电流（mA），不可为空
 * @return     int32_t  操作状态
 *              - AXK_OK: 读取成功
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_RANGE: 下标越界
 *              - AXK_ERR_STATE: 未初始化
 *              - AXK_ERR_TIMEOUT: 采样超时
 */
int32_t axk_power_current_read_ch(uint8_t ch, int32_t *ma)
{
    uint16_t raw = 0U;
    uint16_t mv;
    int32_t  ret;

    if (ma == NULL) {
        return AXK_ERR_PARAM;
    }
    if (ch >= AXK_CURRENT_CH_NUM) {
        return AXK_ERR_RANGE;
    }
    if (s_axk_cur_inited == 0U) {
        return AXK_ERR_STATE;
    }

    ret = axk_power_adc_read_avg(ch, AXK_CURRENT_AVG_CNT, &raw);
    if (ret != AXK_OK) {
        return ret;
    }

    mv  = axk_power_adc_to_mv(raw);
    *ma = axk_cur_mv_to_ma(mv, s_axk_cur_offset[ch]);

    return AXK_OK;
}

/**
 * @brief 读取某一路的零漂值
 *
 * @param[in]  ch       通道下标，0~5 对应 CH1~CH6
 * @param[out] *mv      零漂电压（mV），不可为空
 * @return     int32_t  操作状态
 *              - AXK_OK: 读取成功
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_RANGE: 下标越界
 *              - AXK_ERR_STATE: 未初始化（未校准）
 */
int32_t axk_power_current_get_offset(uint8_t ch, uint16_t *mv)
{
    if (mv == NULL) {
        return AXK_ERR_PARAM;
    }
    if (ch >= AXK_CURRENT_CH_NUM) {
        return AXK_ERR_RANGE;
    }
    if (s_axk_cur_inited == 0U) {
        return AXK_ERR_STATE;
    }

    *mv = s_axk_cur_offset[ch];

    return AXK_OK;
}
