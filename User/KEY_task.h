#ifndef KEY_TASK_H
#define KEY_TASK_H

/*
 * 野火「指南者」按键硬件（已核对原理图）：
 *   K1 = PA0  -> EXTI_Line0  -> EXTI0_IRQn      按下为高电平（外部 4.7k 下拉）
 *   K2 = PC13 -> EXTI_Line13 -> EXTI15_10_IRQn 按下为高电平（外部 4.7k 下拉）
 *
 * 【裸机 -> RTOS 改动】
 *   裸机版：EXTI0 / EXTI15_10 中断里直接「软件消抖 + 写 LED / 蜂鸣器 GPIO」。
 *   RTOS 版：EXTI 中断保留（这是响应速度的保证，不能删），但中断里只做一件事
 *   —— 用 xTaskNotifyFromISR() 给 KEY 任务发一个通知位就立刻返回；
 *   消抖、命令投递全部在 KEY_Task_Entry 里做，KEY 任务再往 LED / BEEP 队列
 *   发命令，不直接碰外设。这样既保住「每个子任务只管自己业务」的分层，
 *   又不牺牲按键的即时响应。
 *
 * 【V2.3 修复：按键"反应慢 / 不灵敏"】
 *   V2.1/V2.2 把 EXTI 删掉改成「每 10ms 轮询」，而时间片正好也是 10ms：
 *     ① 按下要等下一次轮询才被发现            -> 最坏 10ms
 *     ② KEY 任务与 LED / BEEP 任务同优先级，
 *        队列投递后不会抢占当前任务            -> 再最坏 10ms
 *   合计最坏 20ms 以上，比裸机版（中断直写，微秒级）明显退步，
 *   违反需求 5「上层功能表现不变」。
 *   现在恢复 EXTI 中断 + 任务通知：按下瞬间 ISR 唤醒 KEY 任务，
 *   响应时间回到微秒级。
 */

#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "task.h"

/* ---------------- GPIO ---------------- */
#define KEY1_GPIO_PORT      GPIOA
#define KEY1_GPIO_CLK       RCC_APB2Periph_GPIOA
#define KEY1_GPIO_PIN       GPIO_Pin_0

#define KEY2_GPIO_PORT      GPIOC
#define KEY2_GPIO_CLK       RCC_APB2Periph_GPIOC
#define KEY2_GPIO_PIN       GPIO_Pin_13

#define KEY1_PRESSED()      (GPIO_ReadInputDataBit(KEY1_GPIO_PORT, KEY1_GPIO_PIN) == Bit_SET)
#define KEY2_PRESSED()      (GPIO_ReadInputDataBit(KEY2_GPIO_PORT, KEY2_GPIO_PIN) == Bit_SET)

/* ---------------- EXTI（与裸机版完全一致：上升沿触发） ---------------- */
#define KEY1_EXTI_LINE      ((uint32_t)0x00000001UL)   /* EXTI_Line0  <- PA0  */
#define KEY2_EXTI_LINE      ((uint32_t)0x00002000UL)   /* EXTI_Line13 <- PC13 */
#define KEY_EXTI_LINE_MASK  (KEY1_EXTI_LINE | KEY2_EXTI_LINE)

#define KEY1_EXTI_IRQn      EXTI0_IRQn
#define KEY2_EXTI_IRQn      EXTI15_10_IRQn

/* ---------------- 任务通知位（EXTI ISR -> KEY 任务） ---------------- */
#define KEY1_NOTIFY_BIT     ((uint32_t)0x00000001UL)
#define KEY2_NOTIFY_BIT     ((uint32_t)0x00000002UL)

/* ---------------- 时序参数 ----------------
 * 松手确认的轮询周期：只在「已经按下过、正在等松手」期间才用到；
 * 两个键都空闲时任务完全阻塞在通知上，不占 CPU。 */
#define KEY_POLL_MS            10U

/* 持续低电平满这么多毫秒才认为"已松手"，才允许下一次触发。
 *   V2.3 改成按时间判定（原来是"连续 2 次采样为低"）：改成 EXTI 中断后，
 *   按键抖动会让任务被反复提前唤醒，按次数计会被骗过。 */
#define KEY_RELEASE_MS         20U

void KEY_Task_Init(void);                       /* 硬件初始化：GPIO + AFIO + EXTI + NVIC */
void KEY_Task_BindHandle(TaskHandle_t handle);  /* 主任务把 KEY 任务句柄交给驱动（ISR 要用） */
void KEY_Task_NotifyFromISR(uint32_t bit);      /* EXTI 中断里调用：只发通知，不做业务 */
void KEY_Task_Entry(void *pvParameters);        /* FreeRTOS 任务入口 */

/* 诊断计数（串口 '5' 状态命令打印） */
extern volatile uint32_t key1_press_cnt;
extern volatile uint32_t key2_press_cnt;

#endif /* KEY_TASK_H */
