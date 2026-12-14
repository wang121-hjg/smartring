/**
 * @file    led.c
 * @brief   RGB 三色 LED 驱动（PB5/PB0/PB1，低电平点亮）—— 保留备用
 *
 * 当前 main.c 不调用本模块；以后需要 7 色循环时包含 led.h 并调用 LED_Init()
 * 及 LED_RED()/LED_YELLOW() 等宏即可。
 */

#include "led.h"

void LED_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);

    /* 先预置高电平（全灭），再设为推挽输出，避免初始化瞬间误亮 */
    GPIO_SetBits(GPIOB, GPIO_Pin_5 | GPIO_Pin_0 | GPIO_Pin_1);

    GPIO_InitStructure.GPIO_Pin   = GPIO_Pin_5 | GPIO_Pin_0 | GPIO_Pin_1;
    GPIO_InitStructure.GPIO_Mode  = GPIO_Mode_Out_PP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOB, &GPIO_InitStructure);

    LED_OFF();
}
