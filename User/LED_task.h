#ifndef LED_TASK_H
#define LED_TASK_H

/*
 * 野火「指南者」RGB 三色 LED（原理图 D3，共阳极接 3V3）：
 *   LED_R -> PB5，经 470R(R26)
 *   LED_G -> PB0，经 330R(R24)
 *   LED_B -> PB1，经 100R(R44)
 * 低电平点亮：PBx = 0 亮，PBx = 1 灭。
 *
 * 【裸机 -> RTOS 改动】
 *   裸机 led.c 只有 GPIO 初始化 + 宏；"七色自动循环"是 key.c 的 SysTick 中断
 *   每 500ms 换色，并且在中断里直接写 GPIO。
 *   RTOS 版把"换色"业务搬进 LED_Task_Entry：循环用队列 500ms 超时实现，
 *   命令来自队列（KEY 任务 / UART 任务），不再占用中断。
 */

#include "stm32f10x.h"

#define LED_R_ON()    GPIO_ResetBits(GPIOB, GPIO_Pin_5)
#define LED_R_OFF()   GPIO_SetBits(GPIOB, GPIO_Pin_5)
#define LED_G_ON()    GPIO_ResetBits(GPIOB, GPIO_Pin_0)
#define LED_G_OFF()   GPIO_SetBits(GPIOB, GPIO_Pin_0)
#define LED_B_ON()    GPIO_ResetBits(GPIOB, GPIO_Pin_1)
#define LED_B_OFF()   GPIO_SetBits(GPIOB, GPIO_Pin_1)

#define LED_COLOR(r, g, b) do {                 \
        if (r) LED_R_ON(); else LED_R_OFF();    \
        if (g) LED_G_ON(); else LED_G_OFF();    \
        if (b) LED_B_ON(); else LED_B_OFF();    \
    } while (0)

/* 7 种颜色（三原色 3 种 + 混合色 4 种） */
#define LED_RED()     LED_COLOR(1, 0, 0)
#define LED_GREEN()   LED_COLOR(0, 1, 0)
#define LED_BLUE()    LED_COLOR(0, 0, 1)
#define LED_YELLOW()  LED_COLOR(1, 1, 0)   /* 红 + 绿 */
#define LED_CYAN()    LED_COLOR(0, 1, 1)   /* 绿 + 蓝 */
#define LED_MAGENTA() LED_COLOR(1, 0, 1)   /* 红 + 蓝 */
#define LED_WHITE()   LED_COLOR(1, 1, 1)   /* 红 + 绿 + 蓝 */
#define LED_OFF()     LED_COLOR(0, 0, 0)

/* ---------------- 换色周期（可自由调整） ----------------
 *   裸机版原值 500ms（嫌慢）-> V2.4 降到 200ms（嫌快）-> V2.6 折中 350ms
 *   -> V2.7 改回 500ms（裸机原值，用户最终选定）。
 *   调这个宏即可：想更快改小（如 200），想更慢改大（如 500）。
 *   注意：时间片是 10ms，所以周期会被取整到 10ms 的整数倍。 */
#define LED_PERIOD_MS   500U

void LED_Task_Init(void);                 /* 硬件初始化：GPIOB 三个脚 */
void LED_Task_Entry(void *pvParameters);  /* FreeRTOS 任务入口 */

#endif /* LED_TASK_H */
