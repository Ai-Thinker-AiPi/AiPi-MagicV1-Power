/**
 * @file    main.c
 * @brief   AiPi-MagicV1 Power 板主程序：六路电源、INA180 电流测量、DDCP 插件
 * @author  Ai-Thinker AiPi
 * @date    2026-12-14
 * @note    日志口 USART1(PA9) 只输出；插件总线 USART2(PA2/PA3) 115200 8N1。
 *          pwr_status 独占 ADC1、负责采样/校准/发布/喂狗；pwr_bus 独占 DDCP 插件与 TX 队列。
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

#define AXK_TASK_STATUS_PRIO    3U      /**< 状态/采样任务优先级 */
#define AXK_TASK_STATUS_STACK   320U    /**< 状态任务栈（字）；最坏路径见评审/实测水位 */
#define AXK_TASK_BUS_PRIO       4U      /**< 总线任务优先级，高于采样任务 */
#define AXK_TASK_BUS_STACK      512U    /**< 总线任务栈（字）；DDCP tools/list 解析+应答路径实测超256字 */
#define AXK_TASK_BUS_POLL_MS    5U      /**< 总线轮询周期（ms），200 Hz 下正好 1 tick */
/** @brief 1=空闲时进 WFI 省电；0=保持常开跑（对比测量用） */
#define AXK_LOW_POWER           1U
#define AXK_PLUG_SELFTEST       0U      /**< 1=插拔自检（上台架用，量产必须 0） */
#define AXK_STATUS_PERIOD_MS    250U    /**< 采样/状态周期（ms），4 Hz */
#define AXK_WD_BUS              0x01U   /**< 总线任务存活位 */
#define AXK_WD_STATUS           0x02U   /**< 状态任务存活位 */
#define AXK_READ_FAIL_MAX       8U      /**< 连续采样失败上限：达到后停止喂狗，交给 IWDG 复位 */

static TaskHandle_t s_axk_bus_task;             /**< 总线任务句柄（查栈水位用） */
static uint32_t     s_axk_status_cnt;            /**< 状态任务循环计数 */
static volatile uint8_t s_axk_wd_mask;           /**< 本轮各任务存活位（临界区更新） */
static uint8_t      s_axk_read_fail;             /**< 连续采样失败次数 */
static uint32_t     s_axk_ddcp_req;              /**< DDCP 已处理请求数（状态行显示） */
static uint32_t     s_axk_ddcp_err;              /**< DDCP 坏行/失败数 */
static uint8_t      s_axk_ddcp_ready;            /**< DDCP 是否已完成初始化握手 */

/**
 * @brief 记录一个任务存活位；两任务都到时原子取走并返回 1
 *
 * @param[in] bit AXK_WD_BUS 或 AXK_WD_STATUS
 * @return uint8_t 1=两任务本轮都已到齐（本次已清零位图），0=还缺另一个任务
 * @note  原实现 |= 在任务间无保护，可被抢占丢失位。这里用 taskENTER_CRITICAL 包住
 *        读改写；只返回“到齐”事件，喂狗本身在状态任务里执行。
 */
static uint8_t axk_wd_signal(uint8_t bit)
{
    uint8_t both = 0U;

    taskENTER_CRITICAL();
    s_axk_wd_mask |= bit;
    if (s_axk_wd_mask == (uint8_t)(AXK_WD_BUS | AXK_WD_STATUS)) {
        s_axk_wd_mask = 0U;
        both = 1U;
    }
    taskEXIT_CRITICAL();

    return both;
}

/**
 * @brief 状态任务：周期过采样、发布遥测、校准、状态日志、看门狗、栈水位
 *
 * @param[in] param 未使用
 * @return    void（不返回）
 * @note  唯一允许调用 axk_power_current_calibrate/read_all/publish 的任务；定时用
 *        vTaskDelayUntil 保持 250 ms 起点周期，不再把采样耗时累加进周期。
 */
