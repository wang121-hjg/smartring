/**
 * @file    main.c
 * @brief   野火指南者 STM32F103ZE —— RGB 三色灯循环 + 蜂鸣器开机响一声
 *
 * 硬件：
 *   LED_R -> PB5，LED_G -> PB0，LED_B -> PB1（共阳极，低电平点亮，见 led.h）
 *   BEEP  -> PA8，高电平响、低电平静音（见 beep.h）
 *
 * 现象：上电蜂鸣器"嘀"一声，随后 红→绿→蓝→黄→青→品红→白 循环点亮，
 *       蜂鸣器不再响。混合色由三原色同时点亮得到（见 led.h）。
 */

#include "stm32f10x.h"
#include "beep.h"
#include "delay.h"
#include "led.h"

/* ===== 参数（单位：毫秒，可自行修改）===== */
#define BEEP_ONCE_MS     100     /* 开机那一声"嘀"的时长 */
#define LED_COLOR_MS     500     /* 每种颜色点亮的时长 */

/*
 * 如果你的板载蜂鸣器是「无源」的（给直流只"嗒"一声、不持续响），
 * 把下面这行的 0 改成 1，改用约 2kHz 方波驱动即可响。
 * 有源蜂鸣器保持 0 即可（声音更干净）。
 */
#define BEEP_USE_SQUARE_WAVE   0

/**
 * @brief  蜂鸣器响一声（本次程序只在开机时调用一次）
 * @param  on_ms 响的持续时间（毫秒）
 */
static void Beep_Tone(uint16_t on_ms)
{
#if BEEP_USE_SQUARE_WAVE
    /* 方波模式：每 250us 翻转一次，约 2kHz，兼容无源蜂鸣器 */
    uint16_t i;
    for (i = 0; i < on_ms * 2; i++) {
        BEEP_ON();
        delay_us(250);
        BEEP_OFF();
        delay_us(250);
    }
#else
    BEEP_ON();              /* PA8 = 1，蜂鸣器响（高电平有效） */
    delay_ms(on_ms);
    BEEP_OFF();             /* PA8 = 0，蜂鸣器静音 */
#endif
}

int main(void)
{
    delay_init();           /* 延时初始化（SysTick），后面 delay_ms 才能用 */
    BEEP_Init();            /* 蜂鸣器 PA8 初始化，上电默认静音 */
    LED_Init();             /* RGB 灯 PB5/PB0/PB1 初始化，上电默认全灭 */

    Beep_Tone(BEEP_ONCE_MS);/* 开机"嘀"一声，之后不再调用 -> 只响一次 */

    while (1) {
        /* 三原色 */
        LED_RED();          delay_ms(LED_COLOR_MS);   /* 红 */
        LED_GREEN();        delay_ms(LED_COLOR_MS);   /* 绿 */
        LED_BLUE();         delay_ms(LED_COLOR_MS);   /* 蓝 */

        /* 混合色（两个或三个 LED 同时亮） */
        LED_YELLOW();       delay_ms(LED_COLOR_MS);   /* 黄 = 红+绿 */
        LED_CYAN();         delay_ms(LED_COLOR_MS);   /* 青 = 绿+蓝 */
        LED_MAGENTA();      delay_ms(LED_COLOR_MS);   /* 品红 = 红+蓝 */
        LED_WHITE();        delay_ms(LED_COLOR_MS);   /* 白 = 红+绿+蓝 */
    }

    /* 想让蜂鸣器在每次换色时也响一声？把下面一行放进 while 循环即可：
     *   Beep_Tone(50);
     * 颜色宏都在 led.h 里：LED_COLOR(r,g,b) 传 1=亮 0=灭，可自由组合。
     */
}
