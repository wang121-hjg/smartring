#ifndef __DHT11_H
#define __DHT11_H

#include "stm32f10x.h"

/*
 * 野火「指南者」DHT11 温湿度传感器驱动
 *
 * 原理图连接（野火_指南者原理图_2020-05-06.pdf）：
 *   DHT11/DS18B20 接口，DATA -> PE6，板上已带 4.7k 上拉电阻到 3V3
 *   引脚：1=VDD(3V3)  2=DATA(PE6)  3=NC/GND  4=GND
 *
 *   上报通道：USART1 TX=PA9 / RX=PA10，115200-8-N-1
 *             板载 CH340G 转 USB，直接连电脑，用野火调试助手打开对应 COM 口。
 *
 * 如果你的 DATA 没有插在板载接口而是飞线接到了别的 GPIO，
 * 只需修改下面三个宏即可，其它代码不用动：
 */
#define DHT11_GPIO_PORT    GPIOE
#define DHT11_GPIO_CLK     RCC_APB2Periph_GPIOE
#define DHT11_GPIO_PIN     GPIO_Pin_6

/* DHT11_Read() 返回值 */
#define DHT11_OK            0U   /* 读取成功，数据有效 */
#define DHT11_ERR_TIMEOUT   1U   /* 超时：没等到传感器响应（检查接线/引脚） */
#define DHT11_ERR_CHECKSUM  2U   /* 校验失败：数据被干扰，请重试 */

void    DHT11_Init(void);
uint8_t DHT11_Read(uint8_t *humidity, uint8_t *temperature);
void    DHT11_Delay_ms(uint16_t ms);   /* 毫秒阻塞延时 */

/* ---- 调试诊断接口 ---- */
#define DHT11_DIAG_STAGE_IDLE     0U
#define DHT11_DIAG_STAGE_START    1U   /* 发起始信号 */
#define DHT11_DIAG_STAGE_RESP_L   2U   /* 等响应低电平 */
#define DHT11_DIAG_STAGE_RESP_H   3U   /* 等响应高电平 */
#define DHT11_DIAG_STAGE_BITS     4U   /* 读 40 位数据 */
#define DHT11_DIAG_STAGE_DONE     5U   /* 读完 */
extern volatile uint8_t dht11_diag_stage;   /* 卡在哪一步 */
extern volatile uint8_t dht11_diag_raw[5];  /* 收到的原始 5 字节 */
extern volatile uint8_t dht11_diag_level;   /* 空闲时 PE6 电平: 0=低 1=高 */

#endif /* __DHT11_H */
