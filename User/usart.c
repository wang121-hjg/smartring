/**
 * @file    usart.c
 * @brief   USART1 串口回显驱动（115200-8-N-1，接收中断）
 *
 *   电脑发一个字符 -> 单片机原样回发一个字符。
 *   中断入口 USART1_IRQHandler 放在 stm32f10x_it.c，转调本文件的 USART1_Handler。
 */

#include "usart.h"

/**
 * @brief  USART1 初始化：PA9=TX(复用推挽)，PA10=RX(浮空输入)
 *         115200-8-N-1，开启接收中断(RXNE)，收到字符就进中断回显
 * @note   直接操作寄存器，不依赖 stm32f10x_usart.c，
 *         因此不需要往 Keil 工程里添加任何新文件。
 */
void USART1_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;
    NVIC_InitTypeDef NVIC_InitStructure;

    /* ① 开时钟：USART1 与 GPIOA 都在 APB2 上 */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1 | RCC_APB2Periph_GPIOA, ENABLE);

    /* ② PA9 -> TX：复用推挽输出（由 USART 外设接管引脚） */
    GPIO_InitStructure.GPIO_Pin   = GPIO_Pin_9;
    GPIO_InitStructure.GPIO_Mode  = GPIO_Mode_AF_PP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &GPIO_InitStructure);

    /* ③ PA10 -> RX：浮空输入（电平由外部 CH340G 决定，不加上下拉） */
    GPIO_InitStructure.GPIO_Pin  = GPIO_Pin_10;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &GPIO_InitStructure);

    /* ④ 波特率寄存器 BRR = PCLK2 / 波特率
     *    PCLK2 = SystemCoreClock = 72MHz，72MHz / 115200 = 625 = 0x271
     *    （其中高 12 位是整数 39，低 4 位是小数 1） */
    USART1->BRR = (uint16_t)(SystemCoreClock / USART1_BAUDRATE);

    /* ⑤ 控制寄存器：先关 USART，配置好再开
     *    CR2/CR3 保持复位值 0：1 位停止位、无校验、无硬件流控 */
    USART1->CR1 = 0;
    USART1->CR2 = 0;
    USART1->CR3 = 0;
    /* CR1：UE(使能) + TE(发送使能) + RE(接收使能) + RXNEIE(接收中断使能) */
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;

    /* ⑥ NVIC：使能 USART1 中断通道
     *    抢占优先级 2，比 K1(0)、K2(1) 都低，保证按键优先响应
     *    （优先级分组 2 已在 KEY_Init() 里设过） */
    NVIC_InitStructure.NVIC_IRQChannel                   = USART1_IRQn;
    NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 2;
    NVIC_InitStructure.NVIC_IRQChannelSubPriority        = 0;
    NVIC_InitStructure.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&NVIC_InitStructure);
}

/**
 * @brief  USART1 发送字符串（上电/复位后发一句提示，用来确认串口是否正常）
 */
void USART1_SendString(const char *str)
{
    while (*str != '\0') {
        /* 等发送寄存器空 */
        while (!(USART1->SR & USART_SR_TXE)) {
        }
        USART1->DR = (uint16_t)*str;
        str++;
    }
}

/**
 * @brief  USART1 接收处理：收到一个字符就原样发回（回显）
 * @note   由 stm32f10x_it.c 里的 USART1_IRQHandler 转调
 */
void USART1_Handler(void)
{
    uint16_t ch;

    /* 判断是不是「接收数据寄存器非空」引起的中断 */
    if (USART1->SR & USART_SR_RXNE) {
        /* 读 DR 会同时把 RXNE 标志清掉（不用手动清） */
        ch = (uint16_t)(USART1->DR & (uint16_t)0x01FF);

        /* 等发送寄存器空，再写 DR 把字符原样发回电脑 */
        while (!(USART1->SR & USART_SR_TXE)) {
            /* 空等，波特率 115200 时几乎瞬间就好 */
        }
        USART1->DR = ch;
    }
}
