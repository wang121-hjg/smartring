#ifndef UART_TASK_H
#define UART_TASK_H

/*
 * USART1：PA9 = TX（复用推挽），PA10 = RX（浮空输入），115200-8-N-1
 * 板载 CH340G 转 USB，电脑用野火调试助手打开对应 COM 口。
 *
 * 【裸机 -> RTOS 改动】
 *   裸机版：USART1_IRQHandler 里直接解析命令、直接回显、直接写 LED/蜂鸣器，
 *   还用 IDLE 空闲中断判断"一串字符结束"。
 *   RTOS 版：中断只做一件事——把收到的字节 / "一帧结束(IDLE)" 用
 *   xQueueSendFromISR() 投递给 UART 任务；回显、命令解析、DHT11 上报全部在
 *   UART_Task_Entry 里做，且仍然保持裸机"一帧只执行最后一个字符"的行为。
 *   中断优先级必须 >= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY(5)，
 *   否则 configASSERT 会在调用 FromISR API 时报错。
 */

#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "queue.h"

#define USART1_BAUDRATE   115200UL

void UART_Task_Init(void);                        /* 硬件初始化 + 接收中断 */
void UART_Task_BindQueue(QueueHandle_t q);        /* 主任务把事件队列交给驱动 */
void UART_Task_SendChar(char ch);
void UART_Task_SendString(const char *str);
void UART_Task_SendNum(uint16_t num);
void UART_Task_Handler(void);                     /* 供 USART1_IRQHandler 转调 */
void UART_Task_Entry(void *pvParameters);         /* FreeRTOS 任务入口 */

#endif /* UART_TASK_H */
