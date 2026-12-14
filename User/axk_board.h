/**
 * @file    axk_board.h
 * @brief   AiPi-MagicV1 Power 板级定义：引脚映射、通道/模拟量数量、公共常量与返回码
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 * @note    引脚口径见 docs/gpio-allocation.md（以立创EDA 网表为准）
 */

#ifndef AXK_BOARD_H
#define AXK_BOARD_H

#include "ch32v20x.h"

/* ---------------- 返回码 ---------------- */

/**
 * @brief 通用返回码
 */
typedef enum {
    AXK_OK          = 0,    /**< 成功 */
    AXK_ERROR       = -1,   /**< 未分类错误 */
    AXK_ERR_PARAM   = -2,   /**< 入参非法（空指针/越界） */
    AXK_ERR_RANGE   = -3,   /**< 数值超出允许范围 */
    AXK_ERR_TIMEOUT = -4,   /**< 外设操作超时 */
    AXK_ERR_BUSY    = -5,   /**< 资源忙（缓冲未取走） */
    AXK_ERR_STATE   = -6    /**< 状态不允许该操作 */
} axk_err_t;

/* ---------------- 通道与模拟量 ---------------- */

#define AXK_BOARD_CH_NUM            6U      /**< 5V 负载通道数 */
#define AXK_BOARD_ADC_NUM           7U      /**< 模拟量路数：6 路电流 + 1 路外部 ADC */
#define AXK_BOARD_ADC_EXP_IDX       6U      /**< 外部 ADC 在采样数组中的下标 */

#define AXK_BOARD_ADC_FULL_SCALE    4096U   /**< 12 位 ADC 转换码总数，LSB=VREF/4096 */
#define AXK_BOARD_ADC_MAX_CODE      4095U   /**< 12 位 ADC 饱和码（不能当有效读数） */
#ifndef AXK_BOARD_ADC_VREF_MV
#define AXK_BOARD_ADC_VREF_MV       3300U   /**< ADC 参考 VDDA 标称值（mV）；可按万用表实测覆盖 */
#endif

/**
 * @note 电流换算见 axk_power_math.c：I = (Vout−Vzero) / (Rshunt × Gain)。
 *       BOM：R22 等为 RE1206F1R010 10 mΩ ±1%；U23 等为 INA180A3IDBVR，增益 100 V/V。
 *       INA180 的 V+ 接 +5V，输出经 1 kΩ 与 100 nF 网络进 MCU 的 ADC 引脚，无外部增益网络。
 */
#ifndef AXK_BOARD_SHUNT_MOHM
#define AXK_BOARD_SHUNT_MOHM        10U     /**< 可按实测分流电阻覆盖（标称10 mΩ ±1%） */
#endif
#ifndef AXK_BOARD_INA_GAIN
#define AXK_BOARD_INA_GAIN          100U    /**< INA180A3 增益 100 V/V */
#endif

/**
 * @note 外部 ADC 经 R40/R41（10 kΩ 各一）1:1 分压，实际输入电压 = 采样值 × 2。
 */
#define AXK_BOARD_EXP_ADC_DIV       2U

/* ---------------- 引脚映射 ---------------- */

/* 六路负载开关使能（SY6280AAC，高有效，板上有 10 kΩ 下拉） */
#define AXK_BOARD_EN1_PORT          GPIOB
#define AXK_BOARD_EN1_PIN           GPIO_Pin_7      /* CH1，PB7 */
#define AXK_BOARD_EN2_PORT          GPIOB
#define AXK_BOARD_EN2_PIN           GPIO_Pin_4      /* CH2，PB4 */
#define AXK_BOARD_EN3_PORT          GPIOB
#define AXK_BOARD_EN3_PIN           GPIO_Pin_3      /* CH3，PB3 */
#define AXK_BOARD_EN4_PORT          GPIOA
#define AXK_BOARD_EN4_PIN           GPIO_Pin_10     /* CH4，PA10（与 PA11 共用焊盘；该脚也是 USART1_RX，本设计不用） */
#define AXK_BOARD_EN5_PORT          GPIOA
#define AXK_BOARD_EN5_PIN           GPIO_Pin_15     /* CH5，PA15 */
#define AXK_BOARD_EN6_PORT          GPIOA
#define AXK_BOARD_EN6_PIN           GPIO_Pin_12     /* CH6，PA12 */

/* 外部 ADC 门控（高有效：导通 Q3 → 拉开 Q2 栅极） */
#define AXK_BOARD_EXP_EN_PORT       GPIOB
#define AXK_BOARD_EXP_EN_PIN        GPIO_Pin_0      /* PB0 */

/* USB→+5V 负载开关故障回读（AP22814 FLG，开漏、低有效） */
#define AXK_BOARD_FLG_PORT          GPIOB
#define AXK_BOARD_FLG_PIN           GPIO_Pin_6      /* PB6 */

/**
 * @note PB5（BAT_VCC_EN）由 VBUS 经 R5/R4 分压自使能，固件默认不驱动该脚，
 *       保持浮空输入；如需软件关断再由应用层显式配置为输出。
 */
#define AXK_BOARD_BAT_EN_PORT       GPIOB
#define AXK_BOARD_BAT_EN_PIN        GPIO_Pin_5

/* 外部 ADC 接通后的建立时间（R40/R41 与分布电容，取保守值） */
#define AXK_BOARD_EXP_SETTLE_MS     2U

/* DDCP 插件总线：USART2，115200 8N1 */
#define AXK_BOARD_BUS_BAUDRATE      115200U

#endif /* AXK_BOARD_H */
