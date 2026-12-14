#ifndef __BSP_BEEP_H
#define __BSP_BEEP_H

#include "stm32f10x.h"

/*
 * 野火「指南者」蜂鸣器硬件（原理图右下角 Q4）：
 *   PA8 --R18 1K--> Q4(NPN S8050) 基极，R19 10K 下拉 GND
 *   Q4 集电极接蜂鸣器负极，蜂鸣器正极接 3V3
 *
 *   高电平有效：PA8 = 1 响；PA8 = 0 静音
 *   板载为有源蜂鸣器，给直流即响，不需要 PWM / 定时器。
 */
#define BEEP_ON()    GPIO_SetBits(GPIOA, GPIO_Pin_8)
#define BEEP_OFF()   GPIO_ResetBits(GPIOA, GPIO_Pin_8)

#define BEEP(a)      do { if (a) BEEP_ON(); else BEEP_OFF(); } while (0)

void BEEP_Init(void);

#endif /* __BSP_BEEP_H */
