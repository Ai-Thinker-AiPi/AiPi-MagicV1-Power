/**
 * @file    axk_power_current.h
 * @brief   电流测量：INA180A3 电压→电流换算、零漂校准、过采样遥测快照
 * @author  Ai-Thinker AiPi
 * @date    2026-12-14
 * @note    理论传递函数：Vout = Vsense × Gain + Voffset；Vsense = I × Rshunt。
 *          Rshunt=10 mΩ（±1%）、INA180A3 Gain=100 V/V、V+=+5 V；
 *          校准后 I(mA) = (Vout(mV) − Vzero(mV)) / (0.01 Ω × 100) × 1000。
 *          详细定点算法见 axk_power_math.c，Q16 防截断，硬件校准偏移由 ADC 层扣除。
 */

#ifndef AXK_POWER_CURRENT_H
#define AXK_POWER_CURRENT_H

#include "axk_board.h"
#include "axk_power_adc.h"

#ifndef AXK_POWER_BENCH_CALIBRATION
#define AXK_POWER_BENCH_CALIBRATION    0U    /**< 仅本板台架标定系数；通用发布默认0=只用规格书标称 */
#endif
#define AXK_CURRENT_CH_NUM             AXK_BOARD_CH_NUM   /**< 电流通道数 */
#define AXK_CURRENT_OVERSAMPLE_CNT     AXK_ADC_OVERSAMPLE_CNT /**< 每路批量采样次数 256（普通算术平均） */
#define AXK_CURRENT_CAL_CNT            AXK_ADC_OVERSAMPLE_CNT /**< 零漂校准批量次数 256 */
/** @brief 滑动平均窗口：每250ms一个快照，12个=标准功耗测试仪的3s平均窗口 */
#define AXK_CURRENT_AVG_WINDOW         12U
/** @brief 交错高速扫描：64轮×每路每次连续取8个有效样=512样/路；6路交错覆盖约116ms（算力/动态折中） */
#define AXK_CURRENT_SCAN_ROUNDS        64U
#define AXK_CURRENT_SCAN_GROUP         8U
#define AXK_CURRENT_SCAN_SAMPLES       (AXK_CURRENT_SCAN_ROUNDS * AXK_CURRENT_SCAN_GROUP)
/** @brief 零漂合理性上限（mV，INA 输出）：超过判定为带载/异常，拒绝写坏偏移 */
#define AXK_CURRENT_CAL_MAX_MV         50U
/** @brief 遥测快照陈旧阈值（ms）：超过认为采样任务失效 */
#define AXK_CURRENT_SNAPSHOT_STALE_MS  750U
/** @brief 外部 ADC 满轨标志在 overrange_mask 中的位 */
#define AXK_CURRENT_EXP_OVERRANGE_BIT  0x40U

/**
 * @brief 一次完整采样的结果（发布到 g_axk_telemetry 的是原子快照副本）
 */
typedef struct {
    uint16_t raw[AXK_CURRENT_CH_NUM];   /**< 256次普通平均的ADC校准码（四舍五入；去极值时按配置的保留样本数） */
    uint16_t mv[AXK_CURRENT_CH_NUM];    /**< INA180 输出端电压（mV，0.806 mV/LSB 分辨率） */
    int32_t  ma[AXK_CURRENT_CH_NUM];    /**< 按 Rshunt/Gain 换算的电流（mA），负值归零，仅供参考：饱和时须看 overrange_bit */
    uint16_t exp_raw;                   /**< 外部 ADC PA1（已除以分压前）的平均 ADC 码 */
    uint16_t exp_mv;                    /**< 外部 ADC 引脚电压（mV） */
    uint16_t exp_input_mv;              /**< 外部输入电压 = 引脚电压 × 2（mV），避免溢出/饱和 */
    uint8_t  overrange_mask;            /**< bit0~5=CH1~CH6 电流 ADC 正满轨，bit6=外部 ADC 满轨 */
    uint8_t  commanded_mask;            /**< 本快照六路完整扫描对应的命令掩码bit0~5（中途变更整帧作废） */
    uint16_t ma_avg[AXK_CURRENT_CH_NUM]; /**< 最近≤12个快照的3s滑动平均 mA（与标准功耗仪3s平均对齐；起始按已有样本平均） */
    uint16_t ma_max[AXK_CURRENT_CH_NUM]; /**< 同一12快照窗口内的最大值 mA */
    uint16_t ma_min[AXK_CURRENT_CH_NUM]; /**< 同一12快照窗口内的最小值 mA */
} axk_power_current_t;

