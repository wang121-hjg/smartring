/**
 * @file    DHT11_task.c
 * @brief   DHT11 温湿度 —— 单总线驱动 + FreeRTOS 子任务（DATA = PE6）
 *
 * 【关键改动点：裸机 -> RTOS】
 *   1) 采集从 main() 的 while(1) 搬到 DHT11_Task_Entry，周期用 vTaskDelay()
 *      （2 秒 = 200 个 10ms 节拍），不再用阻塞延时函数空转。
 *   2) 微秒计时用 FreeRTOS 自己的 SysTick->VAL（24 位向下计数，10ms 一节拍），
 *      与裸机版同一套写法，不新增 DWT / TIM2。
 *      —— V2.1 修复：上一版改用 DWT CYCCNT，一旦该计数器在本板未使能，
 *         20ms 起始延时会空转到 guard 上限（约 0.8s），40 位读取再空转约 0.5s，
 *         每 2 秒就有 1 秒多全系统不切换任务，表现为"LED 换色很卡、按键不灵敏"。
 *   3) 20ms 起始信号改用 vTaskDelay()：拉低总线后直接阻塞让出 CPU，
 *      这 20ms 里其它任务照常运行（V2.1 修复：原来忙等 + 挂起调度 20ms）。
 *   4) 只有"释放总线 + 读 40 位"这约 4ms 需要连续时序，期间用 vTaskSuspendAll()
 *      暂停任务切换（不关中断，串口仍能收数据）。
 *   5) 读到的结果不再直接打印，而是作为 UART_EVT_DHT 事件投递给 UART 任务，
 *      由 UART 任务统一串行发送。
 */

#include "DHT11_task.h"
#include "app_task.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

/**
 * @brief  把采集结果同时投递给 LCD UI 任务（阶段3）
 * @note   串口上报仍走原来的 g_uart_event_queue，两条链路互不干扰
 */
static void DHT11_ReportToDisplay(const DHT11_Result_t *result)
{
#if (APP_STAGE >= 3)
    if (g_dht_display_queue != NULL) {
        (void)xQueueSend(g_dht_display_queue, result, 0U);
    }
#else
    (void)result;
#endif
}

/* ---------------- 时基：FreeRTOS 的 SysTick ----------------
 * FreeRTOS 把 SysTick 配成 10ms 一个节拍（configTICK_RATE_HZ = 100），
 * VAL 是 24 位向下计数器，计到 0 后重载为 LOAD。
 * 72MHz 下 1us = 72 个计数；一个节拍 = LOAD + 1 个计数。
 * 注意：只能用来量 < 10ms 的短等待（本文件最长等待 200us）。 */
#define DHT11_US_TICKS       (SystemCoreClock / 1000000UL)
#define DHT11_NOW()          ((uint32_t)SysTick->VAL)
#define DHT11_RELOAD()       ((uint32_t)SysTick->LOAD + 1UL)

/* 数据脚操作 */
#define DHT11_DATA_LOW()     GPIO_ResetBits(DHT11_GPIO_PORT, DHT11_GPIO_PIN)
#define DHT11_DATA_HIGH()    GPIO_SetBits(DHT11_GPIO_PORT, DHT11_GPIO_PIN)
#define DHT11_DATA_READ()    GPIO_ReadInputDataBit(DHT11_GPIO_PORT, DHT11_GPIO_PIN)

/* 诊断变量（供 UART 任务打印 / 串口 '5' 状态命令读取） */
volatile uint8_t  dht11_diag_stage   = DHT11_DIAG_STAGE_IDLE;
volatile uint8_t  dht11_diag_raw[5]  = {0U, 0U, 0U, 0U, 0U};
volatile uint8_t  dht11_diag_level   = 0U;
volatile uint8_t  dht11_diag_tb      = 0U;   /* 时基自检：1 = SysTick->VAL 在走 */
volatile uint32_t dht11_diag_read_us = 0UL;  /* 挂起调度那一段的实际耗时(us) */

/**
 * @brief  计算两个 SysTick->VAL 采样之间经过的计数（处理重载回绕）
 */
static uint32_t DHT11_TicksElapsed(uint32_t t0, uint32_t now)
{
    return (t0 >= now) ? (t0 - now) : (t0 + DHT11_RELOAD() - now);
}

