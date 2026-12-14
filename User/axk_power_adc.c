/**
 * @file    axk_power_adc.c
 * @brief   ADC 硬件驱动实现：最大采样时间、官方校准补偿、过采样与门控
 * @author  Ai-Thinker AiPi
 * @date    2026-12-14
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
 * @note 顺序与业务层下标一致：0~5=CH1~CH6 电流；6=外部 ADC。
 *       采样电阻 10 mΩ、INA180A3 增益 100；V+ 接板上 +5V，输出摆幅线性区到 4.97 V，
 *       但 MCU ADC 输入上限 3.3 V，因此由 4095 饱和标志通知上层，绝不把饱和码当真实电流。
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

static int16_t s_axk_adc_cal;       /**< WCH 芯片校准偏移，加到每次转换码 */
static uint8_t s_axk_adc_inited;    /**< 初始化标志 */

/**
 * @brief 选通一个 ADC 通道并转换一次，再应用芯片校准偏移
 *
 * @param[in]  adc_channel  ADC 通道号
 * @param[out] *code        12 位校准后转换码，不可为空
 * @param[out] *saturated   可空；正满轨时置位
 * @return     int32_t      操作状态
 *              - AXK_OK: 转换完成
 *              - AXK_ERR_TIMEOUT: 等待 EOC 超时
 * @note  采样时间固定为器件最长档 239.5 周期；Get_CalibrationValue 的偏移按官方示例
 *        加到码值上，0/4095 与溢出做钳位，避免把硬件校准误差留在电流读数内。
 */
static int32_t axk_adc_convert_channel(uint8_t adc_channel, uint16_t *code, uint8_t *saturated)
{
    uint32_t guard = 200000U;
    uint16_t raw;
    int32_t  corrected;

    ADC_RegularChannelConfig(ADC1, adc_channel, 1, ADC_SampleTime_239Cycles5);
    ADC_ClearFlag(ADC1, ADC_FLAG_EOC);
    ADC_SoftwareStartConvCmd(ADC1, ENABLE);

    while (ADC_GetFlagStatus(ADC1, ADC_FLAG_EOC) == RESET) {
        if (--guard == 0U) {
            return AXK_ERR_TIMEOUT;
        }
    }

    raw = ADC_GetConversionValue(ADC1);
    corrected = (int32_t)raw + (int32_t)s_axk_adc_cal;
    if (saturated != NULL) {
        *saturated = 0U;
    }
    if (raw == 0U) {
        corrected = 0;
    } else if (raw >= (uint16_t)AXK_BOARD_ADC_MAX_CODE) {
        corrected = (int32_t)AXK_BOARD_ADC_MAX_CODE;
        if (saturated != NULL) {
            *saturated = 1U;
        }
    } else if (corrected <= 0) {
        corrected = 0;
    } else if (corrected >= (int32_t)AXK_BOARD_ADC_MAX_CODE) {
        corrected = (int32_t)AXK_BOARD_ADC_MAX_CODE;
        if (saturated != NULL) {
            *saturated = 1U;
        }
    }
    *code = (uint16_t)corrected;

    return AXK_OK;
}

/**
 * @brief 初始化 ADC1 与模拟输入引脚，并完成硬件校准
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 初始化成功
 *              - AXK_ERR_TIMEOUT: 自校准超时
 * @note  ADC 时钟 = PCLK2(60 MHz)/8 = 7.5 MHz，在该频率下用最长 239.5 周期采集；
 *        ADC_ResetCalibration 后用 WCH 的 Get_CalibrationValue 取本次芯片校准补偿，
 *        再打开 ADC 内部缓冲（官方示例流程）。外部门控 PB0 默认拉低关断。
 */
int32_t axk_power_adc_init(void)
{
    GPIO_InitTypeDef cfg = {0};
    ADC_InitTypeDef  adc = {0};
    uint32_t         guard;
    uint8_t          idx;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB | RCC_APB2Periph_ADC1, ENABLE);

    /* 7.5 MHz 是当前 60 MHz PCLK2 下允许的最慢 ADC 时钟，配合最大采样周期最大化建立时间 */
    RCC_ADCCLKConfig(RCC_PCLK2_Div8);

    cfg.GPIO_Speed = GPIO_Speed_50MHz;
    cfg.GPIO_Mode  = GPIO_Mode_AIN;
    for (idx = 0U; idx < AXK_BOARD_ADC_NUM; idx++) {
        cfg.GPIO_Pin = s_axk_adc_ch[idx].pin;
        GPIO_Init(s_axk_adc_ch[idx].port, &cfg);
    }

    /* 外部 ADC 门控：默认关断，先写 ODR 再切推挽，避免上电毛刺 */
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
    adc.ADC_OutputBuffer       = ADC_OutputBuffer_Disable;   /* 校准期间关闭内部缓冲 */
    adc.ADC_Pga                = ADC_Pga_1;                  /* 不放大，保留 INA180 的 0~3.3 V 信号 */
    ADC_Init(ADC1, &adc);

    ADC_Cmd(ADC1, ENABLE);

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

    /* WCH 官方流程：校准后取该芯片的偏移补偿值，然后打开内部缓冲 */
    s_axk_adc_cal = Get_CalibrationValue(ADC1);
    ADC_BufferCmd(ADC1, ENABLE);
    s_axk_adc_inited = 1U;

    return AXK_OK;
}

