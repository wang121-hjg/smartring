#ifndef __BEEP_H
#define __BEEP_H

#include "stm32f10x.h"

/*
 * 野火「指南者」蜂鸣器硬件（原理图右下角 Q4）：
 *
 *   PA8 --R18 1K--> Q4 基极；R19 10K 把基极下拉到 GND
 *   Q4 发射极接 GND，集电极接蜂鸣器负极；蜂鸣器正极接 3V3
 *   Q4 是 NPN(S8050)，高电平导通：
 *
 *   PA8 输出高电平(1) -> Q4 导通 -> 蜂鸣器响
 *   PA8 输出低电平(0) -> Q4 截止 -> 蜂鸣器静音
 *
 * 即「高电平有效」，和 RGB LED（低电平有效）正好相反。
 *
 * 软件接口保持直观：BEEP(1) 响、BEEP(0) 静音，内部做电平映射。
 */
#define BEEP_ON()    GPIO_SetBits(GPIOA, GPIO_Pin_8)     /* PA8 = 1，响   */
#define BEEP_OFF()   GPIO_ResetBits(GPIOA, GPIO_Pin_8)   /* PA8 = 0，静音 */

#define BEEP(a)      do { if (a) BEEP_ON(); else BEEP_OFF(); } while (0)

void BEEP_Init(void);

#endif /* __BEEP_H */
