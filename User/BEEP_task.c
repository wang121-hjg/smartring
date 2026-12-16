/**
 * @file    BEEP_task.c
 * @brief   有源蜂鸣器 —— 硬件驱动 + FreeRTOS 子任务
 *
 * 硬件：PA8，高电平响（不使用定时器 / PWM）
 *
 * 【关键改动点：裸机 -> RTOS】
 *   1) 裸机版：K2 的 EXTI 中断、串口 IDLE 中断里直接写 PA8（多上下文抢同一个引脚）。
 *   2) RTOS 版：只留一个 BEEP_Task_Entry 独占写 PA8，其它任务通过队列发命令。
 *   3) 任务绝大多数时间阻塞在 xQueueReceive 上，不占 CPU。
 */

#include "BEEP_task.h"
#include "app_task.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

/**
 * @brief  蜂鸣器硬件初始化（main.c 调用）
 */
void BEEP_Task_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);

    /* 先预置低电平（静音），再设为推挽输出，避免初始化瞬间误响 */
    GPIO_ResetBits(GPIOA, GPIO_Pin_8);

    gpio.GPIO_Pin   = GPIO_Pin_8;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio);

    BEEP_OFF();
}

/**
 * @brief  BEEP 子任务：只负责蜂鸣器开关
 */
void BEEP_Task_Entry(void *pvParameters)
{
    uint8_t cmd;
    uint8_t on = 0U;      /* 当前状态：0 = 静音，1 = 响 */

    (void)pvParameters;
    BEEP_OFF();

    for (;;) {
        /* 无限期阻塞：有命令才醒，CPU 完全让出 */
        if (xQueueReceive(g_beep_cmd_queue, &cmd, portMAX_DELAY) == pdTRUE) {
            if (cmd == BEEP_CMD_ON) {
                on = 1U;
            } else if (cmd == BEEP_CMD_OFF) {
                on = 0U;
            } else if (cmd == BEEP_CMD_TOGGLE) {
                on = (uint8_t)!on;
            } else {
                /* 忽略未知命令 */
            }
            BEEP(on);
        }
    }
}
