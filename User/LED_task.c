/**
 * @file    LED_task.c
 * @brief   RGB 三色 LED —— 硬件驱动 + FreeRTOS 子任务
 *
 * 硬件：PB5(红) / PB0(绿) / PB1(蓝)，低电平点亮
 *
 * 【关键改动点：裸机 -> RTOS】
 *   1) 裸机版 led.c 只有 GPIO 初始化 + 宏；"七色自动循环"由 key.c 的 SysTick
 *      中断每 500ms 换色，而且是在中断里直接写 GPIO。
 *   2) RTOS 版：换色逻辑搬进 LED_Task_Entry，用 xQueueReceive() 的超时等待
 *      代替 SysTick 计数；命令来自队列（KEY 任务 / UART 任务），不再占中断。
 *   3) 任务阻塞在队列上时 CPU 自动让给其它任务，不会长期占用。
 *
 * 【V2.1 修复：换色"很卡"】
 *   上一版每轮都固定等 500ms 超时，如果任务被别的事情拖了一下（比如 DHT11
 *   挂起调度），周期会不断往后漂，表现为换色忽快忽慢。
 *   现在改成"绝对节拍"计时：记下上次换色的 tick，每次只等"剩余时间"，
 *   被拖延后会立刻补上，换色节奏始终稳定。
 *
 * 【V2.4 提速：换色周期 500ms -> 200ms】
 *   500ms 是裸机版原值（key.h 的 COLOR_CHANGE_MS），逻辑本身没问题，
 *   只是用户觉得慢。周期现在定义在 LED_task.h 的 LED_PERIOD_MS，可自由调整。
 */

#include "LED_task.h"
#include "app_task.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

/* 换色间隔：取自 LED_task.h 的 LED_PERIOD_MS（V2.4：500ms -> 200ms） */
#define LED_PERIOD_TICKS    pdMS_TO_TICKS(LED_PERIOD_MS)

/**
 * @brief  LED 硬件初始化（main.c 调用）
 */
void LED_Task_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);

    /* 先预置高电平（全灭），再设为推挽输出，避免初始化瞬间误亮 */
    GPIO_SetBits(GPIOB, GPIO_Pin_5 | GPIO_Pin_0 | GPIO_Pin_1);

    gpio.GPIO_Pin   = GPIO_Pin_5 | GPIO_Pin_0 | GPIO_Pin_1;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOB, &gpio);

    LED_OFF();
}

/* 按序号输出一种颜色：红→绿→蓝→黄→青→品红→白 */
static void LED_ShowColor(uint8_t idx)
{
    switch (idx) {
        case 0U: LED_RED();     break;
        case 1U: LED_GREEN();   break;
        case 2U: LED_BLUE();    break;
        case 3U: LED_YELLOW();  break;
        case 4U: LED_CYAN();    break;
        case 5U: LED_MAGENTA(); break;
        default: LED_WHITE();   break;
    }
}

/* 处理队列里的一条命令（行为与裸机版 KEY_ExecuteCmd / K1 中断一致） */
static void LED_HandleCmd(uint8_t cmd, uint8_t *cycle, uint8_t *idx)
{
    if (cmd == LED_CMD_START_CYCLE) {
        *cycle = 1U;
        *idx   = 0U;
        LED_ShowColor(*idx);              /* 立即亮红灯，不等第一个 500ms */
    } else if (cmd == LED_CMD_STOP) {
        *cycle = 0U;
        LED_OFF();
    } else if (cmd == LED_CMD_TOGGLE) {
        if (*cycle != 0U) {
            *cycle = 0U;
            LED_OFF();
        } else {
            *cycle = 1U;
            *idx   = 0U;
            LED_ShowColor(*idx);
        }
    } else {
        /* 忽略未知命令 */
    }
}

/**
 * @brief  LED 子任务：只负责自己的业务（显示 / 循环换色 / 响应命令）
 * @note   优先级与其它 4 个子任务相同，靠时间片轮转 + 阻塞让出 CPU
 */
void LED_Task_Entry(void *pvParameters)
{
    uint8_t cmd;
    uint8_t cycle = 0U;          /* 0 = 停止，1 = 七色自动循环 */
    uint8_t idx   = 0U;          /* 当前颜色序号 0~6 */
    TickType_t last = 0U;        /* 上一次换色 / 处理命令时的 tick */
    TickType_t now;
    TickType_t elapsed;
    TickType_t wait;

    (void)pvParameters;
    LED_OFF();

    for (;;) {
        if (cycle != 0U) {
            /* 绝对节拍：只等"距离上次换色还剩多少"，被拖延后立即补上 */
            now     = xTaskGetTickCount();
            elapsed = now - last;
            wait    = (elapsed >= LED_PERIOD_TICKS) ? (TickType_t)0U
                                                    : (LED_PERIOD_TICKS - elapsed);

            if (xQueueReceive(g_led_cmd_queue, &cmd, wait) == pdTRUE) {
                LED_HandleCmd(cmd, &cycle, &idx);     /* 命令可立即打断换色 */
            } else {
                idx = (uint8_t)((idx + 1U) % 7U);
                LED_ShowColor(idx);
            }
            last = xTaskGetTickCount();
        } else {
            /* 空闲：无限期阻塞在队列上，CPU 完全让出 */
            if (xQueueReceive(g_led_cmd_queue, &cmd, portMAX_DELAY) == pdTRUE) {
                LED_HandleCmd(cmd, &cycle, &idx);
                last = xTaskGetTickCount();
            }
        }
    }
}
