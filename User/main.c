/**
 * @file    main.c
 * @brief   FreeRTOS 版本入口：只做「硬件初始化 + 创建主任务 + 启动调度器」
 *
 * 硬件（与原理图一致）：
 *   LCD  : FSMC NE1/A16，RESET=PE1，BL=PD12  （见 野火_指南者原理图_2020-05-06.pdf 第5页）
 *   触摸 : XPT2046  DCLK=PE0  DIN=PE2  DOUT=PE3  CS#=PD13  PENIRQ=PE4
 *   K1=PA0，K2=PC13，电容按键 T-PAD=PA1（可选扩展）
 *   BEEP=PA8，RGB LED=PB5/PB0/PB1
 *   DHT11 DATA=PE6，USART1 TX=PA9 / RX=PA10（115200-8-N-1）
 *   MPU6050：模拟 I2C，SCL=PB6，SDA=PB7（板上 4.7k 上拉到 3V3）
 *
 * 阶段开关见 app_task.h 的 APP_STAGE：
 *   1 = 只点亮 LCD 并显示英文/数字；2 = 加触摸按键；3 = 加 DHT11 上屏；4 = 分屏。
 *   答辩展示用 APP_STAGE=3：主界面同时显示温湿度 + 步数，触摸切到个人信息页。
 *
 * 【关键改动点：裸机 -> RTOS】
 *   裸机版 main() 里是一个 while(1) 大循环；RTOS 版没有业务循环：
 *     1) NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4)
 *     2) 各模块硬件初始化（只配外设，不跑业务）
 *     3) LCD/Touch 初始化 + 开机画面（调度器启动前画一次）
 *     4) LED_BootBlink() 红灯快闪 3 下，确认烧的是新固件
 *     5) App_CreateMainTask() 创建主任务（task.c），主任务再创建业务子任务
 *     6) vTaskStartScheduler() 启动调度器，此后 main 不再返回
 */

#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "task.h"
#include "app_task.h"
#include "LED_task.h"
#include "BEEP_task.h"
#include "KEY_task.h"
#include "UART_task.h"
#include "DHT11_task.h"
#include "ili9341.h"
#include "xpt2046.h"
#include "LCD_UI_task.h"
#include "MPU6050_task.h"

/* ---------------------------------------------------------------------------
 * 调度器启动前的裸机延时（此时 SysTick 还没被 FreeRTOS 配置，不能用 vTaskDelay）
 * ------------------------------------------------------------------------- */
static void LED_BootDelay(uint32_t ms)
{
    volatile uint32_t i, j;
    for (i = 0U; i < ms; i++) {
        for (j = 0U; j < 8000U; j++) {
            __NOP();
        }
    }
}

static void LED_BootBlink(void)
{
    uint8_t n;
    for (n = 0U; n < 3U; n++) {
        LED_RED();             /* 低电平点亮 */
        LED_BootDelay(100U);
        LED_OFF();
        LED_BootDelay(100U);
    }
}

/**
 * @brief  通过串口打印 LCD 控制器 ID（十六进制），排查屏幕型号用
 *        0x9341 = ILI9341，0x7789 = ST7789V，0x0000 = 读取失败
 */
static void UART_PrintLcdId(uint16_t id)
{
    static const char hex[] = "0123456789ABCDEF";
    uint8_t i;

    UART_Task_SendString("LCD ID = 0x");
    for (i = 0U; i < 4U; i++) {
        UART_Task_SendChar(hex[(id >> (12U - i * 4U)) & 0x0FU]);
    }
    UART_Task_SendString("\r\n");
}

int main(void)
{
    /* FreeRTOS Cortex-M3 要求：4 位优先级全部作为抢占优先级 */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);

    /* ---------- 硬件初始化（只配外设，业务全在任务里） ---------- */
    LED_Task_Init();
    BEEP_Task_Init();
    KEY_Task_Init();
    UART_Task_Init();
    DHT11_Task_Init();
    MPU6050_Task_Init();     /* PB6=SCL / PB7=SDA，开漏 + 上拉 */

    /* ---------- 阶段1：LCD 初始化 + 纯英文/数字开机画面 ---------- */
    ILI9341_Init();
    ILI9341_Fill(0U, 0U, (uint16_t)(LCD_W - 1U), 319U, BLACK); /* 清到 319 行，消除底部噪声 */
    UART_PrintLcdId(ILI9341_Get_LCDID());   /* 串口打印屏幕控制器型号 */

#if (APP_STAGE >= 2)
    /* ---------- 阶段2：XPT2046 触摸 + UI 界面 ---------- */
    XPT2046_Init();
#endif

    /* 开机画面由 UI 模块统一绘制：
     * 阶段1 -> 只有一张"LCD OK / ABCD / 0123456789"测试页；
     * 阶段2+ -> 在此基础上叠加 back/abort 按键和分区。 */
    LCD_UI_Task_Init();

    /* ---------- 上电自检：红灯快闪 3 下 ---------- */
    LED_BootBlink();

    /* ---------- 创建主任务（主任务负责创建业务子任务） ---------- */
    App_CreateMainTask();

    /* ---------- 启动调度器 ---------- */
    vTaskStartScheduler();

    /* 只有堆内存不足、调度器启动失败时才会走到这里 */
    for (;;) {
    }
}
