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
#include "axk_power_ddcp.h"
#include "ch32v20x_iwdg.h"

#define AXK_TASK_STATUS_PRIO    3U      /**< 状态任务优先级 */
#define AXK_TASK_STATUS_STACK   320U    /**< 状态任务栈（字）；实测用 186 字 */
#define AXK_TASK_BUS_PRIO       4U      /**< 总线任务优先级 */
#define AXK_TASK_BUS_STACK      512U    /**< 总线任务栈（字）；DDCP tools/list 路径实测会超出 256 字 */
#define AXK_TASK_BUS_POLL_MS    5U      /**< 总线轮询周期（ms），1 tick @200Hz；DDCP 100 ms 预算下余量充足 */
/** @brief 1 = 空闲时进 WFI 省电；0 = 保持常开跑（对比测量用） */
#define AXK_LOW_POWER          1U
#define AXK_PLUG_SELFTEST      0U      /**< 1 = 插拔自测（上台架验证用，量产必须 0） */
#define AXK_STATUS_PERIOD_MS    250U    /**< 状态上报周期（ms），联调期 4 Hz；单行约 47 B，115200 下约占 1.6% 带宽 */

axk_power_current_t g_axk_telemetry;      /**< 最近一次采样（供 SWD 观察） */
volatile uint32_t   g_axk_telemetry_cnt;  /**< 采样计数，SWD 观察心跳用 */
static TaskHandle_t s_axk_bus_task;            /**< 总线任务句柄（查栈水位用） */
static uint32_t     s_axk_status_cnt;            /**< 状态任务循环计数（每 30 s 打水位） */
#define AXK_WD_BUS          0x01U   /**< 总线任务存活位 */
#define AXK_WD_STATUS       0x02U   /**< 状态任务存活位 */
#define AXK_READ_FAIL_MAX   8U      /**< 连续采样失败上限：超过则停止喂狗，交给复位 */

static volatile uint8_t s_axk_wd_mask;            /**< 本轮各任务存活位 */
static uint8_t      s_axk_read_fail;              /**< 连续采样失败次数 */
static uint32_t     s_axk_ddcp_req;              /**< DDCP 已处理请求数（状态行显示） */
static uint32_t     s_axk_ddcp_err;              /**< DDCP 坏行/失败数 */
static uint8_t      s_axk_ddcp_ready;            /**< DDCP 是否已完成初始化握手 */

/**
 * @brief 状态任务：每 250 ms 读取一次六路电流与外部 ADC 并打印
 *
 * @param[in] *param    未使用
 * @return    void
 * @note  电流已扣零漂，1 mV = 1 mA
 */
static void axk_task_status(void *param)
{
    axk_power_current_t cur;
    char                axk_drop_suffix[16];

    (void)param;

    for (;;) {
        /* 丢弃计数非 0 才追加，正常运行时这一行更短 */
        if (axk_ddcp_line_drop_count() != 0UL) {
            (void)snprintf(axk_drop_suffix, sizeof(axk_drop_suffix), " x=%u",
                           (unsigned)axk_ddcp_line_drop_count());
        } else {
            axk_drop_suffix[0] = '\0';
        }
        axk_power_ddcp_get_stats(&s_axk_ddcp_req, &s_axk_ddcp_err, &s_axk_ddcp_ready);
        axk_power_ddcp_dump_trace();        /* 联调：打印最近一收一发 */
        if (axk_power_current_cal_take() != 0U) {
            (void)axk_power_current_calibrate();     /* ADC 单所有者：校准只在状态任务执行 */
        }
        if (axk_power_current_read_all(&cur) == AXK_OK) {
            s_axk_read_fail = 0U;
            g_axk_telemetry = cur;
            g_axk_telemetry_cnt++;
            axk_power_ddcp_poll_plugs(cur.ma);      /* >7 mA 判为有设备接入，挂起事件 */
#if (AXK_PLUG_SELFTEST != 0U)
        /* 临时自测：第 4 拍开 CH1、第 12 拍关 CH1，用来验证插拔事件链路 */
        if (s_axk_status_cnt == 4U) {
            (void)axk_power_ch_set(0U, 1U);
        } else if (s_axk_status_cnt == 12U) {
            (void)axk_power_ch_set(0U, 0U);
        }
#endif

            /* 紧凑格式（字段含义见启动横幅的日志图例），一行约 50 字节 */
            printf("[PWR] m=%02X f=%u I=%d,%d,%d,%d,%d,%d e=%u/%u d=%u/%u/%u r=%u%s\r\n",
                   (unsigned)axk_power_ch_get_mask(),
                   (int)axk_power_ch_get_fault(),
                   (int)cur.ma[0], (int)cur.ma[1], (int)cur.ma[2],
                   (int)cur.ma[3], (int)cur.ma[4], (int)cur.ma[5],
                   (unsigned)cur.exp_mv, (unsigned)cur.exp_input_mv,
                   (unsigned)s_axk_ddcp_req, (unsigned)s_axk_ddcp_err, (unsigned)s_axk_ddcp_ready,
                   (unsigned)axk_ddcp_line_rx_bytes(),
                   axk_drop_suffix);
        } else {
            if (s_axk_read_fail < 0xFFU) {
                s_axk_read_fail++;
            }
            printf("[PWR] read failed\r\n");
        }

        /* 双任务存活位：任一任务卡死都不再喂狗，交给 IWDG 复位
         * （否则"日志照刷、控制失灵"这种半死状态永远自愈不了） */
        s_axk_wd_mask |= AXK_WD_STATUS;
        if (s_axk_wd_mask == (AXK_WD_BUS | AXK_WD_STATUS)) {
            s_axk_wd_mask = 0U;
            if (s_axk_read_fail < AXK_READ_FAIL_MAX) {
                IWDG_ReloadCounter();
            }
        }
        s_axk_status_cnt++;
        if ((s_axk_status_cnt % 40U) == 0U) {        /* 40 × 250 ms = 10 s 打一次水位 */
            printf("[STK] status=%u bus=%u heap=%u words\r\n",
                   (unsigned)uxTaskGetStackHighWaterMark(NULL),
                   (unsigned)uxTaskGetStackHighWaterMark(s_axk_bus_task),
                   (unsigned)xPortGetFreeHeapSize());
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
        s_axk_wd_mask |= AXK_WD_BUS;            /* 总线任务心跳 */
        axk_ddcp_line_poll();
        axk_power_ddcp_service();               /* 有挂起的事件就发一条 */
        vTaskDelay(pdMS_TO_TICKS(AXK_TASK_BUS_POLL_MS));
    }
}

/**
 * @brief 空闲钩子：没有任务可跑时让 CPU 进 WFI
 *
 * @return void
 * @note  SysTick（200 Hz）或 USART2 空闲中断会把 CPU 唤醒；
 *        这是"不降频"前提下最省事的一档省电，AXK_LOW_POWER=0 可回到常开跑
 */
void vApplicationIdleHook(void)
{
#if (AXK_LOW_POWER != 0U)
    __asm volatile("wfi");                  /* 等下一个中断；最坏 5 ms 醒一次 */
#endif
}

/**
 * @brief 栈溢出钩子：打印任务名后复位（避免带着被踩坏的堆继续跑）
 *
 * @param[in] xTask        溢出任务句柄
 * @param[in] *pcTaskName  任务名，可能为空
 * @return    void
 * @note  configCHECK_FOR_STACK_OVERFLOW = 2 时由内核在任务切换处调用
 */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;

    printf("[FATAL] stack overflow: %s\r\n", (pcTaskName != NULL) ? pcTaskName : "?");

    taskDISABLE_INTERRUPTS();
    NVIC_SystemReset();

    for (;;) {
    }
}