/**
 * @brief 初始化电流测量：要求 ADC 与通道驱动已初始化，并完成一次零漂校准
 *
 * @return int32_t AXK_OK / AXK_ERR_STATE / AXK_ERR_TIMEOUT / AXK_ERR_RANGE / AXK_ERR_BUSY
 * @note  必须在调度器启动前、任何通道打开之前调用；内部持有通道校准锁并采用临时数组，
 *        失败不会破坏上一次有效偏移。
 */
int32_t axk_power_current_init(void);

/**
 * @brief 重新校准零漂（仅六路全关时；带锁且全成功才原子提交）
 *
 * @return int32_t AXK_OK / AXK_ERR_STATE / AXK_ERR_TIMEOUT / AXK_ERR_RANGE / AXK_ERR_BUSY
 * @note  校准期间其他任务对 axk_power_ch_set/set_mask 返回 AXK_ERR_BUSY；已发布遥测不受
 *        中途失败影响。本函数约52ms（6路×257次转换），仅允许在 pwr_status 上下文执行。
 */
int32_t axk_power_current_calibrate(void);

/**
 * @brief 读取全部六路电流与外部 ADC 电压（去极值约13 ms），并更新滑动平均
 *
 * @param[out] *out     读取结果，不可为空
 * @return     int32_t   操作状态
 *              - AXK_OK: 读取成功（含 overrange_mask 标志；满轨读数不用于过流换算）
 *              - AXK_ERR_PARAM: 指针为空
 *              - AXK_ERR_STATE: 未校准 / 驱动未就绪
 *              - AXK_ERR_TIMEOUT: 任一 ADC 转换超时
 * @note  只允许 pwr_status 任务独占调用（ADC1 单所有者）。前六路完成后才短暂开 PB0
 *        采外部 ADC，建立时间用向上取整的 tick 延时；最后一次关闸始终执行。
 *        每路批量256次普通平均（Q16），得到动态快照 ma；同时把有效
 *        快照mA压入每路12点环形缓冲，ma_avg=最近3s窗口算术平均（对应标准功耗仪3s平均，
 *        不改变快照动态 ma）。饱和样本不计入滑动平均且保留上一有效均值。
 */
int32_t axk_power_current_read_all(axk_power_current_t *out);

/**
 * @brief 读取某一路零漂电压（由 Q16 零漂码反算，仅显示/诊断用）
 *
 * @param[in]  ch       通道下标 0~5
 * @param[out] *mv      零漂电压（mV），不可为空
 * @return     int32_t  AXK_OK / AXK_ERR_PARAM / AXK_ERR_RANGE / AXK_ERR_STATE
 */
int32_t axk_power_current_get_offset(uint8_t ch, uint16_t *mv);

/**
 * @brief 把一次成功采样原子发布为遥测快照
 *
 * @param[in] *sample  已完整填充的采样结果，不可为空
 * @return     void
 * @note  写端在临界区内复制 56 B 结构并递增计数、记录时间戳；总线任务只能经由
 *        axk_power_current_get_snapshot() 读取，禁止直接读 g_axk_telemetry。
 */
void axk_power_current_publish(const axk_power_current_t *sample);

/**
 * @brief 获取一致且新鲜的遥测快照副本
 *
 * @param[out] *out      快照副本，不可为空
 * @param[out] *age_ms   可空；距最新发布的毫秒数
 * @return     int32_t   AXK_OK=有效；AXK_ERR_PARAM；AXK_ERR_STATE=尚未采样；
 *                       AXK_ERR_TIMEOUT=快照陈旧（采样任务停摆）
 */
int32_t axk_power_current_get_snapshot(axk_power_current_t *out, uint32_t *age_ms);

/**
 * @brief 查询零漂校准是否已有效完成
 *
 * @return uint8_t 1=已校准，0=未校准
 */
uint8_t axk_power_current_is_calibrated(void);

/**
 * @brief 请求执行一次零漂校准（任意任务上下文可调用，只置位不采样）
 *
 * @return void
 */
void axk_power_current_cal_request(void);

/**
 * @brief 取走并清除校准请求（原子）
 *
 * @return uint8_t 1=有待执行请求，0=无
 */
uint8_t axk_power_current_cal_take(void);

/* SWD 调试观察用快照；运行时代码（DDCP/CLI）必须用 get_snapshot 读取 */
extern axk_power_current_t g_axk_telemetry;
extern volatile uint32_t   g_axk_telemetry_cnt;

#endif /* AXK_POWER_CURRENT_H */
