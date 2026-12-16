/**
 * @file    usart.c
 * @brief   USART1 串口回显驱动（115200-8-N-1，接收中断）
 *
 *   电脑发一串字符 -> 单片机只回发这一串的最后一个字符（发 "12" 回 "2"），
 *   并按该字符执行命令：'1'灯亮 '2'灯灭 '3'蜂鸣器响 '4'蜂鸣器灭。
 *   用串口空闲中断(IDLE)判断一串字符结束：连续字节只缓存最后一个，
 *   线路空闲后执行命令并把缓存的那个字符回发出去。
 *   中断入口 USART1_IRQHandler 放在 stm32f10x_it.c，转调本文件的 USART1_Handler。
 */

#include "usart.h"
#include "key.h"

/* 中断与主循环共享：缓存本帧收到的最后一个字符，需 volatile */
static volatile char s_last_ch = 0;

/**
 * @brief  USART1 初始化：PA9=TX(复用推挽)，PA10=RX(浮空输入)
 *         115200-8-N-1，开启接收中断(RXNE)+空闲中断(IDLE)，发一串只回最后一个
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
    /* CR1：UE + TE + RE + RXNEIE(收到字节中断) + IDLEIE(一帧结束中断) */
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE |
                  USART_CR1_RXNEIE | USART_CR1_IDLEIE;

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
 * @brief  USART1 发送十进制无符号整数（不带前导零）
 * @note   温湿度数值上报用，不依赖 printf/sprintf，不增加代码体积
 */
void USART1_SendNum(uint16_t num)
{
    char     buf[6];
    uint8_t  i = 0;

    if (num == 0U) {
        while (!(USART1->SR & USART_SR_TXE)) {
        }
        USART1->DR = (uint16_t)'0';
        return;
    }

    while (num > 0U) {
        buf[i++] = (char)('0' + (num % 10U));   /* 先存个位，倒序输出 */
        num /= 10U;
    }
    while (i > 0U) {
        while (!(USART1->SR & USART_SR_TXE)) {
        }
        USART1->DR = (uint16_t)buf[--i];
    }
}

/**
 * @brief  USART1 接收处理：收到一串字符，只回发最后一个（发 "12" -> "2"）
 * @note   由 stm32f10x_it.c 里的 USART1_IRQHandler 转调
 *         原理：RXNE 每收到一个字节只存进 s_last_ch（覆盖旧的），不马上发；
 *               IDLE 表示这一串发完了（线路空闲），此时才把最后一个发出去。
 */
void USART1_Handler(void)
{
    /* ① 收到一个字节：只缓存，不回发。后到的覆盖先到的，最终只剩最后一个 */
    if (USART1->SR & USART_SR_RXNE) {
        /* 读 DR 会同时把 RXNE 标志清掉（不用手动清） */
        /* 取低 8 位（8 位数据位），存进 char 型变量 */
        s_last_ch = (char)(USART1->DR & (uint16_t)0x00FF);
    }

    /* ② 线路空闲 = 这一串字符发完了，把缓存的最后一个字符发回电脑 */
    if (USART1->SR & USART_SR_IDLE) {
        volatile uint16_t tmp;
        tmp = USART1->SR;        /* 先读 SR */
        tmp = USART1->DR;        /* 再读 DR，两步才能清掉 IDLE 标志 */
        (void)tmp;

        /* 先执行串口命令：'1'灯亮 / '2'灯灭 / '3'蜂鸣器响 / '4'蜂鸣器灭 */
        KEY_ExecuteCmd(s_last_ch);

        /* 等发送寄存器空，再把最后一个字符原样回显出去 */
        while (!(USART1->SR & USART_SR_TXE)) {
        }
        USART1->DR = (uint16_t)s_last_ch;
    }
}
