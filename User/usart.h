#ifndef __USART_H
#define __USART_H

#include "stm32f10x.h"

/*
 * 野火「指南者」串口 USART1（板载 CH340G，接电脑 USB）：
 *   TX = PA9（复用推挽），RX = PA10（浮空输入）
 *   115200-8-N-1，接收中断方式
 *
 * 功能：电脑（野火调试助手）发一个字符，单片机原样回发一个字符（回显）。
 *
 * 工程化说明：
 *   - 本文件只放串口的「业务逻辑」：USART1_Init 初始化 + USART1_Handler 回显处理。
 *   - 中断入口 USART1_IRQHandler 统一放在 stm32f10x_it.c，转调 USART1_Handler。
 *   - 直接操作寄存器，不依赖 stm32f10x_usart.c，无需往工程加库文件。
 *
 * 注意：USART1 的抢占优先级设为 2，低于按键 K1(0)/K2(1)，保证按键优先响应。
 *       优先级分组 2 在 KEY_Init() 里已经设置过，所以 main.c 要先调 KEY_Init()
 *       再调 USART1_Init()。
 */

/* 串口波特率：野火调试助手里也要选同样的值 */
#define USART1_BAUDRATE   115200UL

void USART1_Init(void);      /* 初始化 PA9/PA10 + 115200-8-N-1 + 接收中断 */
void USART1_SendString(const char *str);  /* 发送字符串（上电提示用） */
void USART1_Handler(void);   /* 回显处理：收到一个字符就原样发回，供中断入口调用 */

#endif /* __USART_H */
