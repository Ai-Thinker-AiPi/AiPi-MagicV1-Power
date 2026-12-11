/**
 * @file    axk_power_adc.c
 * @brief   ADC 硬件驱动实现（ADC1 单次软件触发 + 算术平均）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 */

#include "axk_power_adc.h"

/**
 * @brief 模拟量通道描述
 */
typedef struct {
    uint8_t       adc_channel;  /**< ADC 通道号 */
    GPIO_TypeDef *port;         /**< 引脚端口 */
    uint16_t      pin;          /**< 引脚 */
} axk_adc_ch_t;

/**
 * @note 顺序必须与业务层下标一致：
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
 * @brief 选通道并转换一次（内部使用，已保证入参有效）
 *
 * @param[in]  adc_channel  ADC 通道号
 * @param[out] *raw         12 位原始值，不可为空
 * @return     int32_t      操作状态
 *              - AXK_OK: 转换完成
 *              - AXK_ERR_TIMEOUT: 等待 EOC 超时
 * @note  采样时间取 239.5 周期，兼顾 INA180 输出的低阻抗与分压网络的高阻抗
 */
static int32_t axk_adc_convert_raw(uint8_t adc_channel, uint16_t *raw)
{
    uint32_t guard = 200000U;

    ADC_RegularChannelConfig(ADC1, adc_channel, 1, ADC_SampleTime_239Cycles5);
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
 * @note  ADC 时钟取 PCLK2/8（120 MHz 主频 → PCLK2 60 MHz → ADC 7.5 MHz），单次软件触发；
 *        外部 ADC 门控（PB0）初始化为关断
 */
int32_t axk_power_adc_init(void)
{
    GPIO_InitTypeDef cfg = {0};
    ADC_InitTypeDef  adc = {0};
    uint32_t         guard;
    uint8_t          idx;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB | RCC_APB2Periph_ADC1, ENABLE);

    /* ADC 时钟不得超过 14 MHz：120 MHz / 2 / 8 = 7.5 MHz */
    RCC_ADCCLKConfig(RCC_PCLK2_Div8);

    /* 模拟输入脚 */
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
 * @brief 单次转换一路模拟量
 *
 * @param[in]  idx      模拟量下标：0~5 = CH1~CH6 电流，6 = 外部 ADC
 * @param[out] *raw     12 位原始值，不可为空
 * @return     int32_t  操作状态
 *              - AXK_OK: 转换完成
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_RANGE: 下标越界
 *              - AXK_ERR_STATE: 未初始化
 *              - AXK_ERR_TIMEOUT: 等待 EOC 超时
 */
int32_t axk_power_adc_convert(uint8_t idx, uint16_t *raw)
{
    if (raw == NULL) {
        return AXK_ERR_PARAM;
    }
    if (idx >= AXK_BOARD_ADC_NUM) {
        return AXK_ERR_RANGE;
    }
    if (s_axk_adc_inited == 0U) {
        return AXK_ERR_STATE;
    }

    return axk_adc_convert_raw(s_axk_adc_ch[idx].adc_channel, raw);
}

/**
 * @brief 平均转换一路模拟量
 *
 * @param[in]  idx      模拟量下标：0~5 = CH1~CH6 电流，6 = 外部 ADC
 * @param[in]  cnt      采样次数，1~AXK_ADC_AVG_MAX
 * @param[out] *raw     平均后的 12 位原始值，不可为空
 * @return     int32_t  操作状态
 *              - AXK_OK: 转换完成
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_RANGE: 下标或次数越界
 *              - AXK_ERR_STATE: 未初始化
 *              - AXK_ERR_TIMEOUT: 等待 EOC 超时
 * @note  算术平均，不做中值滤波；调用方按需要决定次数
 */
int32_t axk_power_adc_read_avg(uint8_t idx, uint8_t cnt, uint16_t *raw)
{
    uint32_t sum = 0UL;
    uint16_t value = 0U;
    int32_t  ret;
    uint8_t  loop;

    if (raw == NULL) {
        return AXK_ERR_PARAM;
    }
    if (idx >= AXK_BOARD_ADC_NUM) {
        return AXK_ERR_RANGE;
    }
    if ((cnt == 0U) || (cnt > AXK_ADC_AVG_MAX)) {
        return AXK_ERR_RANGE;
    }
    if (s_axk_adc_inited == 0U) {
        return AXK_ERR_STATE;
    }

    for (loop = 0U; loop < cnt; loop++) {
        ret = axk_adc_convert_raw(s_axk_adc_ch[idx].adc_channel, &value);
        if (ret != AXK_OK) {
            return ret;
        }
        sum += (uint32_t)value;
    }

    *raw = (uint16_t)(sum / (uint32_t)cnt);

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
