/**
 * @file    axk_power_ch.c
 * @brief   六路 5V 负载开关控制实现：原子软件锁、VBUS 感知与 FLG 读取
 * @author  Ai-Thinker AiPi
 * @date    2026-12-14
 */

#include "FreeRTOS.h"
#include "task.h"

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

static volatile uint8_t s_axk_ch_mask;      /**< 软件命令态掩码（不是引脚回读） */
static uint8_t s_axk_ch_inited;             /**< 初始化标志 */
static volatile uint8_t s_axk_ch_cal_locked; /**< 校准锁：1 时拒绝通道写入 */

/**
 * @brief 保存中断状态并关中断（可在调度器启动前使用）
 *
 * @return uint32_t 原 mstatus 状态，用于恢复
 */
static uint32_t axk_ch_irq_save(void)
{
    return (uint32_t)portSET_INTERRUPT_MASK_FROM_ISR();
}

/**
 * @brief 恢复调用 axk_ch_irq_save 保存的中断状态
 *
 * @param[in] saved 保存的 mstatus 值
 * @return void
 */
static void axk_ch_irq_restore(uint32_t saved)
{
    portCLEAR_INTERRUPT_MASK_FROM_ISR(saved);
}

/**
 * @brief 不加锁地设置单路引脚与命令缓存（调用方已关中断）
 *
 * @param[in] idx 通道下标 0~5
 * @param[in] on  0/1
 * @return void
 */
static void axk_ch_set_locked_ctx(uint8_t idx, uint8_t on)
{
    if (on != 0U) {
        GPIO_SetBits(s_axk_ch_pin[idx].port, s_axk_ch_pin[idx].pin);
        s_axk_ch_mask |= (uint8_t)(1U << idx);
    } else {
        GPIO_ResetBits(s_axk_ch_pin[idx].port, s_axk_ch_pin[idx].pin);
        s_axk_ch_mask &= (uint8_t)~(1U << idx);
    }
}

/**
 * @brief 初始化六路使能引脚、FLG 与 VBUS 感知输入，默认全部关断
 *
 * @return int32_t 操作状态（AXK_OK）
 * @note  EN 脚先置低再切推挽；PB6（FLG）与 PB5（VBUS 分压/EN）配置为高阻输入。
 *        不驱动 PB5：其自使能来自 VBUS 分压，软件关断需硬件改版，不在此处尝试。
 */
int32_t axk_power_ch_init(void)
{
    GPIO_InitTypeDef cfg = {0};
    uint8_t          idx;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB, ENABLE);

    cfg.GPIO_Speed = GPIO_Speed_50MHz;
    cfg.GPIO_Mode  = GPIO_Mode_Out_PP;
    for (idx = 0U; idx < AXK_BOARD_CH_NUM; idx++) {
        GPIO_ResetBits(s_axk_ch_pin[idx].port, s_axk_ch_pin[idx].pin);
        cfg.GPIO_Pin = s_axk_ch_pin[idx].pin;
        GPIO_Init(s_axk_ch_pin[idx].port, &cfg);
    }

    cfg.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    cfg.GPIO_Pin  = AXK_BOARD_FLG_PIN;
    GPIO_Init(AXK_BOARD_FLG_PORT, &cfg);
    cfg.GPIO_Pin  = AXK_BOARD_BAT_EN_PIN;
    GPIO_Init(AXK_BOARD_BAT_EN_PORT, &cfg);

    s_axk_ch_mask = 0U;
    s_axk_ch_cal_locked = 0U;
    s_axk_ch_inited = 1U;

    return AXK_OK;
}

/**
 * @brief 设置单路负载开关状态（幂等）
 *
 * @param[in]  idx      通道下标 0~5
 * @param[in]  on       1=开，0=关
 * @return     int32_t  AXK_OK / AXK_ERR_STATE / AXK_ERR_RANGE / AXK_ERR_PARAM / AXK_ERR_BUSY
 * @note  与校准锁同一临界区判定；锁定时绝不改变 ODR，避免零漂采到负载电流。
 */
int32_t axk_power_ch_set(uint8_t idx, uint8_t on)
{
    uint32_t saved;
    int32_t  ret = AXK_OK;

    if (s_axk_ch_inited == 0U) {
        return AXK_ERR_STATE;
    }
    if (idx >= AXK_BOARD_CH_NUM) {
        return AXK_ERR_RANGE;
    }
    if (on > 1U) {
        return AXK_ERR_PARAM;
    }

    saved = axk_ch_irq_save();
    if (s_axk_ch_cal_locked != 0U) {
        ret = AXK_ERR_BUSY;
    } else {
        axk_ch_set_locked_ctx(idx, on);
    }
    axk_ch_irq_restore(saved);

    return ret;
}

