/**
 * @file    axk_power_plug.h
 * @brief   Power 六路电流变化推断负载在位状态机（纯整数、无硬件/RTOS依赖，可宿主单测）
 * @author  Ai-Thinker AiPi
 * @date    2026-12-23
 * @note    v0.2.16 起边沿判定改为“电流变化量 + 短窗确认”，不再用 7mA/5mA 绝对门限：
 *          - 每路维护缓慢跟踪的参考基线（mA，Q8 定点），当前快照相对基线的带符号变化量
 *            ΔI 达到 AXK_PLUG_DELTA_MA 才有资格成为插入/拔出候选；
 *          - 候选须连续 AXK_PLUG_CONFIRM_CNT 个完整快照同向复现才确认；当前 250ms 快照
 *            节拍下为 2×250ms≈0.5s，不必等满 1s；单次尖峰/噪声不生成事件；
 *          - 插入（ABSENT→PRESENT）：ΔI ≥ +DELTA。拔出（PRESENT→ABSENT）：ΔI ≤ -DELTA
 *            且当前读数已回落到空载底噪带（≤AXK_PLUG_IDLE_MA），避免把负载自身电流起伏
 *            当成拔出（例如呼吸灯从亮变暗并不等于拔掉）。
 *          - 绝对电流只用于 ON 初始化时区分“有载基线/空载基线”（基线≥DELTA 算有载），
 *            不用于边沿判定；初始化分档不产生事件。
 *          - 低于 DELTA 的电流变化与噪声不可区分，不在保证范围内；阈值需用实测负载
 *            噪声/最小插件电流标定（定义在此处以便统一调整）。
 *
 *          read8 输出“当前已确认在位”：仅当通道命令ON且完成初始化稳定性判定后为1。
 *          tools/call/自动上电改变命令不产生事件，ON后静默建立基线；之后已确认状态
 *          发生稳定转变才返回事件位。OFF时电流不可观测，read8清0且不当作拔出。
 */
#ifndef AXK_POWER_PLUG_H
#define AXK_POWER_PLUG_H

#include <stdint.h>

#define AXK_POWER_PLUG_CH_NUM       6U      /**< CH1~CH6 */
#define AXK_PLUG_DELTA_MA           3       /**< 显著电流变化门限：|ΔI|≥3mA 才成为候选（可标定） */
#define AXK_PLUG_CONFIRM_CNT        2U      /**< 候选须连续2个完整快照同向确认（250ms×2≈0.5s） */
#define AXK_PLUG_IDLE_MA            2       /**< 空载底噪带：≤2mA 才允许确认拔出（负载自身电流下降不当作拔出） */
#define AXK_PLUG_BASE_SHIFT         3U      /**< 参考基线慢跟踪EMA：1/8 增益，只抑制缓漂，不追单步 */
#define AXK_PLUG_INIT_STABLE_MA     AXK_PLUG_DELTA_MA /**< INIT两次静默采样差≥此值则重新取基准 */

/** @brief 单通道状态（供调试/单测观察，不直接映射线上协议） */
#define AXK_POWER_PLUG_ST_OFF       0U      /**< 命令OFF：电流不可观测，read8=0 */
#define AXK_POWER_PLUG_ST_INIT      1U      /**< 命令ON后的初始化：静默建立参考基线，不产生事件 */
#define AXK_POWER_PLUG_ST_ABSENT    2U      /**< 已确认无载：之后相对基线稳定上升≥DELTA 才报接入 */
#define AXK_POWER_PLUG_ST_PRESENT   3U      /**< 已确认在位：之后相对基线稳定下降≥DELTA且落回底噪才报拔出 */

/**
 * @brief 六路插拔检测状态（调用方负责临界区/互斥；零初始化+首次poll可自动识别boot-on）
 * @note base_q4用uint16 Q4定点（1LSB=1/16mA，满量程4095.9mA，高于本板约3.3A ADC满轨），
 *       只增7B；pending用int8符号编码方向/计数，省掉原confirm+dir两组数组以守住RAM预算：
 *       INIT中 pending=0无样本、1=已有首拍；初始化后 pending>0=插入候选连续计数，
 *       pending<0=拔出候选连续计数；等待确认期间冻结基线。
 */
typedef struct {
    uint16_t base_q4[AXK_POWER_PLUG_CH_NUM]; /**< 每路参考基线，Q4定点mA */
    uint8_t mode[AXK_POWER_PLUG_CH_NUM];     /**< AXK_POWER_PLUG_ST_* */
    int8_t pending[AXK_POWER_PLUG_CH_NUM];   /**< 候选方向/计数；INIT：0无样本/1已有首拍；0=无候选 */
    uint8_t present_mask;                    /**< 已确认在位位图 bit0~5；直接对应read8 */
} axk_power_plug_state_t;

/**
 * @brief 应用一次成功的命令掩码变化：OFF镜像清read8，ON进入初始化（静默），不返回事件
 *
 * @param[in,out] *st       状态机，不可为空
 * @param[in]     before    写入前命令掩码（bit0~5）
 * @param[in]     after     写入后命令掩码（bit0~5）
 * @return void
 * @note 只处理changed位；同值重写不改状态。失败/非法命令不应调用此函数。
 *       变化位同时清空参考基线/候选计数/pending方向，旧供电周期的基线和候选不带入新周期。
 */
void axk_power_plug_apply_mask(axk_power_plug_state_t *st, uint8_t before, uint8_t after);

/**
 * @brief 用一次成功电流快照推进状态机，返回需上报的在位变化位图
 *
 * @param[in,out] *st            状态机，不可为空
 * @param[in]     *ma            六路电流mA，不可为空（内部钳位到0..4095mA）
 * @param[in]     commanded_mask 本快照对应命令掩码（bit0~5）
 * @return uint8_t 事件位图：bit=1表示该通道发生事件（值由present_mask当前位决定）；
 *                 仅初始化完成后（ABSENT<->PRESENT）的变化会置位。
 * @note  INIT连续2拍且差<DELTA才静默提交平均基线；基线≥DELTA则初始为PRESENT(read8=1)，
 *        否则ABSENT，均不产生事件。
 *        初始化后：ABSENT相对基线上升≥+DELTA连续CONFIRM_CNT拍→PRESENT并报value=1；
 *        PRESENT相对基线下降≥DELTA、当前≤IDLE且连续CONFIRM_CNT拍→ABSENT并报value=0。
 *        无候选等待时基线以1/8 EMA缓慢跟踪电流漂移；等待确认期间冻结；
 *        确认瞬间基线跳到新电流电平。单次尖峰/反向一拍清候选，不产生事件。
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
