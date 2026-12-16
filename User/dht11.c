/**
 * @file    dht11.c
 * @brief   DHT11 单总线温湿度驱动（野火「指南者」，DATA = PE6）—— v4 稳健诊断版
 *
 * 计时方案：直接读 SysTick->VAL（KEY_Init 里已配置为 1ms / 72000 ticks）。
 *   72MHz 下每 1us = 72 个 tick，24 位 VAL 向下计数。
 *   不再新增 TIM2、不碰 DWT、不在读取时关中断，最大限度避免跑飞。
 *   24 位 VAL 每 1ms 回绕一次，故只用于 < 1ms 的短等待；20ms 起始信号用粗软件循环。
 *   每个等待循环都带"计时超时 + 软件 guard"双重保护，绝不死循环。
 */

#include "dht11.h"

/* SysTick: 72MHz -> 1us = 72 ticks。
   VAL 是 24 位向下计数器，每 1ms 从 LOAD 重载一次，必须处理回绕，
   否则恰好跨过重载点时会算出巨大 elapsed，导致误判超时。 */
#define DHT11_US_TICKS        (SystemCoreClock / 1000000UL)
#define DHT11_NOW()           ((uint32_t)SysTick->VAL)
#define DHT11_ELAPSED_US(t0)  (DHT11_TicksElapsed((uint32_t)(t0), DHT11_NOW()) / DHT11_US_TICKS)

static uint32_t DHT11_TicksElapsed(uint32_t t0, uint32_t now)
{
    /* 未回绕：t0 >= now，直接相减；已回绕：t0 < now，补上重载周期 */
    return (t0 >= now) ? (t0 - now) : (t0 + (uint32_t)SysTick->LOAD - now);
}

#define DHT11_WAIT_TIMEOUT_US 500UL

/* 数据脚操作 */
#define DHT11_DATA_LOW()      GPIO_ResetBits(DHT11_GPIO_PORT, DHT11_GPIO_PIN)
#define DHT11_DATA_HIGH()     GPIO_SetBits(DHT11_GPIO_PORT, DHT11_GPIO_PIN)
#define DHT11_DATA_READ()     GPIO_ReadInputDataBit(DHT11_GPIO_PORT, DHT11_GPIO_PIN)

/* 诊断变量 */
volatile uint8_t dht11_diag_stage  = DHT11_DIAG_STAGE_IDLE;
volatile uint8_t dht11_diag_raw[5] = {0, 0, 0, 0, 0};
volatile uint8_t dht11_diag_level  = 0;

/**
 * @brief  粗毫秒延时（纯软件循环，用于 20ms 起始信号，精度要求低）
 */
static void DHT11_Delay_ms_coarse(uint32_t ms)
{
    while (ms--) {
        volatile uint32_t n = 7200UL;   /* 约 1ms @72MHz */
        while (n--) {
        }
    }
}

/**
 * @brief  微秒阻塞延时（SysTick 计时 + 软件 guard）
 */
static void DHT11_Delay_us(uint32_t us)
{
    uint32_t t0 = DHT11_NOW();
    volatile uint32_t guard = us * 200UL + 1000UL;
    while (DHT11_ELAPSED_US(t0) < us) {
        if (--guard == 0UL) {
            break;
        }
    }
}

/**
 * @brief  毫秒阻塞延时（供主循环周期上报用）
 */
void DHT11_Delay_ms(uint16_t ms)
{
    DHT11_Delay_ms_coarse(ms);
}

/**
 * @brief  初始化 PE6
 */
void DHT11_Init(void)
{
    /* 注意：工程使用 C90 模式，所有变量声明必须放在函数最前面 */
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(DHT11_GPIO_CLK, ENABLE);

    /* 先开漏输出高，释放总线，靠外部 4.7k 上拉 */
    gpio.GPIO_Pin   = DHT11_GPIO_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_OD;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(DHT11_GPIO_PORT, &gpio);
    DHT11_DATA_HIGH();
}

/**
 * @brief  把 PE6 切为浮空输入
 */
static void DHT11_Mode_Input(void)
{
    GPIO_InitTypeDef gpio;
    gpio.GPIO_Pin   = DHT11_GPIO_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_IN_FLOATING;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(DHT11_GPIO_PORT, &gpio);
}

/**
 * @brief  把 PE6 切为开漏输出并置高（释放）
 */
