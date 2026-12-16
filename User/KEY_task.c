/**
 * @file    KEY_task.c
 * @brief   按键 —— 硬件驱动 + FreeRTOS 子任务（EXTI 中断 + 任务通知）
 *
 * 硬件：K1 = PA0，K2 = PC13，按下为高电平（外部 4.7k 下拉）
 *
 * 【关键改动点：裸机 -> RTOS】
 *   1) 裸机版在 EXTI 中断里直接写 LED / 蜂鸣器 GPIO（中断里跑业务）。
 *   2) RTOS 版：EXTI 中断保留，但 ISR 只做一件事 —— 清中断标志 +
 *      xTaskNotifyFromISR() 给 KEY 任务发一个通知位，然后立刻返回。
 *      消抖和命令投递都在 KEY_Task_Entry 里做，KEY 任务再往
 *      LED / BEEP 队列发命令，不直接碰外设。
 *   3) SysTick 归 FreeRTOS 所有，换色由 LED 任务自己管（裸机版是 SysTick 1ms 中断）。
 *
 * 【V2.3 修复：按键"反应慢 / 不灵敏"】
 *   V2.1/V2.2 把 EXTI 删掉改成「每 10ms 轮询」，时间片正好也是 10ms：
 *     ① 按下要等下一次轮询才被发现                -> 最坏 10ms
 *     ② KEY 与 LED / BEEP 同优先级，投递命令后不抢占 -> 再最坏 10ms
 *   合计最坏 20ms+，比裸机版（中断直写，微秒级）明显退步。
 *   现在恢复 EXTI + 任务通知：按下瞬间 ISR 就唤醒 KEY 任务，
 *   KEY 任务投递命令后自己立刻阻塞，LED / BEEP 任务随即运行 —— 响应回到微秒级。
 *
 *   响应链路（按下 K1 为例）：
 *     PA0 上升沿 -> EXTI0_IRQHandler -> KEY_Task_NotifyFromISR(KEY1_NOTIFY_BIT)
 *       -> KEY 任务立刻就绪 -> xQueueSend(g_led_cmd_queue, LED_CMD_TOGGLE)
 *       -> KEY 任务阻塞回通知上 -> LED 任务被唤醒 -> LED_HandleCmd() 写 GPIO
 */

#include "KEY_task.h"
#include "app_task.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

/* 诊断计数：串口 '5' 状态命令会打印，用来确认按键有没有被检测到 */
volatile uint32_t key1_press_cnt = 0UL;
volatile uint32_t key2_press_cnt = 0UL;

/* KEY 任务句柄：ISR 要用它发通知。主任务创建任务后通过 KEY_Task_BindHandle() 交过来 */
static TaskHandle_t s_key_handle = NULL;

/**
 * @brief  主任务把 KEY 任务句柄交给驱动
 * @note   句柄为 NULL 时 ISR 会直接丢弃通知，不会崩。
 */
void KEY_Task_BindHandle(TaskHandle_t handle)
{
    s_key_handle = handle;
}

/**
 * @brief  按键硬件初始化（main.c 调用）
 * @note   GPIO + AFIO + EXTI + NVIC，配置与裸机版完全一致（上升沿触发），
 *         只是 NVIC 优先级必须 >= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY(5)，
 *         因为 ISR 里要调用 FromISR API。
 */
void KEY_Task_Init(void)
{
    GPIO_InitTypeDef gpio;
    NVIC_InitTypeDef nvic;

    /* ---- 1. 时钟：GPIOA / GPIOC 用于按键，AFIO 用于 EXTI 线映射 ---- */
    RCC_APB2PeriphClockCmd(KEY1_GPIO_CLK | KEY2_GPIO_CLK | RCC_APB2Periph_AFIO, ENABLE);

    /* ---- 2. GPIO：浮空输入（外部已有 4.7K 下拉到 GND） ---- */
    gpio.GPIO_Mode  = GPIO_Mode_IN_FLOATING;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;

    gpio.GPIO_Pin = KEY1_GPIO_PIN;
    GPIO_Init(KEY1_GPIO_PORT, &gpio);

    gpio.GPIO_Pin = KEY2_GPIO_PIN;
    GPIO_Init(KEY2_GPIO_PORT, &gpio);

    /* ---- 3. AFIO：选择 EXTI 输入源（与裸机版一致）
     *   EXTICR[0] 的 bit[3:0] 对应 EXTI0 ，0000 = PA0
     *   EXTICR[3] 的 bit[7:4] 对应 EXTI13，0010 = PC13 */
    AFIO->EXTICR[0] &= ~((uint32_t)0x0F << 0);
    AFIO->EXTICR[3] &= ~((uint32_t)0x0F << 4);
    AFIO->EXTICR[3] |=  ((uint32_t)0x02 << 4);

    /* ---- 4. EXTI：上升沿触发（按下由 0 变 1），使能中断 ---- */
    EXTI->RTSR |=  KEY_EXTI_LINE_MASK;
    EXTI->FTSR &= ~KEY_EXTI_LINE_MASK;
    EXTI->EMR  &= ~KEY_EXTI_LINE_MASK;
    EXTI->PR    =  KEY_EXTI_LINE_MASK;   /* 先清掉残留标志 */
    EXTI->IMR  |=  KEY_EXTI_LINE_MASK;

    /* ---- 5. NVIC：使能两个中断通道 ----
     *   优先级数值必须 >= 5（数值越小优先级越高），
     *   否则在 ISR 里调用 xTaskNotifyFromISR 会触发 configASSERT。 */
    nvic.NVIC_IRQChannelCmd         = ENABLE;
    nvic.NVIC_IRQChannelSubPriority = 0;
    nvic.NVIC_IRQChannelPreemptionPriority = configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY;

    nvic.NVIC_IRQChannel = KEY1_EXTI_IRQn;
    NVIC_Init(&nvic);

    nvic.NVIC_IRQChannel = KEY2_EXTI_IRQn;
    NVIC_Init(&nvic);
}

