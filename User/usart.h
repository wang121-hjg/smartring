#ifndef __USART_H
#define __USART_H

#include "stm32f10x.h"

/*
 * 野火「指南者」串口 USART1（板载 CH340G，接电脑 USB）：
 *   TX = PA9（复用推挽），RX = PA10（浮空输入）
 *   115200-8-N-1，接收中断方式
 *
 * 功能：电脑发一串字符，只回发最后一个（发 "12" 回 "2"），并按该字符执行命令：
 *       '1'灯亮 '2'灯灭 '3'蜂鸣器响 '4'蜂鸣器灭。
 *       用空闲中断(IDLE)判断一串结束，RXNE 只缓存最后一个字节，空闲后执行+回发。
 *       收/发统一用 char 型变量处理单个字符，不用字符串。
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
void USART1_SendString(const char *str);  /* 发送字符串（上电提示 / 温湿度上报用） */
void USART1_SendNum(uint16_t num);        /* 发送十进制无符号整数（温湿度数值用） */
void USART1_Handler(void);   /* 回显处理：收到一个字符就原样发回，供中断入口调用 */

#endif /* __USART_H */
