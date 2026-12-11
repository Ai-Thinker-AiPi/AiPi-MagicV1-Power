/**
 * @file    axk_power_adc.c
 * @brief   模拟量采样实现（ADC1 单次软件触发）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 */

#include "FreeRTOS.h"
#include "task.h"

#include "axk_power_adc.h"

/**
 * @brief 模拟量通道描述
 */
typedef struct {
    uint8_t adc_channel;    /**< ADC 通道号 */
    GPIO_TypeDef *port;     /**< 引脚端口 */
    uint16_t pin;           /**< 引脚 */
} axk_adc_ch_t;

/**
 * @note 顺序必须与 axk_adc_sample_t 的下标一致：
 *       0~5 = CH1~CH6 电流（PA0 / PB1 / PA7 / PA6 / PA5 / PA4），6 = 外部 ADC（PA1）
 */
static const axk_adc_ch_t s_axk_adc_ch[AXK_BOARD_ADC_NUM] = {
    { ADC_Channel_0, GPIOA, GPIO_Pin_0 },
    { ADC_Channel_9, GPIOB, GPIO_Pin_1 },
    { ADC_Channel_7, GPIOA, GPIO_Pin_7 },
    { ADC_Channel_6, GPIOA, GPIO_Pin_6 },
    { ADC_Channel_5, GPIOA, GPIO_Pin_5 },
    { ADC_Channel_4, GPIOA, GPIO_Pin_4 },
    { ADC_Channel_1, GPIOA, GPIO_Pin_1 },
};

static uint8_t s_axk_adc_inited;    /**< 初始化标志 */

/**
 * @brief 单通道转换一次（阻塞轮询）
 *
 * @param[in]  channel  ADC 通道号
 * @param[out] *raw     12 位原始值，不可为空
 * @return     int32_t  操作状态
 *              - AXK_OK: 转换完成
 *              - AXK_ERR_TIMEOUT: 等待 EOC 超时
 * @note  采样时间取 239.5 周期，兼顾 INA180 输出的低阻抗与分压网络的高阻抗
 */
static int32_t axk_adc_convert_once(uint8_t channel, uint16_t *raw)
{
    uint32_t guard = 200000U;

    ADC_RegularChannelConfig(ADC1, channel, 1, ADC_SampleTime_239Cycles5);
    ADC_ClearFlag(ADC1, ADC_FLAG_EOC);
    ADC_SoftwareStartConvCmd(ADC1, ENABLE);

    while (ADC_GetFlagStatus(ADC1, ADC_FLAG_EOC) == RESET) {
        if (--guard == 0U) {
            return AXK_ERR_TIMEOUT;
        }
    }

    *raw = ADC_GetConversionValue(ADC1);

    return AXK_OK;
}

/**
 * @brief 初始化 ADC1 与模拟输入引脚，并完成自校准
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 初始化成功
 *              - AXK_ERR_TIMEOUT: 自校准超时
 * @note  ADC 时钟取 PCLK2/8（96 MHz 主频下为 12 MHz），单次软件触发、非扫描模式
 */
int32_t axk_power_adc_init(void)
{
    GPIO_InitTypeDef cfg = {0};
    ADC_InitTypeDef  adc = {0};
    uint32_t         guard;
    uint8_t          idx;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB | RCC_APB2Periph_ADC1, ENABLE);

    /* ADC 时钟不得超过 14 MHz：96 MHz / 8 = 12 MHz */
    RCC_ADCCLKConfig(RCC_PCLK2_Div8);

    /* 模拟输入脚（浮空无上下拉由 AIN 模式保证） */
    cfg.GPIO_Speed = GPIO_Speed_50MHz;
    cfg.GPIO_Mode  = GPIO_Mode_AIN;
    for (idx = 0U; idx < AXK_BOARD_ADC_NUM; idx++) {
        cfg.GPIO_Pin = s_axk_adc_ch[idx].pin;
        GPIO_Init(s_axk_adc_ch[idx].port, &cfg);
    }

    /* 外部 ADC 门控：默认关断，避免常态给分压网络加电 */
    GPIO_ResetBits(AXK_BOARD_EXP_EN_PORT, AXK_BOARD_EXP_EN_PIN);
    cfg.GPIO_Pin  = AXK_BOARD_EXP_EN_PIN;
    cfg.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_Init(AXK_BOARD_EXP_EN_PORT, &cfg);

    ADC_DeInit(ADC1);
    adc.ADC_Mode               = ADC_Mode_Independent;
    adc.ADC_ScanConvMode       = DISABLE;
    adc.ADC_ContinuousConvMode = DISABLE;
    adc.ADC_ExternalTrigConv   = ADC_ExternalTrigConv_None;
    adc.ADC_DataAlign          = ADC_DataAlign_Right;
    adc.ADC_NbrOfChannel       = 1U;
    adc.ADC_OutputBuffer       = ADC_OutputBuffer_Disable;
    adc.ADC_Pga                = ADC_Pga_1;
    ADC_Init(ADC1, &adc);

    ADC_Cmd(ADC1, ENABLE);

    /* 自校准：复位校准 → 等待完成 → 启动校准 → 等待完成 */
    ADC_ResetCalibration(ADC1);
    guard = 200000U;
    while (ADC_GetResetCalibrationStatus(ADC1) == SET) {
        if (--guard == 0U) {
            return AXK_ERR_TIMEOUT;
        }
    }

    ADC_StartCalibration(ADC1);
    guard = 200000U;
    while (ADC_GetCalibrationStatus(ADC1) == SET) {
        if (--guard == 0U) {
            return AXK_ERR_TIMEOUT;
        }
    }

    s_axk_adc_inited = 1U;

    return AXK_OK;
}

