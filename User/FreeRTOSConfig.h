#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

/***********************************************************************************
 * FreeRTOSConfig.h —— FreeRTOS Kernel V11.3.3
 * 目标：野火“指南者” STM32F103VET6 @72MHz（HSE 8MHz → PLL 72MHz）
 * 编译器：Keil MDK + ARMCC v5（移植文件用 portable/RVDS/ARM_CM3）
 * 说明：FreeRTOSConfig.h 是内核必需的配置头文件，不属于应用代码；
 *       应用功能已全部合并进 main.c（单文件）。
 ***********************************************************************************/

/* ───────────────────────── 基本配置 ───────────────────────── */

/* 抢占式调度 */
#define configUSE_PREEMPTION                    1
#define configUSE_TIME_SLICING                  1
#define configUSE_PORT_OPTIMISED_TASK_SELECTION 0
#define configUSE_TICKLESS_IDLE                 0

/* 时钟：72MHz，SysTick 时基 1ms（1KHz） */
#define configCPU_CLOCK_HZ                       (72000000UL)
#define configSYSTICK_CLOCK_HZ                   configCPU_CLOCK_HZ
#define configTICK_RATE_HZ                       ((TickType_t)1000)

/* 优先级：应用任务用了 1~3，空闲任务为 0 */
#define configMAX_PRIORITIES                    5

/* 栈与堆：VET6 有 64KB SRAM，24KB 内核堆足够（4 个任务 + 队列/互斥锁） */
#define configMINIMAL_STACK_SIZE                ((unsigned short)128)
#define configTOTAL_HEAP_SIZE                   ((size_t)(24 * 1024))
#define configMAX_TASK_NAME_LEN                 16

/* 32 位 tick（跑长时间不溢出） */
#define configUSE_16_BIT_TICKS                 0
#define configIDLE_SHOULD_YIELD                1

/* ───────────────────────── 功能开关 ───────────────────────── */

/* 本工程用到：任务通知、互斥锁；软件定时器未使用（timers.c 可不入工程） */
#define configUSE_TASK_NOTIFICATIONS            1
#define configUSE_MUTEXES                       1
#define configUSE_RECURSIVE_MUTEXES             0
#define configUSE_COUNTING_SEMAPHORES           1
#define configUSE_QUEUE_SETS                    0
#define configQUEUE_REGISTRY_SIZE               0

#define configUSE_TIMERS                        0
#define configTIMER_TASK_PRIORITY               1
#define configTIMER_QUEUE_LENGTH                1
#define configTIMER_TASK_STACK_DEPTH            configMINIMAL_STACK_SIZE

/* 钩子函数：main.c 中已提供 vApplicationMallocFailedHook /
 * vApplicationStackOverflowHook，便于排错 */
#define configUSE_IDLE_HOOK                     0
#define configUSE_TICK_HOOK                     0
#define configCHECK_FOR_STACK_OVERFLOW          2
#define configUSE_MALLOC_FAILED_HOOK            1

/* ───────────────────────── 内存分配 ───────────────────────── */

#define configSUPPORT_STATIC_ALLOCATION         0
#define configSUPPORT_DYNAMIC_ALLOCATION        1
#define configAPPLICATION_ALLOCATED_HEAP        0

/* ───────────────────────── 可选 API ───────────────────────── */

#define INCLUDE_vTaskDelay                      1
#define INCLUDE_vTaskDelayUntil                 0
#define INCLUDE_vTaskDelete                     1   /* 启动任务 AppTaskCreate 自删需要 */
#define INCLUDE_vTaskSuspend                    0
#define INCLUDE_vTaskPrioritySet               0
#define INCLUDE_uxTaskPriorityGet              0
#define INCLUDE_xTaskGetSchedulerState          0
#define INCLUDE_xTaskGetCurrentTaskHandle      0
#define INCLUDE_eTaskGetState                   0
#define INCLUDE_xTaskGetIdleTaskHandle          0
#define INCLUDE_xTimerPendFunctionCall          0
#define INCLUDE_xTaskAbortDelay                 0
#define INCLUDE_xTaskGetHandle                  0
#define INCLUDE_xTaskResumeFromISR              0

/* 运行时统计 / trace 关闭 */
#define configGENERATE_RUN_TIME_STATS           0
#define configUSE_TRACE_FACILITY                0
#define configUSE_STATS_FORMATTING_FUNCTIONS    0

/* newlib / 汇编相关（标准配置） */
#define configUSE_NEWLIB_REENTRANT              0

/* ───────────────────────── 中断优先级 ─────────────────────────
 * STM32F103 的 NVIC 用 4 位优先级（16 级）。
 * main() 中已调用 NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4)。
 * 本工程除内核外没有应用中断，直接用默认值即可。 */

#define configPRIO_BITS                          4
#define configLIBRARY_LOWEST_INTERRUPT_PRIORITY  15
#define configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY 5
#define configKERNEL_INTERRUPT_PRIORITY         (configLIBRARY_LOWEST_INTERRUPT_PRIORITY << (8 - configPRIO_BITS))
#define configMAX_SYSCALL_INTERRUPT_PRIORITY     (configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY << (8 - configPRIO_BITS))

#endif /* FREERTOS_CONFIG_H */
