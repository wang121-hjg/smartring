#ifndef __LED_H
#define __LED_H

#include "stm32f10x.h"

/*
 * 野火「指南者」RGB 三色 LED 硬件（原理图 D3，共阳极接 3V3）：
 *
 *   LED_R -> PB5，经 470R(R26) 限流
 *   LED_G -> PB0，经 330R(R24) 限流
 *   LED_B -> PB1，经 100R(R44) 限流
 *
 * 三个 LED 的阳极(正)一起接到 3V3，阴极(负)分别接 PB5/PB0/PB1。
 * 所以是「低电平点亮」：
 *   PBx 输出 0 -> 电流从 3V3 流过 LED 到引脚 -> 亮
 *   PBx 输出 1 -> 两端都是高电平，无电流 -> 灭
 *
 * 软件接口保持直观：LED_COLOR(r,g,b) 传 1 表示该颜色亮、0 表示灭。
 */

/* 单灯控制（低电平有效，内部已反转） */
#define LED_R_ON()    GPIO_ResetBits(GPIOB, GPIO_Pin_5)   /* PB5 = 0，红亮 */
#define LED_R_OFF()   GPIO_SetBits(GPIOB, GPIO_Pin_5)     /* PB5 = 1，红灭 */
#define LED_G_ON()    GPIO_ResetBits(GPIOB, GPIO_Pin_0)   /* PB0 = 0，绿亮 */
#define LED_G_OFF()   GPIO_SetBits(GPIOB, GPIO_Pin_0)     /* PB0 = 1，绿灭 */
#define LED_B_ON()    GPIO_ResetBits(GPIOB, GPIO_Pin_1)   /* PB1 = 0，蓝亮 */
#define LED_B_OFF()   GPIO_SetBits(GPIOB, GPIO_Pin_1)     /* PB1 = 1，蓝灭 */

/* 组合颜色：r/g/b 传 1=亮、0=灭 */
#define LED_COLOR(r, g, b) do {                                   \
        if (r) LED_R_ON(); else LED_R_OFF();                      \
        if (g) LED_G_ON(); else LED_G_OFF();                      \
        if (b) LED_B_ON(); else LED_B_OFF();                      \
    } while (0)

#define LED_RED()     LED_COLOR(1, 0, 0)   /* 红 */
#define LED_GREEN()   LED_COLOR(0, 1, 0)   /* 绿 */
#define LED_BLUE()    LED_COLOR(0, 0, 1)   /* 蓝 */
#define LED_YELLOW()  LED_COLOR(1, 1, 0)   /* 黄 = 红+绿 */
#define LED_CYAN()    LED_COLOR(0, 1, 1)   /* 青 = 绿+蓝 */
#define LED_MAGENTA() LED_COLOR(1, 0, 1)   /* 品红 = 红+蓝 */
#define LED_WHITE()   LED_COLOR(1, 1, 1)   /* 白 = 红+绿+蓝 */
#define LED_OFF()     LED_COLOR(0, 0, 0)   /* 全灭 */

void LED_Init(void);

#endif /* __LED_H */