/**
 * @brief 单次转换一路模拟量
 *
 * @param[in]  idx       模拟量下标：0~5=CH1~CH6 电流，6=外部 ADC
 * @param[out] *raw      12 位校准后转换码，不可为空
 * @param[out] *saturated 可空；正满轨时置 1
 * @return     int32_t   操作状态
 *              - AXK_OK: 转换完成
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_RANGE: 下标越界
 *              - AXK_ERR_STATE: 未初始化
 *              - AXK_ERR_TIMEOUT: 等待 EOC 超时
 */
int32_t axk_power_adc_convert(uint8_t idx, uint16_t *raw, uint8_t *saturated)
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

    return axk_adc_convert_channel(s_axk_adc_ch[idx].adc_channel, raw, saturated);
}

/**
 * @brief 连续多次转换一路并返回去极值后的校准码累加和
 *
 * @param[in]  idx        模拟量下标 0~6
 * @param[in]  cnt        采样次数，5~AXK_ADC_AVG_MAX
 * @param[out] *sum       去掉最高2、最低2后的累加和，不可为空
 * @param[out] *kept_cnt  可空；保留的样本数（cnt-4）
 * @param[out] *saturated 可空；任一样本正满轨置1
 * @return     int32_t    操作状态
 *              - AXK_OK: 成功
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_RANGE: 下标/次数越界
 *              - AXK_ERR_STATE: 未初始化
 *              - AXK_ERR_TIMEOUT: 等待 EOC 超时
 * @note  O(n)在线跟踪最大两个、最小两个值；cnt次里丢弃2高2低。常规去极值平均
 *        可抵抗偶发毛刺，避免排序/大数组挤占本只有几KB SRAM的栈。换道首样仍丢弃。
 */
int32_t axk_power_adc_read_trimmed(uint8_t idx, uint16_t cnt, uint32_t *sum,
                                   uint16_t *kept_cnt, uint8_t *saturated)
{
    uint32_t acc = 0UL;
    uint16_t value = 0U;
    uint16_t min1 = 0xFFFFU;
    uint16_t min2 = 0xFFFFU;
    uint16_t max1 = 0U;
    uint16_t max2 = 0U;
    uint16_t loop;
    uint8_t  ch_sat = 0U;
    uint8_t  sat_any = 0U;
    int32_t  ret;
    uint8_t  channel;
    uint32_t trimmed;

    if (sum == NULL) {
        return AXK_ERR_PARAM;
    }
    if ((idx >= AXK_BOARD_ADC_NUM) || (cnt < (2U * AXK_ADC_TRIM_DROP_CNT + 1U)) ||
        (cnt > AXK_ADC_AVG_MAX)) {
        return AXK_ERR_RANGE;
    }
    if (s_axk_adc_inited == 0U) {
        return AXK_ERR_STATE;
    }

    channel = s_axk_adc_ch[idx].adc_channel;
    (void)axk_adc_convert_channel(channel, &value, &ch_sat);   /* 丢弃换道首样 */
    for (loop = 0U; loop < cnt; loop++) {
        ret = axk_adc_convert_channel(channel, &value, &ch_sat);
        if (ret != AXK_OK) {
            return ret;
        }
        acc += (uint32_t)value;
        sat_any |= ch_sat;

        /* 在线维护最大两个/最小两个；严格比较也能正确统计重复的极值。 */
        if (value < min1) {
            min2 = min1;
            min1 = value;
        } else if (value < min2) {
            min2 = value;
        }
        if (value > max1) {
            max2 = max1;
            max1 = value;
        } else if (value > max2) {
            max2 = value;
        }
    }

#if (AXK_ADC_TRIM_DROP_CNT == 0U)
    trimmed = acc;                       /* 常规算术平均：保留全部样本 */
#elif (AXK_ADC_TRIM_DROP_CNT == 2U)
    trimmed = acc - (uint32_t)min1 - (uint32_t)min2 - (uint32_t)max1 - (uint32_t)max2;
#else
#error "AXK_ADC_TRIM_DROP_CNT currently supports 0 or 2"
#endif
    *sum = trimmed;
    if (kept_cnt != NULL) {
        *kept_cnt = (uint16_t)(cnt - (2U * AXK_ADC_TRIM_DROP_CNT));
    }
    if (saturated != NULL) {
        *saturated = sat_any;
    }

    return AXK_OK;
}

/**
 * @brief 查询 ADC 是否初始化完成
 *
 * @return uint8_t 1=已初始化，0=未初始化
 */
uint8_t axk_power_adc_is_ready(void)
{
    return s_axk_adc_inited;
}

/**
 * @brief 读取芯片 ADC 硬件校准补偿值
 *
 * @return int16_t 写入每次转换码的偏移
 */
int16_t axk_power_adc_get_calibration(void)
{
    return s_axk_adc_cal;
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
