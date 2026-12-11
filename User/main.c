/**
 * @file    main.c
 * @brief   AiPi-MagicV1 Power 板主程序：电源控制、电流读取、DDCP 总线分帧
 * @author  Ai-Thinker AiPi
 * @date    2026-12-11
 * @note    日志口 USART1（PA9）只输出，不接收；插件总线 USART2（PA2/PA3）115200
 */

#include <stdio.h>

#include "debug.h"
#include "FreeRTOS.h"
#include "task.h"

#include "axk_board.h"
#include "axk_clock.h"
#include "axk_console.h"
#include "axk_ddcp_line.h"
#include "axk_power_adc.h"
#include "axk_power_ch.h"
#include "axk_power_current.h"

#define AXK_TASK_STATUS_PRIO    3U      /**< 状态任务优先级 */
#define AXK_TASK_STATUS_STACK   384U    /**< 状态任务栈（字） */
#define AXK_TASK_BUS_PRIO       4U      /**< 总线任务优先级 */
#define AXK_TASK_BUS_STACK      256U    /**< 总线任务栈（字） */
#define AXK_TASK_BUS_POLL_MS    2U      /**< 总线轮询周期（ms），1 tick @500Hz */
#define AXK_STATUS_PERIOD_MS    1000U   /**< 状态上报周期（ms） */

axk_power_current_t g_axk_telemetry;      /**< 最近一次采样（供 SWD 观察） */
volatile uint32_t   g_axk_telemetry_cnt;  /**< 采样计数，SWD 观察心跳用 */

/**
 * @brief 状态任务：每秒读取一次六路电流与外部 ADC 并打印
 *
 * @param[in] *param    未使用
 * @return    void
 * @note  电流已扣零漂，1 mV = 1 mA
 */
static void axk_task_status(void *param)
{
    axk_power_current_t cur;
    uint8_t             idx;

    (void)param;

    for (;;) {
        if (axk_power_current_read_all(&cur) == AXK_OK) {
            g_axk_telemetry = cur;
            g_axk_telemetry_cnt++;
            printf("[PWR] mask=0x%02X flg=%d drop=%u | ",
                   (unsigned)axk_power_ch_get_mask(),
                   (int)axk_power_ch_get_fault(),
                   (unsigned)axk_ddcp_line_drop_count());
            for (idx = 0U; idx < AXK_CURRENT_CH_NUM; idx++) {
                printf("CH%u=%5dmA ", (unsigned)(idx + 1U), (int)cur.ma[idx]);
            }
            printf("| EXP=%4umV in=%5umV\r\n",
                   (unsigned)cur.exp_mv, (unsigned)cur.exp_input_mv);
        } else {
            printf("[PWR] current read failed\r\n");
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
 * @brief 打印启动信息与零漂校准结果
 *
 * @return void
 */
static void axk_print_banner(void)
{
    uint16_t offset = 0U;
    uint8_t  ch;

    printf("\r\n=== AiPi-MagicV1 Power ===\r\n");
    printf("SYSCLK : %u Hz (%s)\r\n", (unsigned)SystemCoreClock,
           (axk_clock_get_src() == AXK_CLOCK_SRC_HSE) ? "HSE 8MHz x18" : "HSI 8MHz x18");
    printf("CHIPID : %08x\r\n", (unsigned)DBGMCU_GetCHIPID());
    printf("Kernel : FreeRTOS %s\r\n", tskKERNEL_VERSION_NUMBER);
    printf("Bus    : USART2 115200 (DDCP framing), Log: USART1 115200 (TX only)\r\n");
    printf("Channel: CH1..CH6 = PB7/PB4/PB3/PA10/PA15/PA12 (1=pull-in)\r\n");

    printf("Offset :");
    for (ch = 0U; ch < AXK_CURRENT_CH_NUM; ch++) {
        if (axk_power_current_get_offset(ch, &offset) == AXK_OK) {
            printf(" CH%u=%umV", (unsigned)(ch + 1U), (unsigned)offset);
        }
    }
    printf("\r\n");
}

/**
 * @brief 主入口
 *
 * @return int 不会返回
 * @note  启动顺序：时钟 → 日志 → 开关全关 → ADC → 零漂校准 → 总线 → 任务
 */
int main(void)
{
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_1);
    SystemCoreClockUpdate();
    Delay_Init();

    /* 时钟：优先外置 8 MHz 晶振 x18 = 144 MHz，未起振则回落 HSI x18 */
    (void)axk_clock_init();
    SystemCoreClockUpdate();
    Delay_Init();

    USART_Printf_Init(115200);

    if (axk_power_ch_init() != AXK_OK) {
        printf("[BOOT] power ch init failed\r\n");
    }
    if (axk_power_adc_init() != AXK_OK) {
        printf("[BOOT] adc init failed\r\n");
    }
    /* 校准必须在六路全关时进行：显式再关一次，避免后续改动漏掉 */
    (void)axk_power_ch_all_off();
    if (axk_power_current_init() != AXK_OK) {
        printf("[BOOT] current calib failed\r\n");
    }
    if (axk_ddcp_line_init() != AXK_OK) {
        printf("[BOOT] bus init failed\r\n");
    }
    if (axk_console_init() != AXK_OK) {
        printf("[BOOT] console init failed\r\n");
    }

    axk_print_banner();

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