/**
 * @brief  EXTI 中断里调用：只给 KEY 任务发通知，不做任何业务
 * @param  bit  KEY1_NOTIFY_BIT / KEY2_NOTIFY_BIT
 * @note   由 stm32f10x_it.c 的 EXTI0_IRQHandler / EXTI15_10_IRQHandler 转调。
 *         中断标志的清除由调用方（中断入口）完成。
 */
void KEY_Task_NotifyFromISR(uint32_t bit)
{
    BaseType_t higher_priority_woken = pdFALSE;

    if (s_key_handle != NULL) {
        (void)xTaskNotifyFromISR(s_key_handle, bit, eSetBits, &higher_priority_woken);
        /* 若唤醒了更高优先级任务，中断退出时立即切换 */
        portYIELD_FROM_ISR(higher_priority_woken);
    }
}

/**
 * @brief  KEY 子任务：只负责「等按键事件 -> 消抖 -> 往队列发命令」
 * @note   K1 -> LED 七色循环开关；K2 -> 蜂鸣器响/停翻转（与裸机行为一致）
 *
 *         阻塞策略：
 *           - 两个键都空闲  -> xTaskNotifyWait(portMAX_DELAY) 完全阻塞，不占 CPU
 *           - 有键按着未松  -> xTaskNotifyWait(10ms) 轮询确认松手
 */
void KEY_Task_Entry(void *pvParameters)
{
    uint8_t k1_armed   = 1U;     /* 1 = 允许触发，0 = 已触发、等待松手 */
    uint8_t k2_armed   = 1U;
    TickType_t k1_rel_tick = 0U; /* 最近一次读到高电平的 tick（用于按时间判松手） */
    TickType_t k2_rel_tick = 0U;
    TickType_t now;
    uint32_t bits = 0UL;
    uint8_t cmd;
    TickType_t wait;

    (void)pvParameters;

    for (;;) {
        /* 两键都空闲时无限期阻塞；否则每 10ms 醒一次确认松手 */
        wait = ((k1_armed != 0U) && (k2_armed != 0U)) ? portMAX_DELAY
                                                       : pdMS_TO_TICKS(KEY_POLL_MS);

        /* 等中断通知；退出时清掉所有位，避免抖动残留的旧通知被重复处理 */
        if (xTaskNotifyWait(0UL, 0xFFFFFFFFUL, &bits, wait) != pdTRUE) {
            bits = 0UL;
        }

        now = xTaskGetTickCount();

        /* ---------------- K1：按下瞬间就发命令，不等消抖 ---------------- */
        if ((bits & KEY1_NOTIFY_BIT) != 0UL) {
            if ((k1_armed != 0U) && (KEY1_PRESSED() != 0U)) {
                k1_armed    = 0U;        /* 立刻失能：后续抖动通知全部忽略 */
                k1_rel_tick = now;
                key1_press_cnt++;
                cmd = LED_CMD_TOGGLE;    /* 由 LED 任务决定开还是关 */
                (void)xQueueSend(g_led_cmd_queue, &cmd, 0);
            }
        }

        /* ---------------- K2：同上 ---------------- */
        if ((bits & KEY2_NOTIFY_BIT) != 0UL) {
            if ((k2_armed != 0U) && (KEY2_PRESSED() != 0U)) {
                k2_armed    = 0U;
                k2_rel_tick = now;
                key2_press_cnt++;
                cmd = BEEP_CMD_TOGGLE;   /* 翻转蜂鸣器 */
                (void)xQueueSend(g_beep_cmd_queue, &cmd, 0);
            }
        }

        /* ---------------- 松手确认 ----------------
         * 按「时间」判定而不是按采样次数：改成中断后，抖动会让任务被反复
         * 提前唤醒，按次数计会被骗过（几次抖动唤醒就凑够"2 次低电平"）。
         * 规则：只要还读到高电平就刷新基准时刻；持续低电平满 20ms 才重新武装。 */
        if (k1_armed == 0U) {
            if (KEY1_PRESSED() != 0U) {
                k1_rel_tick = now;       /* 还没松干净 / 又抖了一下 */
            } else if ((now - k1_rel_tick) >= pdMS_TO_TICKS(KEY_RELEASE_MS)) {
                k1_armed = 1U;           /* 稳定低 20ms：确认已松手 */
            }
        }

        if (k2_armed == 0U) {
            if (KEY2_PRESSED() != 0U) {
                k2_rel_tick = now;
            } else if ((now - k2_rel_tick) >= pdMS_TO_TICKS(KEY_RELEASE_MS)) {
                k2_armed = 1U;
            }
        }
    }
}
