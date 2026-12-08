#ifndef __BEEP_H
#define __BEEP_H

#include "stm32f10x.h"

/*
 * 野火「指南者」蜂鸣器硬件（原理图右下角 Q4，基极由 R19 10K 上拉到 3V3）：
 *
 *   PA8 输出低电平(0) -> Q4(PNP) 导通 -> 蜂鸣器响
 *   PA8 输出高电平(1) -> Q4 截止     -> 蜂鸣器静音
 *
 * 这是「低电平有效」电路，和点 LED 的高电平有效正好相反！
 *
 * 软件接口仍保持直观：BEEP(1) 响、BEEP(0) 静音，内部自动做电平反转，
 * 所以 main.c 里的逻辑不用改。
 */
#define BEEP_ON()    GPIO_ResetBits(GPIOA, GPIO_Pin_8)   /* PA8 = 0，响   */
#define BEEP_OFF()   GPIO_SetBits(GPIOA, GPIO_Pin_8)     /* PA8 = 1，静音 */

#define BEEP(a)      do { if (a) BEEP_ON(); else BEEP_OFF(); } while (0)

void BEEP_Init(void);

#endif /* __BEEP_H */