static void DHT11_Mode_Output(void)
{
    GPIO_InitTypeDef gpio;
    gpio.GPIO_Pin   = DHT11_GPIO_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_OD;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(DHT11_GPIO_PORT, &gpio);
    DHT11_DATA_HIGH();
}

/**
 * @brief  等待总线变成指定电平
 * @retval 0=成功等到  1=超时
 */
static uint8_t DHT11_WaitLevel(uint8_t level, uint32_t timeout_us)
{
    uint32_t t0 = DHT11_NOW();
    volatile uint32_t guard = timeout_us * 200UL + 2000UL;

    while (DHT11_DATA_READ() == level) {
        if (DHT11_ELAPSED_US(t0) > timeout_us) {
            return 1U;
        }
        if (--guard == 0UL) {
            return 1U;
        }
    }
    return 0U;
}

/**
 * @brief  读取一次 DHT11 温湿度
 */
uint8_t DHT11_Read(uint8_t *humidity, uint8_t *temperature)
{
    uint8_t  buf[5] = {0, 0, 0, 0, 0};
    uint8_t  ret    = DHT11_OK;
    uint32_t t0;
    uint32_t i;
    volatile uint32_t guard;

    /* 空闲电平诊断：切输入读总线电平，正常应被外部上拉为高(1) */
    DHT11_Mode_Input();
    dht11_diag_level = (uint8_t)DHT11_DATA_READ();

    /* ---------- 1. 起始信号：拉低 20ms，释放 30us ---------- */
    dht11_diag_stage = DHT11_DIAG_STAGE_START;
    DHT11_Mode_Output();
    DHT11_DATA_LOW();
    DHT11_Delay_ms_coarse(20UL);
    DHT11_DATA_HIGH();
    DHT11_Delay_us(30UL);
    DHT11_Mode_Input();

    /* ---------- 2. 等传感器响应 ---------- */
    dht11_diag_stage = DHT11_DIAG_STAGE_RESP_L;
    if (DHT11_WaitLevel(Bit_SET, 100UL) != 0U) { ret = DHT11_ERR_TIMEOUT; goto done; }
    if (DHT11_WaitLevel(Bit_RESET, 100UL) != 0U) { ret = DHT11_ERR_TIMEOUT; goto done; }

    dht11_diag_stage = DHT11_DIAG_STAGE_RESP_H;
    if (DHT11_WaitLevel(Bit_SET, 100UL) != 0U) { ret = DHT11_ERR_TIMEOUT; goto done; }

    /* ---------- 3. 读 40 位 ---------- */
    dht11_diag_stage = DHT11_DIAG_STAGE_BITS;
    for (i = 0UL; i < 40UL; i++) {
        /* 每位起始 50us 低电平结束 */
        if (DHT11_WaitLevel(Bit_RESET, 100UL) != 0U) { ret = DHT11_ERR_TIMEOUT; break; }

        /* 量高电平宽度判 0/1：>40us 为 1 */
        t0 = DHT11_NOW();
        guard = 40000UL;
        while (DHT11_DATA_READ() == Bit_SET) {
            if (DHT11_ELAPSED_US(t0) > 200UL) { ret = DHT11_ERR_TIMEOUT; break; }
            if (--guard == 0UL) { ret = DHT11_ERR_TIMEOUT; break; }
        }
        if (ret != DHT11_OK) break;

        if (DHT11_ELAPSED_US(t0) > 40UL) {
            buf[i / 8UL] |= (uint8_t)(1U << (7U - (i % 8UL)));
        }
    }

done:
    /* 空闲时把总线交还上拉 */
    DHT11_Mode_Output();

    /* 保存原始字节供诊断 */
    dht11_diag_raw[0] = buf[0];
    dht11_diag_raw[1] = buf[1];
    dht11_diag_raw[2] = buf[2];
    dht11_diag_raw[3] = buf[3];
    dht11_diag_raw[4] = buf[4];

    if (ret != DHT11_OK) {
        return ret;
    }

    dht11_diag_stage = DHT11_DIAG_STAGE_DONE;

    if ((uint8_t)(buf[0] + buf[1] + buf[2] + buf[3]) != buf[4]) {
        return DHT11_ERR_CHECKSUM;
    }

    *humidity    = buf[0];
    *temperature = buf[2];
    return DHT11_OK;
}
