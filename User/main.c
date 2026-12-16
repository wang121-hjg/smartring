/**
 * @file    main.c
 * @brief   野火指南者 STM32F103ZE —— 主程序（工程化空壳）
 *
 * 硬件：K1=PA0，K2=PC13，BEEP=PA8，RGB LED=PB5(红)/PB0(绿)/PB1(蓝)
 *       DHT11 温湿度：DATA=PE6（板载 4.7k 上拉，原理图 DHT11/DS18B20 接口）
 *       串口 USART1：TX=PA9，RX=PA10（板载 CH340G，接电脑 USB，115200-8-N-1）
 *
 * main.c 只负责：包含头文件 + 调用各模块初始化 + 主循环调度。
 * 具体业务全部下沉到各模块，职责划分如下：
 *   key.c            —— 按键(EXTI 中断)：K1 七色循环开关、K2 蜂鸣器开关、换色任务
 *   usart.c          —— 串口：回显 + 上电提示 + 温湿度数值上报（中断方式）
 *   beep.c / led.c   —— 蜂鸣器、RGB 三色灯底层驱动
 *   dht11.c          —— DHT11 单总线温湿度采集（PE6）
 *   stm32f10x_it.c   —— 所有中断入口，统一转调各模块 Handler
 *
 * 功能：每 2 秒读一次 DHT11，通过 USART1 上报到野火调试助手：
 *       "Temp: 26 C  Hum: 58 %"（115200-8-N-1）
 * 复位后上电默认：灯灭、蜂鸣器不响。
 */

#include "stm32f10x.h"
#include "key.h"
#include "led.h"
#include "beep.h"
#include "usart.h"
#include "dht11.h"

/* 温湿度上报周期（毫秒） */
#define DHT11_REPORT_INTERVAL_MS   2000U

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
    uint8_t humidity;
    uint8_t temperature;

    KEY_Init();              /* 按键 GPIO + EXTI + NVIC + 蜂鸣器 + LED 初始化（含 SysTick 1ms） */
    USART1_Init();           /* 串口 115200-8-N-1 + 接收中断（回显） */
    DHT11_Init();            /* DHT11 数据脚 PE6 + TIM2 微秒计时 */

    /* 上电提示：按 RESET 后打印一行，确认串口通路正常。
       提示自带 \r\n 会单独成行，不会和回显内容拼在一起。 */
    /* 复位瞬间电脑端串口(CH340)可能还没就绪，先短暂延时再发，
       否则这几个字节会在串口助手枚举/打开期间丢失，表现为"按 RESET 没反应"。 */
    {
        volatile uint32_t i;
        for (i = 0; i < 2000000UL; i++) { }   /* 约 0.2 秒，等串口端稳定 */
    }
    USART1_SendString("\r\n=== DHT11 Firmware V4 ===\r\n");
    USART1_SendString("USART1 Ready, DHT11 on PE6\r\n");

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
    /* 换色由 SysTick 精准 500ms 中断驱动；按键、串口命令都在中断里完成。
       主循环只负责周期读取 DHT11 并上报到野火调试助手。 */
    while (1) {
        uint8_t status;

        /* 心跳：每轮先发一个标记。只要看到它，就证明新固件在主循环正常运行 */
        USART1_SendString("[loop] reading DHT11...\r\n");

        status = DHT11_Read(&humidity, &temperature);

        if (status == DHT11_OK) {
            USART1_SendString("Temp: ");
            USART1_SendNum(temperature);
            USART1_SendString(" C  Hum: ");
            USART1_SendNum(humidity);
            USART1_SendString(" %\r\n");
        } else {
            /* 诊断信息：状态码 + 卡在哪一步 + 空闲电平 + 收到的原始 5 字节 */
            USART1_SendString("DHT diag: st=");
            USART1_SendNum(status);
            USART1_SendString(" stage=");
            USART1_SendNum(dht11_diag_stage);
            USART1_SendString(" idle=");
            USART1_SendNum(dht11_diag_level);
            USART1_SendString(" raw=");
            USART1_SendNum(dht11_diag_raw[0]); USART1_SendString(",");
            USART1_SendNum(dht11_diag_raw[1]); USART1_SendString(",");
            USART1_SendNum(dht11_diag_raw[2]); USART1_SendString(",");
            USART1_SendNum(dht11_diag_raw[3]); USART1_SendString(",");
            USART1_SendNum(dht11_diag_raw[4]);
            USART1_SendString("\r\n");
        }

        DHT11_Delay_ms(DHT11_REPORT_INTERVAL_MS);
    }
#endif
}
