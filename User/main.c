/**
 * @file    main.c
 * @brief   FreeRTOS 版本入口：只做「硬件初始化 + 创建主任务 + 启动调度器」
 *
 * 硬件（与裸机版完全一致）：
 *   K1 = PA0，K2 = PC13，BEEP = PA8，RGB LED = PB5/PB0/PB1
 *   DHT11 DATA = PE6，USART1 TX = PA9 / RX = PA10（115200-8-N-1）
 *
 * 【关键改动点：裸机 -> RTOS】
 *   裸机版 main() 里是一个 while(1) 大循环：读 DHT11 -> 串口上报 -> 阻塞延时；
 *   LED 换色靠 SysTick 中断、按键靠 EXTI 中断，五个模块挤在同一条执行流里，
 *   任何一个模块卡住，整机就卡住。
 *
 *   RTOS 版 main() 里没有业务大循环：
 *     1) NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4) —— FreeRTOS 要求所有
 *        优先级位都用作抢占优先级；
 *     2) 五个模块的硬件初始化（只配外设，不跑业务）；
 *     3) LED_BootBlink() —— 上电红灯快闪 3 下，用来确认烧的是新版固件；
 *     4) App_CreateMainTask() 创建主任务（task.c），主任务再创建 5 个业务子任务；
 *     5) vTaskStartScheduler() 启动调度器，此后 main 不再返回。
 *
 *   调度策略（FreeRTOSConfig.h）：固定优先级 + 抢占式 + 同优先级时间片轮转，
 *   SysTick 每 10ms 一次，5 个业务子任务全部同优先级。
 */

#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "task.h"
#include "app_task.h"
#include "LED_task.h"
#include "BEEP_task.h"
#include "KEY_task.h"
#include "UART_task.h"
#include "DHT11_task.h"

/* ---------------------------------------------------------------------------
 * 【V2.5 新增：上电自检】
 * 调度器启动前的裸机延时（此时 SysTick 还没被 FreeRTOS 配置，不能用 vTaskDelay）。
 * 目的：上电后红灯快闪 3 下。看到快闪 = 烧的是 V2.5 及以后的新固件；
 *       没看到快闪 = 烧的还是旧固件，需要重新编译/下载。
 * ------------------------------------------------------------------------- */
static void LED_BootDelay(uint32_t ms)
{
    volatile uint32_t i, j;
    for (i = 0U; i < ms; i++) {
        for (j = 0U; j < 8000U; j++) {
            __NOP();
        }
    }
}

static void LED_BootBlink(void)
{
    uint8_t n;
    for (n = 0U; n < 3U; n++) {
        LED_RED();             /* 低电平点亮 */
        LED_BootDelay(100U);
        LED_OFF();
        LED_BootDelay(100U);
    }
}

int main(void)
{
    /* FreeRTOS Cortex-M3 要求：4 位优先级全部作为抢占优先级 */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);

    /* ---------- 硬件初始化（只配外设，业务全在任务里） ---------- */
    LED_Task_Init();
    BEEP_Task_Init();
    KEY_Task_Init();
    UART_Task_Init();
    DHT11_Task_Init();

    /* ---------- 上电自检：红灯快闪 3 下（确认新固件） ---------- */
    LED_BootBlink();

    /* ---------- 创建主任务（主任务负责创建 5 个业务子任务） ---------- */
    App_CreateMainTask();

    /* ---------- 启动调度器：此后 CPU 由 FreeRTOS 分配 ---------- */
    vTaskStartScheduler();

    /* 只有堆内存不足、调度器启动失败时才会走到这里 */
    for (;;) {
    }
}
