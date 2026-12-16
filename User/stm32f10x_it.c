/**
 * @file    stm32f10x_it.c
 * @brief   中断入口（FreeRTOS 版本）
 *
 * 【关键改动点：裸机 -> RTOS】
 *   1) SysTick_Handler / PendSV_Handler / SVC_Handler 不再由本文件实现：
 *      FreeRTOS 移植层 port.c 已实现它们（FreeRTOSConfig.h 里用宏把
 *      xPortSysTickHandler / xPortPendSVHandler / vPortSVCHandler 改名成
 *      向量名），这里若再定义会重复定义。
 *   2) EXTI0_IRQHandler / EXTI15_10_IRQHandler 保留（V2.3 恢复）：
 *      按键必须靠中断才能做到「按下即响应」，但 ISR 里只清标志 +
 *      调 KEY_Task_NotifyFromISR() 发通知，不做消抖、不碰外设。
 *   3) USART1_IRQHandler 保留，但只转调 UART_Task_Handler()，
 *      真正的业务在 UART 任务里。
 *
 *   统一原则：所有 ISR 只做「清标志 + 投递事件/通知」，业务一律在任务里。
 */

#include "stm32f10x_it.h"
#include "UART_task.h"
#include "KEY_task.h"

void NMI_Handler(void)
{
}

void HardFault_Handler(void)
{
    for (;;) {
    }
}

void MemManage_Handler(void)
{
    for (;;) {
    }
}

void BusFault_Handler(void)
{
    for (;;) {
    }
}

void UsageFault_Handler(void)
{
    for (;;) {
    }
}

void DebugMon_Handler(void)
{
}

/**
 * @brief  USART1 接收中断入口：只转调 UART 任务的事件投递函数
 */
void USART1_IRQHandler(void)
{
    UART_Task_Handler();
}

/**
 * @brief  K1(PA0) 中断入口：清 EXTI0 标志 + 给 KEY 任务发通知
 * @note   只做这两件事，消抖和命令投递都在 KEY_Task_Entry 里。
 */
void EXTI0_IRQHandler(void)
{
    if ((EXTI->PR & KEY1_EXTI_LINE) != 0UL) {
        EXTI->PR = KEY1_EXTI_LINE;                  /* 写 1 清中断标志 */
        KEY_Task_NotifyFromISR(KEY1_NOTIFY_BIT);    /* 只发通知，不做业务 */
    }
}

/**
 * @brief  K2(PC13) 中断入口：清 EXTI13 标志 + 给 KEY 任务发通知
 */
void EXTI15_10_IRQHandler(void)
{
    if ((EXTI->PR & KEY2_EXTI_LINE) != 0UL) {
        EXTI->PR = KEY2_EXTI_LINE;
        KEY_Task_NotifyFromISR(KEY2_NOTIFY_BIT);
    }
}
