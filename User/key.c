/**
 * @file    key.c
 * @brief   K1(PA0) / K2(PC13) 按键驱动 —— EXTI + NVIC 中断方式
 *
 *   K1 -> EXTI_Line0  -> EXTI0_IRQn      按一下启动七色自动循环，再按停止
 *   K2 -> EXTI_Line13 -> EXTI15_10_IRQn  按一下蜂鸣器响、再按一下不响
 *
 * 工程化说明：
 *   - 本文件只放「业务逻辑」：GPIO/EXTI/NVIC 初始化 + 两个中断处理函数
 *     KEY1_EXTI_Handler / KEY2_EXTI_Handler + 主循环换色任务。
 *   - 中断「入口」函数（EXTI0_IRQHandler / EXTI15_10_IRQHandler）统一放在
 *     stm32f10x_it.c，里面只转调本文件的 Handler，职责清晰、便于查找。
 *   - EXTI 用寄存器直接配置，不依赖 stm32f10x_exti.c。
 */

#include "key.h"
#include "beep.h"
#include "led.h"

#define KEY_EXTI_LINE_MASK   ((uint32_t)(KEY1_EXTI_LINE | KEY2_EXTI_LINE))

/* 中断与主循环共享的状态，必须加 volatile */
static volatile uint8_t s_color_idx  = 0;   /* 0~6：当前颜色序号 */
static volatile uint8_t s_auto_cycle = 0;   /* 0 = 自动循环关，1 = 开 */
static volatile uint8_t s_beep_on    = 0;   /* 0 = 静音，1 = 响 */

/**
 * @brief  纯软件延时（空循环），用于中断消抖和自动循环换色
 */
static void Key_SoftDelay(uint32_t cnt)
{
    volatile uint32_t i;
    for (i = 0; i < cnt; i++) {
        /* 空循环 */
    }
}

/**
 * @brief  按序号输出一种颜色（红→绿→蓝→黄→青→品红→白）
 */
static void LED_ShowColor(uint8_t idx)
{
    switch (idx) {
        case 0: LED_RED();     break;  /* 红 */
        case 1: LED_GREEN();   break;  /* 绿 */
        case 2: LED_BLUE();    break;  /* 蓝 */
        case 3: LED_YELLOW();  break;  /* 黄 */
        case 4: LED_CYAN();    break;  /* 青 */
        case 5: LED_MAGENTA(); break;  /* 品红 */
        default: LED_WHITE();  break;  /* 白 */
    }
}

/**
 * @brief  初始化 K1/K2 的 GPIO、EXTI 和 NVIC，以及 LED/蜂鸣器
 */
void KEY_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;
    NVIC_InitTypeDef NVIC_InitStructure;

    /* ---- 1. 时钟：GPIOA/GPIOC 用于按键，AFIO 用于 EXTI 线映射 ---- */
    RCC_APB2PeriphClockCmd(KEY1_GPIO_CLK | KEY2_GPIO_CLK | RCC_APB2Periph_AFIO, ENABLE);

    /* ---- 2. GPIO：浮空输入（外部已有 4.7K 下拉到 GND） ---- */
    GPIO_InitStructure.GPIO_Mode  = GPIO_Mode_IN_FLOATING;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;

    GPIO_InitStructure.GPIO_Pin = KEY1_GPIO_PIN;
    GPIO_Init(KEY1_GPIO_PORT, &GPIO_InitStructure);

    GPIO_InitStructure.GPIO_Pin = KEY2_GPIO_PIN;
    GPIO_Init(KEY2_GPIO_PORT, &GPIO_InitStructure);

    /* ---- 3. AFIO：选择 EXTI 输入源 ----
       EXTICR[0] 的 bit[3:0] 对应 EXTI0，0000 = PA0；
       EXTICR[3] 的 bit[7:4] 对应 EXTI13，0010 = PC13。 */
    AFIO->EXTICR[0] &= ~((uint32_t)0x0F << 0);
    AFIO->EXTICR[3] &= ~((uint32_t)0x0F << 4);
    AFIO->EXTICR[3] |=  ((uint32_t)0x02 << 4);

    /* ---- 4. EXTI：上升沿触发（按键按下由 0 变 1），使能中断 ---- */
    EXTI->RTSR |= KEY_EXTI_LINE_MASK;
    EXTI->FTSR &= ~KEY_EXTI_LINE_MASK;
    EXTI->EMR  &= ~KEY_EXTI_LINE_MASK;
    EXTI->IMR  |= KEY_EXTI_LINE_MASK;
    EXTI->PR    = KEY_EXTI_LINE_MASK;   /* 先清掉残留标志 */

    /* ---- 5. NVIC：使能两个中断通道 ---- */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);

    NVIC_InitStructure.NVIC_IRQChannelCmd         = ENABLE;
    NVIC_InitStructure.NVIC_IRQChannelSubPriority = 0;

    NVIC_InitStructure.NVIC_IRQChannel = KEY1_EXTI_IRQn;
    NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 0;
    NVIC_Init(&NVIC_InitStructure);

    NVIC_InitStructure.NVIC_IRQChannel = KEY2_EXTI_IRQn;
    NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 1;
    NVIC_Init(&NVIC_InitStructure);

    /* ---- 6. 外设：上电默认灯灭、静音 ---- */
    BEEP_Init();
    LED_Init();
    BEEP_OFF();
    LED_OFF();
}

