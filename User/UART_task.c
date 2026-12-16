/**
 * @file    UART_task.c
 * @brief   USART1 —— 硬件驱动 + 接收中断投递 + FreeRTOS 子任务
 *
 * 【关键改动点：裸机 -> RTOS】
 *   1) 中断瘦身：裸机版在 USART1_IRQHandler 里做"读字节 -> 解析命令 -> 回显 ->
 *      写 LED/蜂鸣器"，中断里跑了一大段业务；RTOS 版中断只调用
 *      xQueueSendFromISR() 投递一个 UART_Event_t 事件就返回。
 *   2) 中断优先级设为 5（= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY），
 *      这是 FreeRTOS 对 FromISR API 的硬性要求。
 *   3) DHT11 的上报也由本任务完成（DHT11 任务把结果投进同一个事件队列），
 *      串口发送天然被串行化，不会出现两处同时发数据。
 *
 * 【V2.1 修复：恢复裸机的"一帧只执行最后一个字符"】
 *   上一版改成"每收到一个字节就立刻回显 + 执行命令"，与裸机行为不一致，
 *   而且对 RX 引脚上的干扰非常敏感：只要线路上有噪声字节，LED 会被反复
 *   打回红灯、蜂鸣器会被反复翻转（表现为"只亮红色 / 蜂鸣器不灵敏"）。
 *   现在恢复裸机语义：
 *     RXNE  -> 只把字节缓存成"本帧最后一个字符"，不执行；
 *     IDLE  -> 线路空闲 = 这一帧结束，才执行命令并回显最后一个字符。
 *   这样噪声字节不会直接变成控制命令，上层功能表现与裸机版完全一致。
 */

#include "UART_task.h"
#include "app_task.h"
#include "DHT11_task.h"
#include "KEY_task.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "portable.h"      /* xPortGetFreeHeapSize() */

static QueueHandle_t s_event_queue = NULL;

/**
 * @brief  主任务把串口事件队列交给驱动（ISR 用它投递收到的字节）
 */
void UART_Task_BindQueue(QueueHandle_t q)
{
    s_event_queue = q;
}

/**
 * @brief  USART1 硬件初始化：PA9=TX，PA10=RX，115200-8-N-1
 *         开 RXNE（收到字节）+ IDLE（一帧结束）两个中断
 * @note   优先级分组 4 已在 main() 里设好（FreeRTOS 要求全部用抢占优先级）
 */
void UART_Task_Init(void)
{
    GPIO_InitTypeDef gpio;
    NVIC_InitTypeDef nvic;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1 | RCC_APB2Periph_GPIOA, ENABLE);

    gpio.GPIO_Pin   = GPIO_Pin_9;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio);

    gpio.GPIO_Pin  = GPIO_Pin_10;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &gpio);

    /* PCLK2 = 72MHz，72MHz / 115200 = 625 = 0x271 */
    USART1->BRR = (uint16_t)(SystemCoreClock / USART1_BAUDRATE);

    USART1->CR1 = 0;
    USART1->CR2 = 0;
    USART1->CR3 = 0;
    /* UE + TE + RE + RXNEIE(收到字节) + IDLEIE(一帧结束) —— 与裸机版一致 */
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE |
                  USART_CR1_RXNEIE | USART_CR1_IDLEIE;

    nvic.NVIC_IRQChannel                   = USART1_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY;
    nvic.NVIC_IRQChannelSubPriority        = 0;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic);
}

void UART_Task_SendChar(char ch)
{
    while (!(USART1->SR & USART_SR_TXE)) {
    }
    USART1->DR = (uint16_t)ch;
}

void UART_Task_SendString(const char *str)
{
    while (*str != '\0') {
        UART_Task_SendChar(*str);
        str++;
    }
}

void UART_Task_SendNum(uint16_t num)
{
    char buf[6];
    uint8_t i = 0U;

    if (num == 0U) {
        UART_Task_SendChar('0');
        return;
    }

    while (num > 0U) {
        buf[i] = (char)('0' + (num % 10U));
        i++;
        num /= 10U;
    }
    while (i > 0U) {
        i--;
        UART_Task_SendChar(buf[i]);
    }
}

