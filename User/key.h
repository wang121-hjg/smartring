#ifndef __KEY_H
#define __KEY_H

#include "stm32f10x.h"

/*
 * 野火「指南者」按键（已核对原理图）：
 *   K1 = PA0，按下为高电平  -> EXTI_Line0  -> EXTI0_IRQn
 *   K2 = PC13，按下为高电平 -> EXTI_Line13 -> EXTI15_10_IRQn
 *
 * EXTI 用寄存器直接配置，不依赖 stm32f10x_exti.c。
 * 中断入口（EXTI0_IRQHandler / EXTI15_10_IRQHandler）统一放在 stm32f10x_it.c，
 * 它们会转调本文件声明的 KEY1_EXTI_Handler / KEY2_EXTI_Handler。
 *
 * 功能：
 *   K1：按一下启动 RGB 七色自动循环（红→绿→蓝→黄→青→品红→白→红……），
 *       再按一下停止并灭灯。
 *   K2：按一下蜂鸣器响、再按一下不响（板载有源蜂鸣器，直流驱动）。
 * 七色循环放在主循环里用软件延时切换；按键本身走中断，所以按键响应不受延时影响。
 */

#define KEY1_GPIO_PORT      GPIOA
#define KEY1_GPIO_CLK       RCC_APB2Periph_GPIOA
#define KEY1_GPIO_PIN       GPIO_Pin_0
#define KEY1_EXTI_LINE      EXTI_Line0
#define KEY1_EXTI_IRQn      EXTI0_IRQn

#define KEY2_GPIO_PORT      GPIOC
#define KEY2_GPIO_CLK       RCC_APB2Periph_GPIOC
#define KEY2_GPIO_PIN       GPIO_Pin_13
#define KEY2_EXTI_LINE      EXTI_Line13
#define KEY2_EXTI_IRQn      EXTI15_10_IRQn

#define KEY1_PRESSED()   (GPIO_ReadInputDataBit(KEY1_GPIO_PORT, KEY1_GPIO_PIN) == Bit_SET)
#define KEY2_PRESSED()   (GPIO_ReadInputDataBit(KEY2_GPIO_PORT, KEY2_GPIO_PIN) == Bit_SET)

/* 中断内软件消抖循环次数（若仍有连触发可调大） */
#define KEY_DEBOUNCE_CNT  50000UL

/* 自动七色循环每种颜色的停留时间（空循环次数）。调大=变慢，调小=变快 */
#define COLOR_CYCLE_DELAY 2500000UL

void KEY_Init(void);             /* 初始化 GPIO + EXTI + NVIC + LED/蜂鸣器 */
void KEY_ColorCycleTask(void);   /* 主循环调用：七色自动循环时按时切换颜色 */
void KEY1_EXTI_Handler(void);    /* 供 EXTI0_IRQHandler 调用 */
void KEY2_EXTI_Handler(void);    /* 供 EXTI15_10_IRQHandler 调用 */

#endif /* __KEY_H */
