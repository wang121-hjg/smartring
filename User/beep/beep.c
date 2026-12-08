/**
 * @file    beep.c
 * @brief   野火指南者 STM32F103ZE 蜂鸣器驱动 (BEEP -> PA8)
 *
 * 硬件连接：PA8 -> R18 -> Q4(PNP, 基极上拉 3V3) -> 蜂鸣器 -> 3V3
 *   输出 0：Q4 导通，蜂鸣器响
 *   输出 1：Q4 截止，蜂鸣器静音
 */

#include "beep.h"

void BEEP_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;

    /* 开启 GPIOA 时钟 */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);

    /* 先预置输出高电平（静音），再设为推挽输出，
       避免初始化瞬间 PA8 为低导致蜂鸣器误响 */
    GPIO_SetBits(GPIOA, GPIO_Pin_8);

    /* PA8 推挽输出，50MHz */
    GPIO_InitStructure.GPIO_Pin   = GPIO_Pin_8;
    GPIO_InitStructure.GPIO_Mode  = GPIO_Mode_Out_PP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &GPIO_InitStructure);

    /* 上电默认静音：输出 1 */
    BEEP_OFF();
}
