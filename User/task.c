/**
 * @file    task.c
 * @brief   主任务：创建队列 + 创建 5 个业务子任务，然后自删
 *
 * 【组件来源与许可】
 *   FreeRTOS Kernel V10.5.1 — https://github.com/FreeRTOS/FreeRTOS-Kernel
 *   MIT License，全文见 Middlewares/FreeRTOS/LICENSE.md（允许商用，需保留声明）
 *
 * 【关键改动点：裸机 -> RTOS】
 *   1) 裸机版 main() 里一个 while(1) 大循环，LED / 按键 / 串口 / DHT11 / 蜂鸣器
 *      轮流执行，谁卡住整机就卡住。
 *   2) RTOS 版：main() 只做硬件初始化 + 创建主任务；本文件的主任务负责
 *      建队列、建 5 个业务子任务，然后 vTaskDelete(NULL) 退出。
 *   3) 5 个子任务使用同一优先级 APP_SUB_TASK_PRIORITY，配合
 *      configUSE_PREEMPTION=1（抢占）+ configUSE_TIME_SLICING=1（时间片轮转）
 *      + configTICK_RATE_HZ=100（SysTick 10ms）=> 固定优先级抢占式调度，
 *      同优先级每 10ms 轮转一次。
 *   4) 任务间不再靠全局变量裸写传递状态，全部走队列（xQueue）。
 *   5) 任务未执行完时，FreeRTOS 把现场（寄存器/PC/SP）压入该任务自己的栈，
 *      时间片到期或更高优先级任务就绪时切换走，不会出现"一个任务卡死整机"。
 */

#include "app_task.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "LED_task.h"
#include "BEEP_task.h"
#include "KEY_task.h"
#include "UART_task.h"
#include "DHT11_task.h"
#include "LCD_UI_task.h"
#include "MPU6050_task.h"

QueueHandle_t g_led_cmd_queue     = NULL;
QueueHandle_t g_beep_cmd_queue    = NULL;
QueueHandle_t g_uart_event_queue  = NULL;
QueueHandle_t g_ui_cmd_queue      = NULL;
QueueHandle_t g_dht_display_queue = NULL;
QueueHandle_t g_mpu_display_queue = NULL;
QueueHandle_t g_mpu_cmd_queue     = NULL;

/**
 * @brief  主任务：建队列 -> 建 5 个子任务 -> 自删
 * @note   优先级高于子任务，保证子任务创建完成前不会被打断
 */
static void Start_Task(void *pvParameters)
{
    TaskHandle_t key_handle = NULL;

    (void)pvParameters;

    /* ---------- ① 先建队列：子任务一创建就可能收发消息 ---------- */
    g_led_cmd_queue     = xQueueCreate(4, sizeof(uint8_t));
    g_beep_cmd_queue    = xQueueCreate(4, sizeof(uint8_t));
    g_uart_event_queue  = xQueueCreate(8, sizeof(UART_Event_t));
    g_ui_cmd_queue      = xQueueCreate(4, sizeof(uint8_t));
    g_dht_display_queue = xQueueCreate(4, sizeof(DHT11_Result_t));
    g_mpu_display_queue = xQueueCreate(4, sizeof(MPU6050_Result_t));
    g_mpu_cmd_queue     = xQueueCreate(2, sizeof(uint8_t));

    configASSERT(g_led_cmd_queue != NULL);
    configASSERT(g_beep_cmd_queue != NULL);
    configASSERT(g_uart_event_queue != NULL);
    configASSERT(g_ui_cmd_queue != NULL);
    configASSERT(g_dht_display_queue != NULL);
    configASSERT(g_mpu_display_queue != NULL);
    configASSERT(g_mpu_cmd_queue != NULL);

    /* ---------- ② 把事件队列交给串口驱动（ISR 用它投递收到的字节） ---------- */
    UART_Task_BindQueue(g_uart_event_queue);

    /* ---------- ③ 建 5 个业务子任务，优先级全部相同 ----------
     *   KEY 任务需要把句柄交给驱动：EXTI 中断里要用它发任务通知（V2.3）。
     *   其它任务不需要句柄（没有别的上下文要主动唤醒它们）。 */
    (void)xTaskCreate(LED_Task_Entry,   "LED",   192, NULL, APP_SUB_TASK_PRIORITY, NULL);
    (void)xTaskCreate(BEEP_Task_Entry,  "BEEP",  128, NULL, APP_SUB_TASK_PRIORITY, NULL);
    (void)xTaskCreate(KEY_Task_Entry,   "KEY",   192, NULL, APP_SUB_TASK_PRIORITY, &key_handle);
    (void)xTaskCreate(UART_Task_Entry,  "UART",  256, NULL, APP_SUB_TASK_PRIORITY, NULL);
    (void)xTaskCreate(DHT11_Task_Entry, "DHT11", 256, NULL, APP_SUB_TASK_PRIORITY, NULL);
    (void)xTaskCreate(MPU6050_Task_Entry, "MPU6050", 256, NULL, APP_SUB_TASK_PRIORITY, NULL);

#if (APP_STAGE >= 2)
    /* 阶段2+：LCD UI 任务（触摸按键 / DHT11 上屏 / 分屏） */
    (void)xTaskCreate(LCD_UI_Task_Entry, "LCDUI", 256, NULL, APP_SUB_TASK_PRIORITY, NULL);
#endif

    /* ---------- ④ 把 KEY 任务句柄交给按键驱动 ----------
     *   必须在这里绑定：此时 KEY 任务已存在，EXTI 中断随时可能触发。 */
    configASSERT(key_handle != NULL);
    KEY_Task_BindHandle(key_handle);

    /* ---------- ⑤ 主任务使命完成，删除自己，CPU 交给 5 个子任务 ---------- */
    vTaskDelete(NULL);
}

/**
 * @brief  创建主任务（main.c 调用）
 */
void App_CreateMainTask(void)
{
    (void)xTaskCreate(Start_Task, "Start", APP_MAIN_TASK_STACK, NULL,
                      APP_MAIN_TASK_PRIORITY, NULL);
}

/* ======================= FreeRTOS 钩子函数 ======================= */

/** 断言失败：停住，方便调试器定位 */
void vAssertCalled(unsigned long ulLine, const char * const pcFileName)
{
    (void)ulLine;
    (void)pcFileName;
    taskDISABLE_INTERRUPTS();
    for (;;) {
    }
}

/** 堆内存不足：任务/队列创建失败时停住 */
void vApplicationMallocFailedHook(void)
{
    taskDISABLE_INTERRUPTS();
    for (;;) {
    }
}

/** 任务栈溢出：停住 */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;
    (void)pcTaskName;
    taskDISABLE_INTERRUPTS();
    for (;;) {
    }
}