/**
 * @brief 堆分配失败钩子：打印后复位（任务/队列建不起来时不半残运行）
 *
 * @return void
 * @note  configUSE_MALLOC_FAILED_HOOK = 1 时由内核调用
 */
void vApplicationMallocFailedHook(void)
{
    printf("[FATAL] malloc failed\r\n");

    taskDISABLE_INTERRUPTS();
    NVIC_SystemReset();

    for (;;) {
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
           (axk_clock_get_src() == AXK_CLOCK_SRC_HSE) ? "HSE 8MHz x15" : "HSI 8MHz x15");
    printf("CHIPID : %08x\r\n", (unsigned)DBGMCU_GetCHIPID());
    printf("Kernel : FreeRTOS %s\r\n", tskKERNEL_VERSION_NUMBER);
    printf("Bus    : USART2 115200 (DDCP framing), Log: USART1 115200 (TX only)\r\n");
    printf("Channel: CH1..CH6 = PB7/PB4/PB3/PA10/PA15/PA12 (1=pull-in)\r\n");
    printf("Log    : [PWR] m=mask f=flg I=CH1..6 mA e=exp/input mV d=ddcp req/err/init r=rx bytes\r\n");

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

    /* 时钟：优先外置 8 MHz 晶振 x15 = 120 MHz，未起振则回落 HSI x15 */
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
    /* DDCP 接管插件总线：JSON 行走协议，其余行走台架命令台（过渡期并存） */
    if (axk_power_ddcp_init() != AXK_OK) {
        printf("[BOOT] ddcp init failed\r\n");
    }

    axk_print_banner();

    if (xTaskCreate(axk_task_status, "pwr_status", AXK_TASK_STATUS_STACK, NULL,
                    AXK_TASK_STATUS_PRIO, NULL) != pdPASS) {
        printf("[BOOT] FATAL: status task\r\n");
        NVIC_SystemReset();                 /* 任务建不起来就别半残运行 */
    }
    if (xTaskCreate(axk_task_bus, "pwr_bus", AXK_TASK_BUS_STACK, NULL,
                    AXK_TASK_BUS_PRIO, &s_axk_bus_task) != pdPASS) {
        printf("[BOOT] FATAL: bus task\r\n");
        NVIC_SystemReset();
    }

    /* 看门狗：LSI 40 kHz / 64 分频 × 1250 = 2 s，状态任务每秒喂一次；
     * 任何任务饿死/挂死都会在 2 s 内被复位恢复 */
    IWDG_WriteAccessCmd(IWDG_WriteAccess_Enable);
    IWDG_SetPrescaler(IWDG_Prescaler_64);
    IWDG_SetReload(1250);
    IWDG_ReloadCounter();
    IWDG_Enable();

    vTaskStartScheduler();

    for (;;) {
        /* 调度器启动失败才会走到这里 */
    }
}