static void axk_task_status(void *param)
{
    axk_power_current_t cur;
    char                drop_suffix[16];
    TickType_t          last_wake;
    int32_t             rc;

    (void)param;
    last_wake = xTaskGetTickCount();

    for (;;) {
        if (axk_ddcp_line_drop_count() != 0UL) {
            (void)snprintf(drop_suffix, sizeof(drop_suffix), " x=%u",
                           (unsigned)axk_ddcp_line_drop_count());
        } else {
            drop_suffix[0] = '\0';
        }
        axk_power_ddcp_get_stats(&s_axk_ddcp_req, &s_axk_ddcp_err, &s_axk_ddcp_ready);
        axk_power_ddcp_dump_trace();

        if (axk_power_current_cal_take() != 0U) {
            rc = axk_power_current_calibrate();
            if (rc == AXK_OK) {
                printf("[CAL] zero OK\r\n");
            } else {
                printf("[CAL] failed rc=%d (old offsets kept)\r\n", (int)rc);
            }
        }
        rc = axk_power_current_read_all(&cur);
        if (rc == AXK_OK) {
            s_axk_read_fail = 0U;
            axk_power_current_publish(&cur);         /* 临界区发布，读者拿一致副本 */
            axk_power_ddcp_poll_plugs(cur.ma, cur.commanded_mask);
#if (AXK_PLUG_SELFTEST != 0U)
            if (s_axk_status_cnt == 4U) {
                (void)axk_power_ch_set(0U, 1U);
            } else if (s_axk_status_cnt == 12U) {
                (void)axk_power_ch_set(0U, 0U);
            }
#endif
            printf("[PWR] m=%02X f=%d I=%d,%d,%d,%d,%d,%d A=%u,%u,%u,%u,%u,%u e=%u/%u o=%02X d=%u/%u/%u r=%u%s\r\n",
                   (unsigned)axk_power_ch_get_commanded_mask(),
                   (int)axk_power_ch_get_fault(),
                   (int)cur.ma[0], (int)cur.ma[1], (int)cur.ma[2],
                   (int)cur.ma[3], (int)cur.ma[4], (int)cur.ma[5],
                   (unsigned)cur.ma_avg[0], (unsigned)cur.ma_avg[1], (unsigned)cur.ma_avg[2],
                   (unsigned)cur.ma_avg[3], (unsigned)cur.ma_avg[4], (unsigned)cur.ma_avg[5],
                   (unsigned)cur.exp_mv, (unsigned)cur.exp_input_mv,
                   (unsigned)cur.overrange_mask,
                   (unsigned)s_axk_ddcp_req, (unsigned)s_axk_ddcp_err, (unsigned)s_axk_ddcp_ready,
                   (unsigned)axk_ddcp_line_rx_bytes(), drop_suffix);
        } else if (rc == AXK_ERR_BUSY) {
            /* 扫描窗口内命令态变化：本帧作废，不写快照、不清故障；下周期重测。 */
            printf("[PWR] scan discarded: channel mask changed mid-window\r\n");
        } else {
            if (s_axk_read_fail < 0xFFU) {
                s_axk_read_fail++;
            }
            printf("[PWR] read failed rc=%d n=%u\r\n", (int)rc, (unsigned)s_axk_read_fail);
        }

        /* 只有两个任务本轮都到齐、且 ADC 未连续失败到上限，才喂狗；否则 2 s 后硬件复位 */
        if ((axk_wd_signal(AXK_WD_STATUS) != 0U) && (s_axk_read_fail < AXK_READ_FAIL_MAX)) {
            IWDG_ReloadCounter();
        }

        s_axk_status_cnt++;
        if ((s_axk_status_cnt % 40U) == 0U) {        /* 每 40×250 ms=10 s 打一次 */
            printf("[STK] status=%u bus=%u heap=%u min=%u bytes\r\n",
                   (unsigned)uxTaskGetStackHighWaterMark(NULL),
                   (unsigned)uxTaskGetStackHighWaterMark(s_axk_bus_task),
                   (unsigned)xPortGetFreeHeapSize(),
                   (unsigned)xPortGetMinimumEverFreeHeapSize());
        }

        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(AXK_STATUS_PERIOD_MS));
    }
}

