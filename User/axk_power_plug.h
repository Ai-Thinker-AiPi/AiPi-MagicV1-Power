/**
 * @file    axk_power_plug.h
 * @brief   Power 六路电流推断负载在位状态机（纯整数、无硬件/RTOS依赖，可宿主单测）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-18
 * @note    read8 输出“当前已确认在位”：仅当通道命令ON且完成初始化稳定性判定后为1。
 *          tools/call/自动上电改变命令不产生事件，ON后静默建立基线；之后已确认状态
 *          发生稳定转变才返回事件位。OFF时电流不可观测，read8清0且不当作拔出。
 */
#ifndef AXK_POWER_PLUG_H
#define AXK_POWER_PLUG_H

#include <stdint.h>

#define AXK_POWER_PLUG_CH_NUM       6U      /**< CH1~CH6 */
#define AXK_PLUG_ON_MA              7       /**< 高门限：>7mA 计为有载候选 */
#define AXK_PLUG_OFF_MA             5       /**< 低门限：<5mA 计为空载候选；5~7mA 保持/未知 */
#define AXK_PLUG_ON_QUIET           2U      /**< 插入/初始有载：连续2个完整快照 >ON 才确认 */
#define AXK_PLUG_QUIET              2U      /**< 拔出：连续2个完整快照 <OFF 才确认（≈0.5s） */

/** @brief 单通道状态（供调试/单测观察，不直接映射线上协议） */
#define AXK_POWER_PLUG_ST_OFF       0U      /**< 命令OFF：电流不可观测，read8=0 */
#define AXK_POWER_PLUG_ST_INIT      1U      /**< 命令ON后的初始化：静默建立基线，不产生事件 */
#define AXK_POWER_PLUG_ST_ABSENT    2U      /**< 已确认无载：之后稳定 >ON 才报接入 */
#define AXK_POWER_PLUG_ST_PRESENT   3U      /**< 已确认在位：之后稳定 <OFF 才报拔出 */

/** @brief 六路插拔检测状态（调用方负责临界区/互斥；零初始化+首次poll可自动识别boot-on） */
typedef struct {
    uint8_t mode[AXK_POWER_PLUG_CH_NUM];    /**< AXK_POWER_PLUG_ST_* */
    uint8_t quiet[AXK_POWER_PLUG_CH_NUM];   /**< 连续同向有效快照计数（INIT按trend判同向） */
    uint8_t trend[AXK_POWER_PLUG_CH_NUM];   /**< INIT计数方向：0=无，1=高，2=低；反向先清零 */
    uint8_t present_mask;                   /**< 已确认在位位图 bit0~5；直接对应read8 */
} axk_power_plug_state_t;

/**
 * @brief 应用一次成功的命令掩码变化：OFF镜像清read8，ON进入初始化（静默），不返回事件
 *
 * @param[in,out] *st       状态机，不可为空
 * @param[in]     before    写入前命令掩码（bit0~5）
 * @param[in]     after     写入后命令掩码（bit0~5）
 * @return void
 * @note 只处理changed位；同值重写不改状态。失败/非法命令不应调用此函数。
 */
void axk_power_plug_apply_mask(axk_power_plug_state_t *st, uint8_t before, uint8_t after);

/**
 * @brief 用一次成功电流快照推进状态机，返回需上报的在位变化位图
 *
 * @param[in,out] *st            状态机，不可为空
 * @param[in]     *ma            六路电流mA，不可为空
 * @param[in]     commanded_mask 本快照对应命令掩码（bit0~5）
 * @return uint8_t 事件位图：bit=1表示该通道发生事件（值由present_mask当前位决定）；
 *                 仅初始化完成后（ABSENT<->PRESENT）的稳定变化会置位。
 * @note  IN状态需要连续2个>ON或<OFF定性，带内保持未知；基线确认不产生事件。
 *        初始化完成后：PRESENT需连续2次<OFF才报拔出；ABSENT需连续2次>ON才报接入。
 *        命令OFF通道清为OFF且不产生事件；自动boot-on的ON位在首次poll自动进入INIT。
 */
uint8_t axk_power_plug_poll(axk_power_plug_state_t *st, const int32_t *ma,
                           uint8_t commanded_mask);

/**
 * @brief 读取当前已确认在位位图（read8/1.7 index8的值）
 *
 * @param[in] *st 状态机，不可为空
 * @return uint8_t bit0~5=CH1~CH6在当前供电周期已确认在位
 */
uint8_t axk_power_plug_present_mask(const axk_power_plug_state_t *st);

#endif /* AXK_POWER_PLUG_H */