/**
 * @brief  USART1 接收中断：只投递事件，不做业务
 * @note   由 stm32f10x_it.c 的 USART1_IRQHandler 转调
 */
void UART_Task_Handler(void)
{
    UART_Event_t ev;
    BaseType_t higher_priority_woken = pdFALSE;
    uint16_t sr;

    sr = USART1->SR;

    /* 溢出错误：读一次 DR 清标志，避免卡在持续中断 */
    if (sr & USART_SR_ORE) {
        (void)USART1->DR;
        sr = USART1->SR;
    }

    /* 收到一个字节：只投递，任务里只缓存不执行 */
    if (sr & USART_SR_RXNE) {
        ev.type = UART_EVT_RX;
        ev.ch   = (char)(USART1->DR & (uint16_t)0x00FF);
        ev.dht.status      = 0U;
        ev.dht.humidity    = 0U;
        ev.dht.temperature = 0U;

        if (s_event_queue != NULL) {
            (void)xQueueSendFromISR(s_event_queue, &ev, &higher_priority_woken);
        }
    }

    /* 线路空闲 = 一帧结束：SR 已在上面读过，这里读 DR 即可清 IDLE */
    if (sr & USART_SR_IDLE) {
        (void)USART1->DR;

        ev.type = UART_EVT_IDLE;
        ev.ch   = 0;
        ev.dht.status      = 0U;
        ev.dht.humidity    = 0U;
        ev.dht.temperature = 0U;

        if (s_event_queue != NULL) {
            (void)xQueueSendFromISR(s_event_queue, &ev, &higher_priority_woken);
        }
    }

    /* 若唤醒了更高优先级任务，中断退出时立即切换 */
    portYIELD_FROM_ISR(higher_priority_woken);
}

/* 把 DHT11 结果按裸机版同样的格式打印出来（功能表现不变） */
static void UART_ReportDHT(const DHT11_Result_t *result)
{
    if (result->status == DHT11_OK) {
        UART_Task_SendString("Temp: ");
        UART_Task_SendNum(result->temperature);
        UART_Task_SendString(" C  Hum: ");
        UART_Task_SendNum(result->humidity);
        UART_Task_SendString(" %\r\n");
    } else {
        UART_Task_SendString("DHT diag: st=");
        UART_Task_SendNum(result->status);
        UART_Task_SendString(" stage=");
        UART_Task_SendNum(dht11_diag_stage);
        UART_Task_SendString(" idle=");
        UART_Task_SendNum(dht11_diag_level);
        UART_Task_SendString(" raw=");
        UART_Task_SendNum(dht11_diag_raw[0]); UART_Task_SendString(",");
        UART_Task_SendNum(dht11_diag_raw[1]); UART_Task_SendString(",");
        UART_Task_SendNum(dht11_diag_raw[2]); UART_Task_SendString(",");
        UART_Task_SendNum(dht11_diag_raw[3]); UART_Task_SendString(",");
        UART_Task_SendNum(dht11_diag_raw[4]);
        UART_Task_SendString("\r\n");
    }
}