/**
 * @brief  K1 中断处理：启动 / 停止七色自动循环
 */
void KEY1_EXTI_Handler(void)
{
    if (EXTI->PR & KEY1_EXTI_LINE) {
        Key_SoftDelay(KEY_DEBOUNCE_CNT);      /* 软件消抖 */

        if (KEY1_PRESSED()) {
            s_auto_cycle = (uint8_t)!s_auto_cycle;   /* 按一下翻转开关 */
            if (s_auto_cycle) {
                s_color_idx = 0;                    /* 从头开始：红灯 */
                LED_ShowColor(s_color_idx);         /* 立刻亮，不必等主循环 */
            } else {
                LED_OFF();                          /* 停止时灭灯 */
            }
        }

        EXTI->PR = KEY1_EXTI_LINE;            /* 写 1 清标志 */
    }
}

/**
 * @brief  K2 中断处理：翻转蜂鸣器
 */
void KEY2_EXTI_Handler(void)
{
    if (EXTI->PR & KEY2_EXTI_LINE) {
        Key_SoftDelay(KEY_DEBOUNCE_CNT);      /* 软件消抖 */

        if (KEY2_PRESSED()) {
            s_beep_on = (uint8_t)!s_beep_on;
            if (s_beep_on) {
                BEEP_ON();                    /* 有源蜂鸣器：给高电平就响 */
            } else {
                BEEP_OFF();
            }
        }

        EXTI->PR = KEY2_EXTI_LINE;            /* 写 1 清标志 */
    }
}

/**
 * @brief  主循环调用：自动循环打开时，每隔一段时间切换到下一种颜色
 */
void KEY_ColorCycleTask(void)
{
    if (!s_auto_cycle) {
        return;
    }

    /* 注意：这里不能关中断延时，否则 K1/K2 就按不动了。
       但要防止"延时期间用户按了 K1 关灯，返回后这里又把灯点亮"，
       所以延时结束后必须关中断再确认一次状态。 */
    Key_SoftDelay(COLOR_CYCLE_DELAY);

    __disable_irq();                       /* 临界区：检查状态 + 换色，不允许被 K1 打断 */
    if (s_auto_cycle) {                    /* 若期间 K1 已关闭循环，就什么都不做 */
        s_color_idx = (uint8_t)((s_color_idx + 1) % 7);
        LED_ShowColor(s_color_idx);
    }
    __enable_irq();
}

/* 中断入口 EXTI0_IRQHandler / EXTI15_10_IRQHandler 已统一放到 stm32f10x_it.c，
   那里只做一件事：调用上面的 KEY1_EXTI_Handler / KEY2_EXTI_Handler。 */