#define DHT11_ELAPSED_US(t0) (DHT11_TicksElapsed((uint32_t)(t0), DHT11_NOW()) / DHT11_US_TICKS)

/**
 * @brief  时基自检：确认 SysTick->VAL 确实在计数
 * @note   调度器启动前 SysTick 还没配，所以必须在任务里做。
 *         结果放在 dht11_diag_tb，串口 '5' 命令可以看到。
 */
static void DHT11_TimebaseSelfTest(void)
{
    uint32_t a;
    uint32_t b;
    volatile uint32_t n = 3000UL;

    a = DHT11_NOW();
    while (n--) {
    }
    b = DHT11_NOW();

    dht11_diag_tb = (a != b) ? 1U : 0U;
}

/**
 * @brief  微秒阻塞延时（SysTick 计时 + 软件 guard，超时自动退出，绝不死循环）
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
 * @brief  初始化 PE6（main.c 调用）
 */
void DHT11_Task_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(DHT11_GPIO_CLK, ENABLE);

    /* 先开漏输出高，释放总线，靠外部 4.7k 上拉 */
    gpio.GPIO_Pin   = DHT11_GPIO_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_OD;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(DHT11_GPIO_PORT, &gpio);
    DHT11_DATA_HIGH();
}

/** 把 PE6 切为浮空输入 */
static void DHT11_Mode_Input(void)
{
    GPIO_InitTypeDef gpio;
    gpio.GPIO_Pin   = DHT11_GPIO_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_IN_FLOATING;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(DHT11_GPIO_PORT, &gpio);
}

/** 把 PE6 切为开漏输出并置高（释放总线） */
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
 * @brief  释放总线并读取 40 位数据（约 4ms）
 * @note   调用者必须已经挂起调度器（vTaskSuspendAll），否则时序会被任务切换打断
 */
