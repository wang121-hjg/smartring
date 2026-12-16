#ifndef DHT11_TASK_H
#define DHT11_TASK_H

/*
 * 野火「指南者」DHT11 温湿度传感器（单总线）
 *   DHT11/DS18B20 接口，DATA -> PE6，板上已带 4.7k 上拉电阻到 3V3
 *   引脚：1=VDD(3V3)  2=DATA(PE6)  3=NC/GND  4=GND
 *   如果 DATA 飞线接到别的 GPIO，只需改下面三个宏。
 *
 * 【裸机 -> RTOS 改动】
 *   裸机版：main() 的 while(1) 里每 2 秒读一次 DHT11，读完直接串口上报；
 *   微秒计时用 SysTick->VAL。
 *   RTOS 版：读取搬进 DHT11_Task_Entry，微秒计时仍然用 SysTick->VAL
 *   （FreeRTOS 把它配成 10ms 一节拍，量 200us 以内的短等待足够），
 *   20ms 起始信号改用 vTaskDelay() 让出 CPU。
 */

#include "stm32f10x.h"

#define DHT11_GPIO_PORT    GPIOE
#define DHT11_GPIO_CLK     RCC_APB2Periph_GPIOE
#define DHT11_GPIO_PIN     GPIO_Pin_6

/* DHT11_Task_Read() 返回值 */
#define DHT11_OK            0U   /* 读取成功，数据有效 */
#define DHT11_ERR_TIMEOUT   1U   /* 超时：没等到传感器响应（检查接线/引脚） */
#define DHT11_ERR_CHECKSUM  2U   /* 校验失败：数据被干扰，请重试 */

/* 采集周期（毫秒）
 *   V2.3 提速：裸机版 / V2.2 是 2000ms，用户反馈"温湿度刷新太慢"。
 *   DHT11 手册规定两次采样间隔 ≥1 秒（供电后需 1s 越过不稳定期），
 *   所以 1000ms 已经是器件允许的最快速度，再快会读到无效数据。 */
#define DHT11_PERIOD_MS     1000U

/* 读取失败后的重试间隔（毫秒）：不必等满一个周期，快速补一次 */
#define DHT11_RETRY_MS      200U

/* 起始信号拉低时间（毫秒）：手册要求 ≥18ms，取 20ms（2 个 10ms 节拍） */
#define DHT11_START_MS      20U

void    DHT11_Task_Init(void);                        /* 硬件初始化：PE6 开漏 */
uint8_t DHT11_Task_Read(uint8_t *humidity, uint8_t *temperature); /* 只能在任务里调用 */
void    DHT11_Task_Entry(void *pvParameters);         /* FreeRTOS 任务入口 */

/* ---- 调试诊断接口（与裸机版完全一致，UART 任务打印时用） ---- */
#define DHT11_DIAG_STAGE_IDLE     0U
#define DHT11_DIAG_STAGE_START    1U   /* 发起始信号 */
#define DHT11_DIAG_STAGE_RESP_L   2U   /* 等响应低电平 */
#define DHT11_DIAG_STAGE_RESP_H   3U   /* 等响应高电平 */
#define DHT11_DIAG_STAGE_BITS     4U   /* 读 40 位数据 */
#define DHT11_DIAG_STAGE_DONE     5U   /* 读完 */
extern volatile uint8_t  dht11_diag_stage;    /* 卡在哪一步 */
extern volatile uint8_t  dht11_diag_raw[5];   /* 收到的原始 5 字节 */
extern volatile uint8_t  dht11_diag_level;    /* 空闲时 PE6 电平: 0=低 1=高 */
extern volatile uint8_t  dht11_diag_tb;       /* 时基自检：1 = SysTick->VAL 正常计数 */
extern volatile uint32_t dht11_diag_read_us;  /* 挂起调度那段（读 40 位）实际耗时，us */

#endif /* DHT11_TASK_H */