/**
 * @brief 控制外部 ADC 门控（PB0）
 *
 * @param[in]  on       1: 接通分压电路，0: 断开
 * @return     int32_t  操作状态
 *              - AXK_OK: 设置成功
 *              - AXK_ERR_STATE: 未初始化
 *              - AXK_ERR_PARAM: on 不是 0/1
 */
int32_t axk_power_adc_exp_gate(uint8_t on)
{
    if (s_axk_adc_inited == 0U) {
        return AXK_ERR_STATE;
    }
    if (on > 1U) {
        return AXK_ERR_PARAM;
    }

    if (on != 0U) {
        GPIO_SetBits(AXK_BOARD_EXP_EN_PORT, AXK_BOARD_EXP_EN_PIN);
    } else {
        GPIO_ResetBits(AXK_BOARD_EXP_EN_PORT, AXK_BOARD_EXP_EN_PIN);
    }

    return AXK_OK;
}

/**
 * @brief 采样全部模拟量（阻塞，约 3 ms）
 *
 * @param[out] *out     采样结果，不可为空
 * @return     int32_t  操作状态
 *              - AXK_OK: 采样成功
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_STATE: 未初始化
 *              - AXK_ERR_TIMEOUT: 某一路转换超时
 * @note  外部 ADC 需要打开门控（PB0）并等待建立时间，采样完成后自动关断门控；
 *        内部使用 vTaskDelay 等待建立时间，只允许在任务上下文调用
 */
int32_t axk_power_adc_sample(axk_adc_sample_t *out)
{
    int32_t ret;
    uint8_t idx;

    if (out == NULL) {
        return AXK_ERR_PARAM;
    }
    if (s_axk_adc_inited == 0U) {
        return AXK_ERR_STATE;
    }

    for (idx = 0U; idx < AXK_BOARD_ADC_EXP_IDX; idx++) {
        ret = axk_adc_convert_once(s_axk_adc_ch[idx].adc_channel, &out->raw[idx]);
        if (ret != AXK_OK) {
            return ret;
        }
        out->mv[idx] = axk_power_adc_to_mv(out->raw[idx]);
    }

    /* 外部 ADC：接通分压网络，等建立后采样，再关断以降低常态功耗 */
    (void)axk_power_adc_exp_gate(1U);
    vTaskDelay(pdMS_TO_TICKS(AXK_BOARD_EXP_SETTLE_MS));

    idx = AXK_BOARD_ADC_EXP_IDX;
    ret = axk_adc_convert_once(s_axk_adc_ch[idx].adc_channel, &out->raw[idx]);
    out->mv[idx] = axk_power_adc_to_mv(out->raw[idx]);

    (void)axk_power_adc_exp_gate(0U);

    return ret;
}

/**
 * @brief 原始值折算为毫伏
 *
 * @param[in]  raw      12 位原始值
 * @return     uint16_t 电压（mV）
 * @note  定点换算：raw × 3300 / 4095，用 32 位中间量避免溢出
 */
uint16_t axk_power_adc_to_mv(uint16_t raw)
{
    uint32_t value = (uint32_t)raw;

    value = (value * AXK_BOARD_ADC_VREF_MV) / AXK_BOARD_ADC_FULL_SCALE;
    if (value > 0xFFFFUL) {
        value = 0xFFFFUL;
    }

    return (uint16_t)value;
}