/* 运行状态自检（V2.1 新增的 '5' 命令）：用来确认时基 / 调度是否正常 */
static void UART_ReportStatus(void)
{
    uint32_t systick_hz;
    uint32_t tick_us;

    /* 反推当前一个节拍到底多长：SysTick 时钟源由 CTRL 的 CLKSOURCE(bit2) 决定 */
    systick_hz = ((SysTick->CTRL & (1UL << 2)) != 0UL) ? SystemCoreClock
                                                       : (SystemCoreClock / 8UL);
    tick_us = ((SysTick->LOAD + 1UL) * 1000000UL) / systick_hz;

    UART_Task_SendString("\r\n[status] tick=");
    UART_Task_SendNum((uint16_t)(xTaskGetTickCount() & 0xFFFFU));
    UART_Task_SendString(" tick_us=");           /* 正常应为 10000（=10ms） */
    UART_Task_SendNum((uint16_t)(tick_us & 0xFFFFU));
    UART_Task_SendString(" mhz=");
    UART_Task_SendNum((uint16_t)(SystemCoreClock / 1000000UL));
    UART_Task_SendString(" heap=");
    UART_Task_SendNum((uint16_t)(xPortGetFreeHeapSize() & 0xFFFFU));
    UART_Task_SendString(" dht_read_us=");
    UART_Task_SendNum((uint16_t)(dht11_diag_read_us & 0xFFFFU));
    UART_Task_SendString(" timebase=");
    UART_Task_SendNum(dht11_diag_tb);
    UART_Task_SendString(" k1=");
    UART_Task_SendNum((uint16_t)(key1_press_cnt & 0xFFFFU));
    UART_Task_SendString(" k2=");
    UART_Task_SendNum((uint16_t)(key2_press_cnt & 0xFFFFU));
    UART_Task_SendString("\r\n");
}

/* 执行一个命令字符：与裸机版 KEY_ExecuteCmd 完全一致 */
static void UART_ExecuteCmd(char ch)
{
    uint8_t cmd;

    switch (ch) {
        case '1': cmd = LED_CMD_START_CYCLE;
                  (void)xQueueSend(g_led_cmd_queue, &cmd, 0);
                  break;
        case '2': cmd = LED_CMD_STOP;
                  (void)xQueueSend(g_led_cmd_queue, &cmd, 0);
                  break;
        case '3': cmd = BEEP_CMD_ON;
                  (void)xQueueSend(g_beep_cmd_queue, &cmd, 0);
                  break;
        case '4': cmd = BEEP_CMD_OFF;
                  (void)xQueueSend(g_beep_cmd_queue, &cmd, 0);
                  break;
        case '5': UART_ReportStatus();      /* V2.1 新增：打印运行状态 */
                  break;
        default: break;                     /* 其他字符忽略 */
    }
}

/**
 * @brief  UART 子任务：命令解析 + 回显 + DHT11 上报
 * @note   命令与裸机版一致：'1' 灯亮并循环 / '2' 灯灭 / '3' 蜂鸣器响 / '4' 蜂鸣器灭
 *         （V2.1 新增 '5' 打印运行状态）
 */
void UART_Task_Entry(void *pvParameters)
{
    UART_Event_t ev;
    char last_ch = 0;      /* 本帧缓存的最后一个字符 */

    (void)pvParameters;

    /* 复位瞬间电脑端串口(CH340)可能还没就绪，先等 200ms 再发提示，
       与裸机版 main() 里的等待等效（裸机是软件空循环，这里用 vTaskDelay 让出 CPU） */
    vTaskDelay(pdMS_TO_TICKS(200));

    UART_Task_SendString("\r\n=== DHT11 Firmware FreeRTOS V2.7 ===\r\n");
    UART_Task_SendString("KEY=EXTI irq  LED=500ms  DHT=1000ms  tick=10ms\r\n");
    UART_Task_SendString("Boot check: red LED blinked 3 times = NEW firmware\r\n");
    UART_Task_SendString("CMD: 1=LED cycle, 2=LED off, 3=BEEP on, 4=BEEP off, 5=status\r\n");

    for (;;) {
        /* 无限期阻塞：有事件才醒，CPU 完全让出 */
        if (xQueueReceive(g_uart_event_queue, &ev, portMAX_DELAY) == pdTRUE) {
            if (ev.type == UART_EVT_RX) {
                /* 只缓存，后到的覆盖先到的（与裸机 s_last_ch 行为一致） */
                last_ch = ev.ch;
            } else if (ev.type == UART_EVT_IDLE) {
                /* 一帧结束：先执行命令，再把最后一个字符原样回显 */
                if (last_ch != 0) {
                    UART_ExecuteCmd(last_ch);
                    UART_Task_SendChar(last_ch);
                    last_ch = 0;
                }
            } else if (ev.type == UART_EVT_DHT) {
                UART_ReportDHT(&ev.dht);
            } else {
                /* 忽略未知事件 */
            }
        }
    }
}
