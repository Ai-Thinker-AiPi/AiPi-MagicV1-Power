/**
 * @file    main.c
 * @brief   AiPi-MagicV1 Power 板主程序：六路负载开关、模拟量采样、DDCP 总线分帧
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 * @note    日志口 USART1（PA9，115200）；插件总线 USART2（PA2/PA3，115200），
 *          总线分帧已就绪，DDCP 协议层待外部子模块接入
 */

#include <stdio.h>

#include "debug.h"
#include "FreeRTOS.h"
#include "task.h"

#include "axk_board.h"
#include "axk_console.h"
#include "axk_ddcp_line.h"
#include "axk_power_adc.h"
#include "axk_power_ch.h"

#define AXK_TASK_STATUS_PRIO    3U      /**< 状态任务优先级 */
#define AXK_TASK_STATUS_STACK   256U    /**< 状态任务栈（字） */
#define AXK_TASK_BUS_PRIO       4U      /**< 总线任务优先级 */
#define AXK_TASK_BUS_STACK      192U    /**< 总线任务栈（字） */
#define AXK_TASK_BUS_POLL_MS    2U      /**< 总线轮询周期（ms），1 tick @500Hz */
#define AXK_STATUS_PERIOD_MS    1000U   /**< 状态上报周期（ms） */

/**
 * @brief 状态任务：每秒采样一次并打印到日志口
 *
 * @param[in] *param    未使用
 * @return    void
 * @note  1 mV 采样电压 = 1 mA 负载电流（10 mΩ 分流 + INA180A3 增益 100）
 */
static void axk_task_status(void *param)
{
    axk_adc_sample_t sample;
    uint8_t          idx;

    (void)param;

    for (;;) {
        if (axk_power_adc_sample(&sample) == AXK_OK) {
            printf("[PWR] mask=0x%02X flg=%d drop=%u | ",
                   (unsigned)axk_power_ch_get_mask(),
                   (int)axk_power_ch_get_fault(),
                   (unsigned)axk_ddcp_line_drop_count());
            for (idx = 0U; idx < AXK_BOARD_CH_NUM; idx++) {
                printf("CH%u=%4umA ", (unsigned)(idx + 1U), (unsigned)sample.mv[idx]);
            }
            printf("| EXP=%4umV x2=%5umV\r\n",
                   (unsigned)sample.mv[AXK_BOARD_ADC_EXP_IDX],
                   (unsigned)(sample.mv[AXK_BOARD_ADC_EXP_IDX] * AXK_BOARD_EXP_ADC_DIV));
        } else {
            printf("[PWR] adc sample failed\r\n");
        }

        vTaskDelay(pdMS_TO_TICKS(AXK_STATUS_PERIOD_MS));
    }
}

/**
 * @brief 总线任务：周期轮询分帧层，交付整行给已注册的处理器
 *
 * @param[in] *param    未使用
 * @return    void
 * @note  轮询周期 2 ms，分帧层据此判定 5 ms 半行超时（3 次轮询 ≈ 6 ms）
 */
static void axk_task_bus(void *param)
{
    (void)param;

    for (;;) {
        axk_ddcp_line_poll();
        vTaskDelay(pdMS_TO_TICKS(AXK_TASK_BUS_POLL_MS));
    }
}

/**
 * @brief 打印启动信息
 *
 * @return void
 */
static void axk_print_banner(void)
{
    printf("\r\n=== AiPi-MagicV1 Power ===\r\n");
    printf("SYSCLK : %u Hz\r\n", (unsigned)SystemCoreClock);
    printf("CHIPID : %08x\r\n", (unsigned)DBGMCU_GetCHIPID());
    printf("Kernel : FreeRTOS %s\r\n", tskKERNEL_VERSION_NUMBER);
    printf("Bus    : USART2 115200 (DDCP framing), Log: USART1 115200\r\n");
    printf("Channel: CH1..CH6 = PB7/PB4/PB3/PA10/PA15/PA12 (1=pull-in)\r\n");
}

/**
 * @brief 主入口
 *
 * @return int 不会返回
 * @note  启动顺序：时钟 → 日志 → 板级外设 → 任务 → 调度器
 */
int main(void)
{
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_1);
    SystemCoreClockUpdate();
    Delay_Init();
    USART_Printf_Init(115200);

    axk_print_banner();

    if (axk_power_ch_init() != AXK_OK) {
        printf("[BOOT] power ch init failed\r\n");
    }
    if (axk_power_adc_init() != AXK_OK) {
        printf("[BOOT] adc init failed\r\n");
    }
    if (axk_ddcp_line_init() != AXK_OK) {
        printf("[BOOT] bus init failed\r\n");
    }
    if (axk_console_init() != AXK_OK) {
        printf("[BOOT] console init failed\r\n");
    }

    if (xTaskCreate(axk_task_status, "pwr_status", AXK_TASK_STATUS_STACK, NULL,
                    AXK_TASK_STATUS_PRIO, NULL) != pdPASS) {
        printf("[BOOT] create status task failed\r\n");
    }
    if (xTaskCreate(axk_task_bus, "pwr_bus", AXK_TASK_BUS_STACK, NULL,
                    AXK_TASK_BUS_PRIO, NULL) != pdPASS) {
        printf("[BOOT] create bus task failed\r\n");
    }

    vTaskStartScheduler();

    for (;;) {
        /* 调度器启动失败才会走到这里 */
    }
}
