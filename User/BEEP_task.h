#ifndef BEEP_TASK_H
#define BEEP_TASK_H

/*
 * 野火「指南者」蜂鸣器硬件（原理图右下角 Q4）：
 *   PA8 --R18 1K--> Q4(NPN S8050) 基极，R19 10K 下拉 GND
 *   Q4 集电极接蜂鸣器负极，蜂鸣器正极接 3V3
 *   高电平有效：PA8 = 1 响；PA8 = 0 静音
 *   板载为有源蜂鸣器，给直流即响，不需要 PWM / 定时器。
 *
 * 【裸机 -> RTOS 改动】
 *   裸机版：K2 按键中断 / 串口中断里直接 BEEP_ON()/BEEP_OFF()。
 *   RTOS 版：中断和按键任务只往队列里发命令，真正的开关动作由 BEEP_Task_Entry
 *   独占执行，避免多个上下文同时改 PA8。
 */

#include "stm32f10x.h"

#define BEEP_ON()    GPIO_SetBits(GPIOA, GPIO_Pin_8)
#define BEEP_OFF()   GPIO_ResetBits(GPIOA, GPIO_Pin_8)

#define BEEP(a)      do { if (a) BEEP_ON(); else BEEP_OFF(); } while (0)

void BEEP_Task_Init(void);                 /* 硬件初始化：PA8 推挽输出 */
void BEEP_Task_Entry(void *pvParameters);  /* FreeRTOS 任务入口 */

#endif /* BEEP_TASK_H */
