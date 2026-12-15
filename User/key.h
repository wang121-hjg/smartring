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
 *   自动换色：用 SysTick 精准 1ms 时基，每 500ms 切换一种 RGB 颜色
 *             （红→绿→蓝→黄→青→品红→白→红……）。
 *   串口命令：发 '1' 灯亮并启动循环，'2' 灯灭并停止，'3' 蜂鸣器响，'4' 蜂鸣器灭。
 *   按键仍可用：K1 启动/停止循环，K2 蜂鸣器响/灭。
 * 换色节拍由 SysTick 中断驱动（精准），按键和串口都走中断，响应不受影响。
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

/* SysTick 节拍：1ms 一次中断；每 500 次中断（500ms）换一种颜色 */
#define SYSTICK_1MS_TICKS   (SystemCoreClock / 1000UL)   /* = 72000 @72MHz */
#define COLOR_CHANGE_MS     500UL                        /* 换色间隔：500 毫秒 */

/* 串口命令字符 */
#define CMD_LED_ON     '1'
#define CMD_LED_OFF    '2'
#define CMD_BEEP_ON    '3'
#define CMD_BEEP_OFF   '4'

void KEY_Init(void);             /* 初始化 GPIO + EXTI + NVIC + LED/蜂鸣器（含 SysTick 1ms） */
void KEY_SysTickTask(void);      /* 每 1ms 调用：累计到 500ms 时自动换色 */
void KEY_ExecuteCmd(char ch);    /* 执行串口命令：1灯亮/2灯灭/3蜂鸣器响/4蜂鸣器灭 */
void KEY1_EXTI_Handler(void);    /* 供 EXTI0_IRQHandler 调用 */
void KEY2_EXTI_Handler(void);    /* 供 EXTI15_10_IRQHandler 调用 */

#endif /* __KEY_H */
