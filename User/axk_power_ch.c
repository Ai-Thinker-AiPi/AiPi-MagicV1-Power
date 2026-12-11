/**
 * @file    axk_power_ch.c
 * @brief   六路 5V 负载开关控制实现
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 */

#include "axk_power_ch.h"

/**
 * @brief 通道使能脚描述表
 */
typedef struct {
    GPIO_TypeDef *port;     /**< 端口 */
    uint16_t      pin;      /**< 引脚 */
} axk_ch_pin_t;

static const axk_ch_pin_t s_axk_ch_pin[AXK_BOARD_CH_NUM] = {
    { AXK_BOARD_EN1_PORT, AXK_BOARD_EN1_PIN },
    { AXK_BOARD_EN2_PORT, AXK_BOARD_EN2_PIN },
    { AXK_BOARD_EN3_PORT, AXK_BOARD_EN3_PIN },
    { AXK_BOARD_EN4_PORT, AXK_BOARD_EN4_PIN },
    { AXK_BOARD_EN5_PORT, AXK_BOARD_EN5_PIN },
    { AXK_BOARD_EN6_PORT, AXK_BOARD_EN6_PIN },
};

static uint8_t s_axk_ch_mask;       /**< 当前导通掩码缓存 */
static uint8_t s_axk_ch_inited;     /**< 初始化标志 */

/**
 * @brief 初始化六路使能引脚与故障回读脚，默认全部关断
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 初始化成功
 * @note  使能脚配置为推挽输出并先置低，与板上 10 kΩ 下拉一致
 */
int32_t axk_power_ch_init(void)
{
    GPIO_InitTypeDef cfg = {0};
    uint8_t          idx;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB, ENABLE);

    cfg.GPIO_Speed = GPIO_Speed_50MHz;
    cfg.GPIO_Mode  = GPIO_Mode_Out_PP;

    /* 先写输出寄存器为低再切输出，避免上电毛刺把某一路打开 */
    for (idx = 0U; idx < AXK_BOARD_CH_NUM; idx++) {
        GPIO_ResetBits(s_axk_ch_pin[idx].port, s_axk_ch_pin[idx].pin);
        cfg.GPIO_Pin = s_axk_ch_pin[idx].pin;
        GPIO_Init(s_axk_ch_pin[idx].port, &cfg);
    }

    /* 故障回读：FLG 为开漏输出，外部 10 kΩ 上拉到 VBUS，这里只做浮空输入 */
    cfg.GPIO_Pin  = AXK_BOARD_FLG_PIN;
    cfg.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(AXK_BOARD_FLG_PORT, &cfg);

    s_axk_ch_mask   = 0U;
    s_axk_ch_inited = 1U;

    return AXK_OK;
}

/**
 * @brief 设置单路负载开关状态（幂等）
 *
 * @param[in]  idx      通道下标，0~5 对应 CH1~CH6
 * @param[in]  on       1: 导通，0: 关断
 * @return     int32_t  操作状态
 *              - AXK_OK: 设置成功（状态未变化也返回成功）
 *              - AXK_ERR_RANGE: 下标越界
 *              - AXK_ERR_PARAM: on 不是 0/1
 *              - AXK_ERR_STATE: 未初始化
 */
int32_t axk_power_ch_set(uint8_t idx, uint8_t on)
{
    if (s_axk_ch_inited == 0U) {
        return AXK_ERR_STATE;
    }
    if (idx >= AXK_BOARD_CH_NUM) {
        return AXK_ERR_RANGE;
    }
    if (on > 1U) {
        return AXK_ERR_PARAM;
    }

    if (on != 0U) {
        GPIO_SetBits(s_axk_ch_pin[idx].port, s_axk_ch_pin[idx].pin);
        s_axk_ch_mask |= (uint8_t)(1U << idx);
    } else {
        GPIO_ResetBits(s_axk_ch_pin[idx].port, s_axk_ch_pin[idx].pin);
        s_axk_ch_mask &= (uint8_t)~(1U << idx);
    }

    return AXK_OK;
}

/**
 * @brief 批量设置六路状态（幂等）
 *
 * @param[in]  mask     位掩码，bit0~bit5 对应 CH1~CH6，1 为导通
 * @return     int32_t  操作状态
 *              - AXK_OK: 设置成功
 *              - AXK_ERR_STATE: 未初始化
 * @note  高位忽略，只取 bit0~bit5
 */
int32_t axk_power_ch_set_mask(uint32_t mask)
{
    uint8_t idx;

    if (s_axk_ch_inited == 0U) {
        return AXK_ERR_STATE;
    }

    for (idx = 0U; idx < AXK_BOARD_CH_NUM; idx++) {
        if ((mask & (1UL << idx)) != 0UL) {
            (void)axk_power_ch_set(idx, 1U);
        } else {
            (void)axk_power_ch_set(idx, 0U);
        }
    }

    return AXK_OK;
}

/**
 * @brief 查询驱动是否已初始化
 *
 * @return uint8_t 1 = 已初始化，0 = 未初始化
 * @note  供其他模块做前置判断（例如零漂校准），不带副作用
 */
uint8_t axk_power_ch_is_ready(void)
{
    return s_axk_ch_inited;
}

/**
 * @brief 关断全部通道（幂等）
 *
 * @return int32_t 操作状态
 *              - AXK_OK: 设置成功
 *              - AXK_ERR_STATE: 未初始化
 * @note  零漂校准前必须调用，保证采样值里没有负载电流
 */
int32_t axk_power_ch_all_off(void)
{
    return axk_power_ch_set_mask(0UL);
}

/**
 * @brief 读取单路状态
 *
 * @param[in]  idx      通道下标，0~5 对应 CH1~CH6
 * @return     int32_t  1 导通 / 0 关断
 *              - AXK_ERR_RANGE: 下标越界
 */
int32_t axk_power_ch_get(uint8_t idx)
{
    if (idx >= AXK_BOARD_CH_NUM) {
        return AXK_ERR_RANGE;
    }

    return ((s_axk_ch_mask & (uint8_t)(1U << idx)) != 0U) ? 1 : 0;
}

/**
 * @brief 读取六路状态掩码
 *
 * @return uint32_t 位掩码，bit0~bit5 对应 CH1~CH6，1 为导通
 */
uint32_t axk_power_ch_get_mask(void)
{
    return (uint32_t)s_axk_ch_mask;
}

/**
 * @brief 读取 USB→+5V 负载开关故障标志
 *
 * @return int32_t 0 正常 / 1 故障（FLG 为开漏低有效，已做反相）
 *              - AXK_ERR_STATE: 引脚未初始化
 */
int32_t axk_power_ch_get_fault(void)
{
    uint8_t level;

    if (s_axk_ch_inited == 0U) {
        return AXK_ERR_STATE;
    }

    /* FLG 低电平表示过流/过温，取反后 1 为故障 */
    level = (uint8_t)GPIO_ReadInputDataBit(AXK_BOARD_FLG_PORT, AXK_BOARD_FLG_PIN);

    return (level == 0U) ? 1 : 0;
}
