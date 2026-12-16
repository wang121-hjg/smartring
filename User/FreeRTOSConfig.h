#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

/*
 * ============================================================================
 * 【组件来源与许可 —— 商用必读】
 *   FreeRTOS Kernel V10.5.1
 *   来源：https://github.com/FreeRTOS/FreeRTOS-Kernel
 *   许可：MIT License，全文见 Middlewares/FreeRTOS/LICENSE.md
 *   商用：允许，须保留版权声明与许可文本
 *   移植层：portable/RVDS/ARM_CM3（Keil MDK ARMCC 5 + STM32F103 Cortex-M3）
 * ============================================================================
 *
 * 本文件是 FreeRTOS 的唯一配置入口（内核 FreeRTOS.h 会自动包含它）。
 * 调度策略按需求固定为：固定优先级 + 抢占式调度 + 同优先级时间片轮转，
 * SysTick 作时间基准，默认时间片 10ms（configTICK_RATE_HZ = 100）。
 */

#include "stm32f10x.h"

/* ---------------- 调度方式 ---------------- */
#define configUSE_PREEMPTION                    1   /* 1 = 抢占式调度 */
#define configUSE_TIME_SLICING                  1   /* 1 = 同优先级时间片轮转 */
#define configUSE_PORT_OPTIMISED_TASK_SELECTION 1   /* Cortex-M3 用 CLZ 加速选任务 */
#define configIDLE_SHOULD_YIELD                 1
#define configUSE_TICKLESS_IDLE                 0   /* 不用低功耗 tickless */
#define configUSE_IDLE_HOOK                     0
#define configUSE_TICK_HOOK                     0

/* ---------------- 时钟与节拍 ---------------- */
#define configCPU_CLOCK_HZ                      (72000000UL)   /* STM32F103ZE @72MHz */
#define configTICK_RATE_HZ                      (100UL)        /* 100Hz => 一个时间片 10ms */

/* 【V2.2 修复：千万不要在这里定义 configSYSTICK_CLOCK_HZ】
 * RVDS/ARM_CM3 移植层的约定是：
 *   - 没定义 configSYSTICK_CLOCK_HZ  -> SysTick 用 HCLK（CLKSOURCE=1），
 *                                       节拍 = 72MHz / 100 = 10ms（我们要的）
 *   - 只要定义了它                  -> 移植层认为你要用 HCLK/8（CLKSOURCE=0），
 *                                       但重载值仍按 72MHz 计算
 * V2.0/V2.1 误写了 `#define configSYSTICK_CLOCK_HZ (configCPU_CLOCK_HZ)`，
 * 导致 SysTick 实际跑在 9MHz，一个节拍变成 80ms：
 *   LED 换色 500ms -> 4s、按键轮询 10ms -> 80ms、DHT11 周期 2s -> 16s，
 *   并且 DHT11 基于 SysTick->VAL 的微秒时序被放大 8 倍，单总线读取反复失败。
 * 要用 HCLK/8 时才需要定义，并且必须写成 (configCPU_CLOCK_HZ / 8)。 */

/* ---------------- 任务与堆 ---------------- */
#define configMAX_PRIORITIES                    5
#define configMINIMAL_STACK_SIZE                ((uint16_t)128)
#define configMAX_TASK_NAME_LEN                 16
#define configTOTAL_HEAP_SIZE                   ((size_t)(12 * 1024))  /* heap_4 静态堆 */
#define configSUPPORT_DYNAMIC_ALLOCATION        1
#define configSUPPORT_STATIC_ALLOCATION         0
#define configCHECK_FOR_STACK_OVERFLOW          2
#define configUSE_MALLOC_FAILED_HOOK            1

/* ---------------- 可选功能（本工程用不到的尽量关掉，省 RAM/ROM） ---------------- */
#define configUSE_MUTEXES                       1
#define configUSE_RECURSIVE_MUTEXES             0
#define configUSE_COUNTING_SEMAPHORES           0
#define configUSE_QUEUE_SETS                    0
#define configUSE_TASK_NOTIFICATIONS            1
#define configTASK_NOTIFICATION_ARRAY_ENTRIES   1
#define configUSE_TIMERS                        0   /* 不用软件定时器，不编译 timers.c */
#define configUSE_TRACE_FACILITY                0
#define configUSE_STATS_FORMATTING_FUNCTIONS    0
#define configUSE_16_BIT_TICKS                  0
#define configUSE_NEWLIB_REENTRANT              0
#define configUSE_C_RUNTIME_TLS_SUPPORT         0
#define configNUM_THREAD_LOCAL_STORAGE_POINTERS 0
#define configUSE_POSIX_ERRNO                   0
#define configUSE_APPLICATION_TASK_TAG          0

/* ---------------- 中断优先级 ----------------
 * STM32F103 有 4 位优先级，数值越小优先级越高。
 * 调用 FromISR API 的中断，其优先级数值必须 >= 5，
 * 即逻辑优先级不能高于 configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY。 */
#define configPRIO_BITS                         4
#define configLIBRARY_LOWEST_INTERRUPT_PRIORITY 15
#define configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY 5
#define configKERNEL_INTERRUPT_PRIORITY         (configLIBRARY_LOWEST_INTERRUPT_PRIORITY << (8 - configPRIO_BITS))
#define configMAX_SYSCALL_INTERRUPT_PRIORITY    (configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY << (8 - configPRIO_BITS))

/* ---------------- 向量接管 ----------------
 * FreeRTOS 移植层自带 SVC / PendSV / SysTick 三个处理函数，
 * 这里把它们改名成启动文件里的向量名，stm32f10x_it.c 不再定义这三个函数。 */
#define vPortSVCHandler                         SVC_Handler
#define xPortPendSVHandler                      PendSV_Handler
#define xPortSysTickHandler                     SysTick_Handler

/* ---------------- 需要用到的 API ---------------- */
#define INCLUDE_vTaskDelay                      1
#define INCLUDE_xTaskDelayUntil                 1   /* V2.4：DHT11 用它做精确周期 */
#define INCLUDE_vTaskDelete                     1   /* 主任务创建完子任务后自删 */
#define INCLUDE_vTaskSuspend                    1
#define INCLUDE_xTaskGetSchedulerState          1

/* ---------------- 断言 ---------------- */
extern void vAssertCalled(unsigned long ulLine, const char * const pcFileName);
#define configASSERT(x) do { if ((x) == 0) { vAssertCalled(__LINE__, __FILE__); } } while (0)

#endif /* FREERTOS_CONFIG_H */