static uint8_t DHT11_ReadFrame(uint8_t *humidity, uint8_t *temperature)
{
    uint8_t buf[5] = {0U, 0U, 0U, 0U, 0U};
    uint8_t ret = DHT11_OK;
    uint32_t t0;
    uint32_t i;
    volatile uint32_t guard;

    /* ---------- 1. 释放总线，等 30us 后切成输入 ---------- */
    DHT11_DATA_HIGH();
    DHT11_Delay_us(30UL);
    DHT11_Mode_Input();

    /* ---------- 2. 等传感器响应（80us 低 + 80us 高） ---------- */
    dht11_diag_stage = DHT11_DIAG_STAGE_RESP_L;
    if (DHT11_WaitLevel(Bit_SET, 100UL) != 0U) { ret = DHT11_ERR_TIMEOUT; goto done; }
    if (DHT11_WaitLevel(Bit_RESET, 100UL) != 0U) { ret = DHT11_ERR_TIMEOUT; goto done; }

    dht11_diag_stage = DHT11_DIAG_STAGE_RESP_H;
    if (DHT11_WaitLevel(Bit_SET, 100UL) != 0U) { ret = DHT11_ERR_TIMEOUT; goto done; }

    /* ---------- 3. 读 40 位 ---------- */
    dht11_diag_stage = DHT11_DIAG_STAGE_BITS;
    for (i = 0UL; i < 40UL; i++) {
        /* 每位起始 50us 低电平结束 */
        if (DHT11_WaitLevel(Bit_RESET, 100UL) != 0U) {
            ret = DHT11_ERR_TIMEOUT;
            break;
        }

        /* 量高电平宽度判 0/1：>40us 为 1 */
        t0 = DHT11_NOW();
        guard = 40000UL;
        while (DHT11_DATA_READ() == Bit_SET) {
            if (DHT11_ELAPSED_US(t0) > 200UL) {
                ret = DHT11_ERR_TIMEOUT;
                break;
            }
            if (--guard == 0UL) {
                ret = DHT11_ERR_TIMEOUT;
                break;
            }
        }
        if (ret != DHT11_OK) {
            break;
        }

        if (DHT11_ELAPSED_US(t0) > 40UL) {
            buf[i / 8UL] |= (uint8_t)(1U << (7U - (i % 8UL)));
        }
    }

done:
    /* 空闲时把总线交还上拉 */
    DHT11_Mode_Output();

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

/**
 * @brief  完整读一次 DHT11（起始信号 + 读 40 位）
 * @note   只能在任务里调用：内部用 vTaskDelay() 发 20ms 起始信号，
 *         并用 vTaskSuspendAll() 保护约 4ms 的连续时序。
 */
uint8_t DHT11_Task_Read(uint8_t *humidity, uint8_t *temperature)
{
    uint8_t ret;
    uint32_t t_begin;
    uint32_t t_end;

    /* 空闲电平诊断：正常应被外部上拉为高(1) */
    DHT11_Mode_Input();
    dht11_diag_level = (uint8_t)DHT11_DATA_READ();

    /* ---------- 起始信号：拉低 ≥18ms ----------
     * 用 vTaskDelay 让出 CPU：这 20ms 里 LED / 按键 / 蜂鸣器照常响应，
     * 不再像上一版那样忙等 + 挂起调度。 */
    dht11_diag_stage = DHT11_DIAG_STAGE_START;
    DHT11_Mode_Output();
    DHT11_DATA_LOW();
    vTaskDelay(pdMS_TO_TICKS(DHT11_START_MS));

    /* ---------- 释放 + 读 40 位（约 4ms）：必须连续，暂停任务切换 ---------- */
    vTaskSuspendAll();
    t_begin = DHT11_NOW();
    ret = DHT11_ReadFrame(humidity, temperature);
    t_end = DHT11_NOW();
    (void)xTaskResumeAll();

    dht11_diag_read_us = DHT11_TicksElapsed(t_begin, t_end) / DHT11_US_TICKS;

    return ret;
}

/**
 * @brief  DHT11 子任务：每 1 秒采集一次，结果交给 UART 任务上报
 * @note   V2.3 提速：周期 2000ms -> 1000ms；读取失败时 200ms 后快速补一次。
 *
 *         V2.4：用 vTaskDelayUntil() 代替 vTaskDelay()，把实际周期收精确。
 *           vTaskDelay(1000) 是"先睡 1000ms 再干活"，而一次读取本身还要花
 *           约 24ms（20ms 起始信号 + 4ms 读 40 位），实际周期 = 1024ms。
 *           vTaskDelayUntil() 是"到绝对时刻再干活"，实际周期 = 精确 1000ms，
 *           而且不会因为某次读取偏慢而越拖越久。
 *
 *         【为什么不能再快】
 *           DHT11 手册要求两次采样间隔 >= 1 秒：传感器内部完成一次温湿度
 *           转换需要时间，间隔不足时读到的是上一次没刷新完的旧数据。
 *           所以 1000ms 是器件允许的上限，不是软件还能再压的。
 *           要更快只能换传感器（如 DHT22 / SHT30，响应时间短得多）。
 */
void DHT11_Task_Entry(void *pvParameters)
{
    DHT11_Result_t result;
    UART_Event_t ev;
    TickType_t last_wake;

    (void)pvParameters;
    result.status      = DHT11_ERR_TIMEOUT;
    result.humidity    = 0U;
    result.temperature = 0U;

    DHT11_TimebaseSelfTest();

    last_wake = xTaskGetTickCount();

    for (;;) {
        /* 阻塞到下一个绝对节拍：期间 CPU 完全让给其它任务 */
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(DHT11_PERIOD_MS));

        result.status = DHT11_Task_Read(&result.humidity, &result.temperature);

        /* 结果作为事件交给 UART 任务统一发送，同时上屏 */
        ev.type = UART_EVT_DHT;
        ev.ch   = 0;
        ev.dht  = result;
        (void)xQueueSend(g_uart_event_queue, &ev, 0);
        DHT11_ReportToDisplay(&result);

        /* 读取失败（超时 / 校验错）时快速重试一次，不必再等满 1 秒 */
        if (result.status != DHT11_OK) {
            vTaskDelay(pdMS_TO_TICKS(DHT11_RETRY_MS));
            result.status = DHT11_Task_Read(&result.humidity, &result.temperature);

            ev.type = UART_EVT_DHT;
            ev.ch   = 0;
            ev.dht  = result;
            (void)xQueueSend(g_uart_event_queue, &ev, 0);
            DHT11_ReportToDisplay(&result);
        }
    }
}
