/**
 * @file    beep.c
 * @brief   有源蜂鸣器驱动（PA8，高电平响）—— 不使用定时器
 */

#include "beep.h"

void BEEP_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);

    /* 先预置低电平（静音），再设为推挽输出，避免初始化瞬间误响 */
    GPIO_ResetBits(GPIOA, GPIO_Pin_8);

    GPIO_InitStructure.GPIO_Pin   = GPIO_Pin_8;
    GPIO_InitStructure.GPIO_Mode  = GPIO_Mode_Out_PP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &GPIO_InitStructure);

    BEEP_OFF();
}
