/**
 * @file    led.c
 * @brief   野火指南者 STM32F103ZE RGB 三色 LED 驱动
 *
 * 硬件连接：共阳极接 3V3，阴极分别经限流电阻接 PB5(红)/PB0(绿)/PB1(蓝)
 *   输出 0：LED 亮（低电平有效）
 *   输出 1：LED 灭
 */

#include "led.h"

void LED_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;

    /* 开启 GPIOB 时钟 */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);

    /* 先预置输出高电平（全灭），再设为推挽输出，
       避免初始化瞬间引脚为低导致 LED 误亮 */
    GPIO_SetBits(GPIOB, GPIO_Pin_5 | GPIO_Pin_0 | GPIO_Pin_1);

    /* PB5 / PB0 / PB1 推挽输出，50MHz */
    GPIO_InitStructure.GPIO_Pin   = GPIO_Pin_5 | GPIO_Pin_0 | GPIO_Pin_1;
    GPIO_InitStructure.GPIO_Mode  = GPIO_Mode_Out_PP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOB, &GPIO_InitStructure);

    /* 上电默认全灭：输出 1 */
    LED_OFF();
}
