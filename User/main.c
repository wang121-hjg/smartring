/**
 * @file    main.c
 * @brief   野火指南者 STM32F103ZE 蜂鸣器「短短长」提示音
 *
 * 硬件：BEEP -> PA8，低电平响、高电平静音（见 beep.h）
 * 节奏：短鸣 - 短鸣 - 长鸣 - 停顿，循环播放
 */

#include "stm32f10x.h"
#include "beep.h"
#include "delay.h"

/* ===== 节奏参数（单位：毫秒，可自行修改）===== */
#define BEEP_SHORT_MS   120     /* 短音持续时间 */
#define BEEP_LONG_MS    500     /* 长音持续时间 */
#define BEEP_GAP_MS     150     /* 每声之间的间隔 */
#define BEEP_PAUSE_MS   800     /* 一轮「短短长」结束后的停顿 */

/*
 * 如果你的板载蜂鸣器是「无源」的（给直流只"嗒"一声、不持续响），
 * 把下面这行的 0 改成 1，改用约 2kHz 方波驱动即可响。
 * 有源蜂鸣器保持 0 即可（声音更干净）。
 */
#define BEEP_USE_SQUARE_WAVE   0

/**
 * @brief  响一声然后静音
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
    BEEP_ON();              /* PA8 = 0，蜂鸣器响（低电平有效） */
    delay_ms(on_ms);
    BEEP_OFF();             /* PA8 = 1，蜂鸣器静音 */
#endif
    delay_ms(BEEP_GAP_MS);
}

int main(void)
{
    delay_init();
    BEEP_Init();            /* PA8 推挽输出，上电默认静音 */

    while (1) {
        Beep_Tone(BEEP_SHORT_MS);   /* 短 */
        Beep_Tone(BEEP_SHORT_MS);   /* 短 */
        Beep_Tone(BEEP_LONG_MS);    /* 长 */
        delay_ms(BEEP_PAUSE_MS);    /* 停顿，然后重复 */
    }
}

/* 单独测试「响 / 静音」时，可把 main 循环临时改成：
 *   while (1) { BEEP_ON(); }     // 一直响
 *   while (1) { BEEP_OFF(); }    // 一直静音
 */