/**
 * @brief 总线任务：轮询分帧层、交付整行、发送挂起事件
 *
 * @param[in] param 未使用
 * @return    void（不返回）
 * @note  优先级 4 独占 DDCP 插件/事件发送；每 5 ms 记录心跳并轮询，事件异步入 TX 队列。
 */
static void axk_task_bus(void *param)
{
    (void)param;

    for (;;) {
        (void)axk_wd_signal(AXK_WD_BUS);
        axk_ddcp_line_poll();
        axk_power_ddcp_service();
        vTaskDelay(pdMS_TO_TICKS(AXK_TASK_BUS_POLL_MS));
    }
}

/**
 * @brief 空闲钩子：无任务可跑时执行 WFI
 *
 * @return void
 * @note SysTick（200 Hz）或 USART RXNE/TXE 中断都会唤醒。AXK_LOW_POWER=0 可做对照。
 */
void vApplicationIdleHook(void)
{
#if (AXK_LOW_POWER != 0U)
    __asm volatile("wfi");
#endif
}

/**
 * @brief 栈溢出钩子：尽力打印任务名后立即复位，不带着损坏的栈继续运行
 *
 * @param[in] xTask      溢出任务句柄（未使用）
 * @param[in] *pcTaskName 任务名，可能为空
 * @return void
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
 * @brief 堆分配失败钩子：打印后复位，不让任务缺一个半残运行
 *
 * @return void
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
 * @brief 打印启动信息、ADC 硬件校准值与零漂（mV）
 *
 * @return void
 */
static void axk_print_banner(void)
{
    uint16_t offset = 0U;
    uint8_t  ch;

    printf("\r\n=== AiPi-MagicV1 Power v0.2.16 ===\r\n");
    printf("SYSCLK : %u Hz (%s)\r\n", (unsigned)SystemCoreClock,
           (axk_clock_get_src() == AXK_CLOCK_SRC_HSE) ? "HSE 8MHz x15" : "HSI 8MHz x15 FALLBACK");
    printf("CHIPID : %08x\r\n", (unsigned)DBGMCU_GetCHIPID());
    printf("Kernel : FreeRTOS %s\r\n", tskKERNEL_VERSION_NUMBER);
    printf("Bus    : USART2 115200 DDCP RX-IRQ/TX-ring; Log: USART1 115200 TX only\r\n");
    printf("Channel: CH1..CH6 = PB7/PB4/PB3/PA10/PA15/PA12 (commanded mask)\r\n");
    printf("ADC    : 7.5MHz, 239.5 cycles, scan=%u x %u x 6, hwcal=%d LSB\r\n",
           (unsigned)AXK_CURRENT_SCAN_ROUNDS, (unsigned)AXK_CURRENT_SCAN_GROUP,
           (int)axk_power_adc_get_calibration());
    printf("Log    : [PWR] m=cmd f=U13 I=fast-scan mean mA A=12-snapshot/3s mean mA e=exp/input mV o=ovf d=req/err/handshake r=rx x=drops\r\n");

    printf("Offset :");
    for (ch = 0U; ch < AXK_CURRENT_CH_NUM; ch++) {
        if (axk_power_current_get_offset(ch, &offset) == AXK_OK) {
            printf(" CH%u=%umV", (unsigned)(ch + 1U), (unsigned)offset);
        }
    }
    printf("\r\n");
}

/**
 * @brief 启动失败：打印原因后复位重来（输出保持硬件默认关断）
 *
 * @param[in] *where 失败阶段说明
 * @return void（不返回）
 */
