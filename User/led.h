#ifndef __BSP_LED_H
#define __BSP_LED_H

#include "stm32f10x.h"

/*
 * 野火「指南者」RGB 三色 LED（原理图 D3，共阳极接 3V3）：
 *   LED_R -> PB5，经 470R(R26)
 *   LED_G -> PB0，经 330R(R24)
 *   LED_B -> PB1，经 100R(R44)
 *
 * 低电平点亮：PBx = 0 亮，PBx = 1 灭。
 * 软件接口 LED_COLOR(r,g,b) 传 1 表示该颜色亮。
 *
 * 本文件为「保留备用」驱动：main.c 当前不调用，以后需要时直接包含即可。
 */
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

void LED_Init(void);

#endif /* __BSP_LED_H */
