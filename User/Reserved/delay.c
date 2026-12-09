/**
 * @file    delay.c
 * @brief   基于 SysTick 的精确延时（轮询方式，不占用中断）
 *
 * SysTick 时钟源选择 HCLK/8。系统时钟 72MHz 时为 9MHz，
 * 即 1us 对应 9 个 SysTick 时钟周期。
 */

#include "delay.h"

static uint8_t fac_us = 0;   /* 1us 对应的 SysTick 计数值 */

void delay_init(void)
{
    /* 关闭 SysTick，禁止其中断，选择时钟源 HCLK/8 */
    SysTick->CTRL &= ~(SysTick_CTRL_ENABLE_Msk | SysTick_CTRL_TICKINT_Msk |
                       SysTick_CTRL_CLKSOURCE_Msk);

    /* SystemCoreClock 由 system_stm32f10x.c 在 SystemInit() 中设定 */
    fac_us = (uint8_t)(SystemCoreClock / 8000000UL);
}

/**
 * @brief  微秒级延时
 * @note   最大约 1864us（72MHz 时 LOAD 为 24 位寄存器）
 */
void delay_us(uint32_t nus)
{
    uint32_t temp;

    SysTick->LOAD = nus * fac_us;
    SysTick->VAL  = 0x00;
    SysTick->CTRL |= SysTick_CTRL_ENABLE_Msk;          /* 启动倒计时 */

    do {
        temp = SysTick->CTRL;
    } while ((temp & SysTick_CTRL_ENABLE_Msk) && !(temp & SysTick_CTRL_COUNTFLAG_Msk));

    SysTick->CTRL &= ~SysTick_CTRL_ENABLE_Msk;         /* 关闭计数器 */
    SysTick->VAL  = 0x00;
}

/**
 * @brief  毫秒级延时（分段调用 delay_us，避免 LOAD 溢出）
 */
void delay_ms(uint16_t nms)
{
    while (nms >= 1000) {
        delay_us(1000000UL);
        nms -= 1000;
    }
    if (nms) {
        delay_us((uint32_t)nms * 1000UL);
    }
}
