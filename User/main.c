/**
 * @file    main.c
 * @brief   野火指南者 STM32F103ZE —— 主程序（工程化空壳）
 *
 * 硬件：K1=PA0，K2=PC13，BEEP=PA8，RGB LED=PB5(红)/PB0(绿)/PB1(蓝)
 *       串口 USART1：TX=PA9，RX=PA10（板载 CH340G，接电脑 USB）
 *
 * main.c 只负责：包含头文件 + 调用各模块初始化 + 主循环调度。
 * 具体业务全部下沉到各模块，职责划分如下：
 *   key.c            —— 按键(EXTI 中断)：K1 七色循环开关、K2 蜂鸣器开关、换色任务
 *   usart.c          —— 串口回显：电脑发一字符回一字符 + 上电提示（中断方式）
 *   beep.c / led.c   —— 蜂鸣器、RGB 三色灯底层驱动
 *   stm32f10x_it.c   —— 所有中断入口，统一转调各模块 Handler
 *
 * 复位后上电默认：灯灭、蜂鸣器不响。
 */

#include "stm32f10x.h"
#include "key.h"
#include "led.h"
#include "beep.h"
#include "usart.h"

/* 0 = 正常运行；1 = 蜂鸣器硬件测试（只在排查硬件时才改成 1） */
#define BEEP_HW_TEST   0

/* 1 = 开启上电自检（七色依次点亮 + 蜂鸣器短响）——排查时临时设为 1 */
#define SELF_TEST      0

#if (SELF_TEST || BEEP_HW_TEST)
/**
 * @brief  纯软件延时（空循环），不占用 SysTick / TIMx
 *         仅自检 / 硬件测试时用，正常运行时不编译它。
 */
static void Delay_Soft(uint32_t cnt)
{
    volatile uint32_t i;
    for (i = 0; i < cnt; i++) {
        /* 空循环 */
    }
}
#endif

#if SELF_TEST
/**
 * @brief  上电自检：七色依次点亮 + 蜂鸣器短响
 */
static void SelfTest(void)
{
    Delay_Soft(200000UL);

    LED_RED();     Delay_Soft(200000UL);
    LED_GREEN();   Delay_Soft(200000UL);
    LED_BLUE();    Delay_Soft(200000UL);
    LED_YELLOW();  Delay_Soft(200000UL);
    LED_CYAN();    Delay_Soft(200000UL);
    LED_MAGENTA(); Delay_Soft(200000UL);
    LED_WHITE();   Delay_Soft(200000UL);

    LED_OFF();
    BEEP_ON();
    Delay_Soft(1000000UL);
    BEEP_OFF();
    Delay_Soft(200000UL);
}
#endif

int main(void)
{
    KEY_Init();              /* 按键 GPIO + EXTI + NVIC + 蜂鸣器 + LED 初始化 */
    USART1_Init();           /* 串口 115200-8-N-1 + 接收中断（回显） */

    /* 上电提示：按 RESET 后打印一行，确认串口通路正常。
       提示自带 \r\n 会单独成行，不会和回显内容拼在一起。 */
    /* 复位瞬间电脑端串口(CH340)可能还没就绪，先短暂延时再发，
       否则这几个字节会在串口助手枚举/打开期间丢失，表现为"按 RESET 没反应"。 */
    {
        volatile uint32_t i;
        for (i = 0; i < 2000000UL; i++) { }   /* 约 0.2 秒，等串口端稳定 */
    }
    USART1_SendString("\r\nUSART1 Ready\r\n");

#if SELF_TEST
    SelfTest();
#endif

#if BEEP_HW_TEST
    /* 蜂鸣器极性对照测试：红灯亮 = PA8 恒高，绿灯亮 = PA8 恒低 */
    while (1) {
        LED_RED();
        BEEP_ON();
        Delay_Soft(10000000UL);

        LED_GREEN();
        BEEP_OFF();
        Delay_Soft(10000000UL);
    }
#else
    /* 换色由 SysTick 精准 500ms 驱动；按键、串口命令都在中断里完成。
       主循环无需再跑软件延时换色，这里空转即可。 */
    while (1) {
    }
#endif
}