/**
 * @brief 批量设置六路状态（幂等）
 *
 * @param[in]  mask     位掩码 bit0~5=CH1~CH6，高位忽略
 * @return     int32_t  AXK_OK / AXK_ERR_STATE / AXK_ERR_BUSY
 * @note  一次原子更新六路；锁定期整体拒绝，不会出现仅改一半的状态。
 */
int32_t axk_power_ch_set_mask(uint32_t mask)
{
    uint32_t saved;
    uint8_t  idx;

    if (s_axk_ch_inited == 0U) {
        return AXK_ERR_STATE;
    }

    saved = axk_ch_irq_save();
    if (s_axk_ch_cal_locked != 0U) {
        axk_ch_irq_restore(saved);
        return AXK_ERR_BUSY;
    }
    for (idx = 0U; idx < AXK_BOARD_CH_NUM; idx++) {
        axk_ch_set_locked_ctx(idx, (uint8_t)(((mask >> idx) & 0x01U) != 0U ? 1U : 0U));
    }
    axk_ch_irq_restore(saved);

    return AXK_OK;
}

/**
 * @brief 查询驱动是否已初始化
 *
 * @return uint8_t 1=已初始化，0=未初始化
 */
uint8_t axk_power_ch_is_ready(void)
{
    return s_axk_ch_inited;
}

/**
 * @brief 关断全部通道（幂等）
 *
 * @return int32_t AXK_OK / AXK_ERR_STATE / AXK_ERR_BUSY
 */
int32_t axk_power_ch_all_off(void)
{
    return axk_power_ch_set_mask(0UL);
}

/**
 * @brief 读取单路软件命令态
 *
 * @param[in] idx 通道下标 0~5
 * @return int32_t 1=命令开，0=命令关，AXK_ERR_RANGE=越界
 */
int32_t axk_power_ch_get_commanded(uint8_t idx)
{
    if (idx >= AXK_BOARD_CH_NUM) {
        return AXK_ERR_RANGE;
    }

    return ((s_axk_ch_mask & (uint8_t)(1U << idx)) != 0U) ? 1 : 0;
}

/**
 * @brief 读取六路软件命令态掩码
 *
 * @return uint32_t bit0~5=CH1~CH6 命令开；仅软件缓存
 */
uint32_t axk_power_ch_get_commanded_mask(void)
{
    return (uint32_t)s_axk_ch_mask;
}

/**
 * @brief 尝试原子取得校准锁（要求六路命令全关）
 *
 * @return int32_t AXK_OK=锁定成功；AXK_ERR_STATE=未初始化或未全关；AXK_ERR_BUSY=已锁定
 * @note  关中断后同时检查掩码与锁并置位；与 set/set_mask 的检查在同一临界区内完成，
 *        调度器启动前后的单核调用都安全。
 */
int32_t axk_power_ch_lock_for_calibration(void)
{
    uint32_t saved;
    int32_t  ret;

    if (s_axk_ch_inited == 0U) {
        return AXK_ERR_STATE;
    }
    saved = axk_ch_irq_save();
    if (s_axk_ch_cal_locked != 0U) {
        ret = AXK_ERR_BUSY;
    } else if (s_axk_ch_mask != 0U) {
        ret = AXK_ERR_STATE;
    } else {
        s_axk_ch_cal_locked = 1U;
        ret = AXK_OK;
    }
    axk_ch_irq_restore(saved);

    return ret;
}

/**
 * @brief 释放校准锁
 *
 * @return void
 */
void axk_power_ch_unlock_after_calibration(void)
{
    uint32_t saved = axk_ch_irq_save();

    s_axk_ch_cal_locked = 0U;
    axk_ch_irq_restore(saved);
}

/**
 * @brief 读取 VBUS 在位（PB5 经分压后的电平）
 *
 * @return uint8_t 1=高（USB VBUS 约 4.5 V），0=低/无 VBUS
 */
uint8_t axk_power_ch_usb_present(void)
{
    uint8_t present = (uint8_t)GPIO_ReadInputDataBit(AXK_BOARD_BAT_EN_PORT, AXK_BOARD_BAT_EN_PIN);

    return (present != 0U) ? 1U : 0U;
}

/**
 * @brief 读取 U13 故障标志（低有效，已反相）
 *
 * @return int32_t 0=正常或 VBUS 不在位；1=VBUS 在位且 FLG 低；AXK_ERR_STATE=未初始化
 * @note  VBUS 不在位时 R3 上拉源消失，PB6 低电平不能解释为 U13 过流，故先门控。
 */
int32_t axk_power_ch_get_fault(void)
{
    uint8_t level;

    if (s_axk_ch_inited == 0U) {
        return AXK_ERR_STATE;
    }
    if (axk_power_ch_usb_present() == 0U) {
        return 0;
    }

    level = (uint8_t)GPIO_ReadInputDataBit(AXK_BOARD_FLG_PORT, AXK_BOARD_FLG_PIN);

    return (level == 0U) ? 1 : 0;
}