static void axk_boot_fatal(const char *where)
{
    printf("[BOOT] FATAL: %s; resetting\r\n", where);
    NVIC_SystemReset();
    for (;;) {
    }
}

/**
 * @brief 主入口
 *
 * @return int 不返回
 * @note 时钟 → 日志 → IWDG 尽早使能 → 通道全关 → ADC → 零漂校准(带锁) → 分帧/DDCP → 任务 → 调度。
 *        任一步初始化失败不进入控制态，打印原因后复位；HSE 失败由时钟层安全回落 HSI，
 *        该降级通过 DDCP 健康位对主控可见。
 */
int main(void)
{
    int32_t rc;

    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_1);
    SystemCoreClockUpdate();
    Delay_Init();

    rc = axk_clock_init();
    if (rc < 0) {
        NVIC_SystemReset();                       /* 时钟无法起振/锁定：打印口尚不可用，直接安全复位 */
    }
    SystemCoreClockUpdate();
    Delay_Init();
    USART_Printf_Init(115200);

    /* 尽早开 IWDG：WCH Get_CalibrationValue()/时钟等待等启动路径若异常卡死，2 s 后硬件复位，
     * 不会停在无看门狗的永等。LSI标称40 kHz/64×1250=2 s（实际随温度/芯片容差）；
     * 正常启动在校准/任务就绪后由状态任务首次喂狗，总启动时间远小于 1 s。 */
    IWDG_WriteAccessCmd(IWDG_WriteAccess_Enable);
    IWDG_SetPrescaler(IWDG_Prescaler_64);
    IWDG_SetReload(1250);
    IWDG_ReloadCounter();
    IWDG_Enable();

    if (axk_power_ch_init() != AXK_OK) {
        axk_boot_fatal("power ch init");
    }
    (void)axk_power_ch_all_off();                 /* 校准前再显式全关（幂等） */
    if (axk_power_adc_init() != AXK_OK) {
        axk_boot_fatal("adc init/calibration");
    }
    if (axk_power_current_init() != AXK_OK) {
        axk_boot_fatal("zero-current calibration");
    }
    if (axk_ddcp_line_init() != AXK_OK) {
        axk_boot_fatal("ddcp line init");
    }
    if (axk_power_ddcp_init() != AXK_OK) {
        axk_boot_fatal("ddcp init");
    }

    axk_print_banner();

    /* 上电默认导通掩码（CMake AXK_POWER_BOOT_ON_MASK，默认0=正式全关）。
     * 独立校准台可设63(六路全开)：必须在ADC/零漂校准完成之后才打开输出，
     * 这样上电零漂仍是真实全关零电流值；随后状态任务正常读各通道（空载通道即测得导通共模零偏）。 */
#if (AXK_POWER_BOOT_ON_MASK != 0U)
    if (axk_power_ch_set_mask((uint32_t)AXK_POWER_BOOT_ON_MASK) != AXK_OK) {
        axk_boot_fatal("boot on mask");
    }
    printf("BootOn : mask=0x%02X (bench auto-enable after zero calibration)\r\n",
           (unsigned)axk_power_ch_get_commanded_mask());
#endif

    if (xTaskCreate(axk_task_status, "pwr_status", AXK_TASK_STATUS_STACK, NULL,
                    AXK_TASK_STATUS_PRIO, NULL) != pdPASS) {
        axk_boot_fatal("status task");
    }
    if (xTaskCreate(axk_task_bus, "pwr_bus", AXK_TASK_BUS_STACK, NULL,
                    AXK_TASK_BUS_PRIO, &s_axk_bus_task) != pdPASS) {
        axk_boot_fatal("bus task");
    }

    IWDG_ReloadCounter();                         /* 任务已就绪，给首次状态循环留完整超时窗 */
    vTaskStartScheduler();

    for (;;) {
        /* 调度器启动失败（堆不足会先走 malloc 失败钩子） */
    }
}
