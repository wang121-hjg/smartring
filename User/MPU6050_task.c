/**
 * @file    MPU6050_task.c
 * @brief   MPU6050 软件 I2C 驱动 + 晃动计步 FreeRTOS 任务
 *
 * 设计要点：
 *  1) PB6/PB7 用开漏输出 simulates I2C，板上的 4.7k 上拉负责释放总线；
 *     读 SDA 时直接读 IDR，省去反复切换输入输出模式。
 *  2) 一次寄存器读/写约 1ms，整段用 vTaskSuspendAll() 保护，
 *     防止 10ms 时间片把 I2C 时序切开（不关中断，串口仍可接收）。
 *  3) 100Hz 读加速度，用相邻采样三轴差值之和检测"晃动"，
 *     高/低阈值 + 最小间隔实现单次晃动只记一步。
 *  4) 结果通过 g_mpu_display_queue 送给 LCD UI 任务；
 *     UI 长按步数卡片时通过 g_mpu_cmd_queue 发清零命令。
 */

#include "MPU6050_task.h"
#include "app_task.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

/* ---------------- 引脚操作 ---------------- */
#define MPU_I2C_SCL_HIGH()   GPIO_SetBits(MPU_I2C_PORT, MPU_I2C_SCL_PIN)
#define MPU_I2C_SCL_LOW()    GPIO_ResetBits(MPU_I2C_PORT, MPU_I2C_SCL_PIN)
#define MPU_I2C_SDA_HIGH()   GPIO_SetBits(MPU_I2C_PORT, MPU_I2C_SDA_PIN)
#define MPU_I2C_SDA_LOW()    GPIO_ResetBits(MPU_I2C_PORT, MPU_I2C_SDA_PIN)
#define MPU_I2C_SDA_READ()   (GPIO_ReadInputDataBit(MPU_I2C_PORT, MPU_I2C_SDA_PIN) == Bit_SET ? 1U : 0U)

#define MPU_ABS_I32(x)       (((x) < 0) ? (-(x)) : (x))

/* ---------------- 模块内部状态（只有 MPU 任务访问） ---------------- */
static uint8_t s_dev_addr      = MPU_ADDR_AD0_LOW;  /* 探测到的写地址 */
static int16_t s_prev_ax       = 0;
static int16_t s_prev_ay       = 0;
static int16_t s_prev_az       = 0;
static uint8_t s_armed         = 1U;                /* 是否允许计下一步 */
static uint8_t s_step_pending  = 0U;                /* 本轮计到了步，需要立即刷新界面 */
static TickType_t s_last_step_tick   = 0U;
static TickType_t s_last_active_tick = 0U;
static MPU6050_Result_t s_result;

/* ============================================================
 *                    软件 I2C 时序
 * ============================================================ */

/** 约 3~5us 的软件延时（72MHz，volatile 循环不会被优化掉） */
static void MPU_I2C_Delay(void)
{
    volatile uint8_t i = 55U;
    while (i > 0U) {
        i--;
        __NOP();
    }
}

/** 总线恢复：SDA 被从机拉死时，补最多 9 个 SCL 时钟把它释放 */
static void MPU_I2C_Recover(void)
{
    uint8_t i;

    MPU_I2C_SCL_HIGH();
    MPU_I2C_SDA_HIGH();
    MPU_I2C_Delay();

    i = 0U;
    while ((MPU_I2C_SDA_READ() == 0U) && (i < 9U)) {
        MPU_I2C_SCL_LOW();
        MPU_I2C_Delay();
        MPU_I2C_SCL_HIGH();
        MPU_I2C_Delay();
        i++;
    }
    MPU_I2C_SCL_LOW();
    MPU_I2C_Delay();
}

static void MPU_I2C_Start(void)
{
    MPU_I2C_SCL_HIGH();
    MPU_I2C_SDA_HIGH();
    MPU_I2C_Delay();
    MPU_I2C_SDA_LOW();       /* SCL 为高时 SDA 下降沿 = START */
    MPU_I2C_Delay();
    MPU_I2C_SCL_LOW();
    MPU_I2C_Delay();
}

static void MPU_I2C_Stop(void)
{
    MPU_I2C_SCL_LOW();
    MPU_I2C_SDA_LOW();
    MPU_I2C_Delay();
    MPU_I2C_SCL_HIGH();
    MPU_I2C_Delay();
    MPU_I2C_SDA_HIGH();      /* SCL 为高时 SDA 上升沿 = STOP */
    MPU_I2C_Delay();
}

/** 写一个字节，返回 0 表示收到 ACK */
static uint8_t MPU_I2C_WriteByte(uint8_t data)
{
    uint8_t i;
    uint8_t ack;

    for (i = 0U; i < 8U; i++) {
        if ((data & 0x80U) != 0U) {
            MPU_I2C_SDA_HIGH();
        } else {
            MPU_I2C_SDA_LOW();
        }
        data = (uint8_t)(data << 1);
        MPU_I2C_Delay();
        MPU_I2C_SCL_HIGH();
        MPU_I2C_Delay();
        MPU_I2C_SCL_LOW();
        MPU_I2C_Delay();
    }

    MPU_I2C_SDA_HIGH();      /* 释放 SDA，读第 9 个时钟的 ACK */
    MPU_I2C_Delay();
    MPU_I2C_SCL_HIGH();
    MPU_I2C_Delay();
    ack = MPU_I2C_SDA_READ();
    MPU_I2C_SCL_LOW();
    MPU_I2C_Delay();

    return ack;
}

/** 读一个字节；send_ack=1 发 ACK，=0 发 NACK（最后一字节） */
static uint8_t MPU_I2C_ReadByte(uint8_t send_ack)
{
    uint8_t i;
    uint8_t data = 0U;

    MPU_I2C_SDA_HIGH();
    for (i = 0U; i < 8U; i++) {
        MPU_I2C_SCL_HIGH();
        MPU_I2C_Delay();
        data = (uint8_t)((data << 1) | MPU_I2C_SDA_READ());
        MPU_I2C_SCL_LOW();
        MPU_I2C_Delay();
    }

    if (send_ack != 0U) {
        MPU_I2C_SDA_LOW();
    } else {
        MPU_I2C_SDA_HIGH();
    }
    MPU_I2C_Delay();
    MPU_I2C_SCL_HIGH();
    MPU_I2C_Delay();
    MPU_I2C_SCL_LOW();
    MPU_I2C_Delay();
    MPU_I2C_SDA_HIGH();

    return data;
}

/** 读 MPU 寄存器（写寄存器地址 + 重复起始 + 连续读） */
static uint8_t MPU_ReadBytes(uint8_t addr, uint8_t reg, uint8_t len, uint8_t *buf)
{
    uint8_t i;

    vTaskSuspendAll();
    MPU_I2C_Start();
    if (MPU_I2C_WriteByte((uint8_t)(addr & 0xFEU)) != 0U) {
        goto read_fail;
    }
    if (MPU_I2C_WriteByte(reg) != 0U) {
        goto read_fail;
    }
    MPU_I2C_Start();
    if (MPU_I2C_WriteByte((uint8_t)(addr | 0x01U)) != 0U) {
        goto read_fail;
    }
    for (i = 0U; i < len; i++) {
        buf[i] = MPU_I2C_ReadByte((i == (uint8_t)(len - 1U)) ? 0U : 1U);
    }
    MPU_I2C_Stop();
    (void)xTaskResumeAll();
    return 0U;

read_fail:
    MPU_I2C_Stop();
    (void)xTaskResumeAll();
    return 1U;
}

/** 写一个 MPU 寄存器 */
static uint8_t MPU_WriteReg(uint8_t addr, uint8_t reg, uint8_t value)
{
    uint8_t ret;

    vTaskSuspendAll();
    MPU_I2C_Start();
    ret = MPU_I2C_WriteByte((uint8_t)(addr & 0xFEU));
    if (ret == 0U) {
        ret = MPU_I2C_WriteByte(reg);
    }
    if (ret == 0U) {
        ret = MPU_I2C_WriteByte(value);
    }
    MPU_I2C_Stop();
    (void)xTaskResumeAll();

    return ret;
}

/* ============================================================
 *                    MPU6050 初始化与计步
 * ============================================================ */

/** GPIO 初始化（main.c 在调度器启动前调用） */
void MPU6050_Task_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(MPU_I2C_CLK, ENABLE);

    gpio.GPIO_Pin   = (uint16_t)(MPU_I2C_SCL_PIN | MPU_I2C_SDA_PIN);
    gpio.GPIO_Mode  = GPIO_Mode_Out_OD;   /* 开漏，靠外部 4.7k 上拉 */
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(MPU_I2C_PORT, &gpio);

    MPU_I2C_SCL_HIGH();
    MPU_I2C_SDA_HIGH();
    MPU_I2C_Recover();
}

/** 探测地址 + 配置 MPU6050；返回 0 成功 */
static uint8_t MPU_InitDevice(void)
{
    static const uint8_t addr_list[2] = { MPU_ADDR_AD0_LOW, MPU_ADDR_AD0_HIGH };
    uint8_t who = 0U;
    uint8_t i;
    uint8_t found = 0U;

    for (i = 0U; i < 2U; i++) {
        if ((MPU_ReadBytes(addr_list[i], MPU_REG_WHO_AM_I, 1U, &who) == 0U) &&
            (who == 0x68U)) {
            s_dev_addr = addr_list[i];
            found = 1U;
            break;
        }
    }
    if (found == 0U) {
        return 1U;
    }

    /* 复位 -> 唤醒 -> 关闭睡眠，使用内部振荡器即可 */
    if (MPU_WriteReg(s_dev_addr, MPU_REG_PWR_MGMT_1, 0x80U) != 0U) {
        return 2U;
    }
    vTaskDelay(pdMS_TO_TICKS(100U));
    if (MPU_WriteReg(s_dev_addr, MPU_REG_PWR_MGMT_1, 0x00U) != 0U) {
        return 2U;
    }
    if (MPU_WriteReg(s_dev_addr, MPU_REG_PWR_MGMT_2, 0x00U) != 0U) {
        return 2U;
    }

    /* ±250dps / ±2g / DLPF 44Hz / 采样率 100Hz */
    if (MPU_WriteReg(s_dev_addr, MPU_REG_GYRO_CONFIG,  0x00U) != 0U) {
        return 2U;
    }
    if (MPU_WriteReg(s_dev_addr, MPU_REG_ACCEL_CONFIG, 0x00U) != 0U) {
        return 2U;
    }
    if (MPU_WriteReg(s_dev_addr, MPU_REG_CONFIG,       0x03U) != 0U) {
        return 2U;
    }
    if (MPU_WriteReg(s_dev_addr, MPU_REG_SMPLRT_DIV,   0x09U) != 0U) {
        return 2U;
    }
    vTaskDelay(pdMS_TO_TICKS(50U));

    s_prev_ax = 0;
    s_prev_ay = 0;
    s_prev_az = 0;
    s_armed   = 1U;
    return 0U;
}

/** 把当前结果投给 UI 任务 */
static void MPU_Publish(void)
{
    if (g_mpu_display_queue != NULL) {
        (void)xQueueSend(g_mpu_display_queue, &s_result, 0U);
    }
}

/** 一次加速度采样 -> 晃动能量 -> 计步判断 */
static void MPU_ProcessAccel(int16_t ax, int16_t ay, int16_t az)
{
    uint32_t energy;
    TickType_t now;

    now = xTaskGetTickCount();
    energy = (uint32_t)MPU_ABS_I32((int32_t)ax - (int32_t)s_prev_ax)
           + (uint32_t)MPU_ABS_I32((int32_t)ay - (int32_t)s_prev_ay)
           + (uint32_t)MPU_ABS_I32((int32_t)az - (int32_t)s_prev_az);
    s_prev_ax = ax;
    s_prev_ay = ay;
    s_prev_az = az;

    s_result.energy = (energy > 65535UL) ? 65535U : (uint16_t)energy;

    if (energy >= (uint32_t)MPU_STEP_ENERGY_HIGH) {
        s_result.motion = 1U;
        s_last_active_tick = now;

        /* 能量冲过阈值 + 已重新使能 + 距上次足够久 => 记一步 */
        if ((s_armed != 0U) &&
            ((now - s_last_step_tick) >= pdMS_TO_TICKS(MPU_STEP_MIN_GAP_MS))) {
            if (s_result.steps < 9999U) {
                s_result.steps++;
            }
            s_last_step_tick = now;
            s_armed = 0U;          /* 等能量回落才允许再计 */
            s_step_pending = 1U;   /* 立即刷新界面 */
        }
    } else if (energy <= (uint32_t)MPU_STEP_ENERGY_LOW) {
        s_armed = 1U;
    }

    if ((s_result.motion != 0U) &&
        ((now - s_last_active_tick) >= pdMS_TO_TICKS(MPU_ACTIVE_TIMEOUT_MS))) {
        s_result.motion = 0U;
    }
}

/** 处理 UI 发来的命令（目前只有步数清零） */
static void MPU_HandleCommand(void)
{
    uint8_t cmd;

    while (xQueueReceive(g_mpu_cmd_queue, &cmd, 0U) == pdTRUE) {
        if (cmd == MPU_CMD_RESET_STEPS) {
            s_result.steps = 0U;
            s_result.motion = 0U;
            s_result.energy = 0U;
            s_last_step_tick = 0U;
            s_last_active_tick = xTaskGetTickCount();
            s_armed = 1U;
            s_step_pending = 1U;
            MPU_Publish();
        }
    }
}

/** FreeRTOS 任务：100Hz 采样 + 20Hz 上屏 */
void MPU6050_Task_Entry(void *pvParameters)
{
    uint8_t raw[6];
    uint8_t init_ret;
    uint8_t err_cnt = 0U;
    int16_t ax;
    int16_t ay;
    int16_t az;
    TickType_t wake;
    TickType_t last_pub;

    (void)pvParameters;

    s_result.status = MPU6050_ERR_COMM;
    s_result.motion = 0U;
    s_result.steps  = 0U;
    s_result.energy = 0U;

    wake = xTaskGetTickCount();
    last_pub = wake;

    /* 上电后探测并配置；失败则每 2 秒重试一次 */
    init_ret = MPU_InitDevice();
    while (init_ret != 0U) {
        s_result.status = MPU6050_ERR_NODEV;
        MPU_Publish();
        vTaskDelay(pdMS_TO_TICKS(2000U));
        init_ret = MPU_InitDevice();
    }

    s_result.status = MPU6050_OK;
    s_last_active_tick = xTaskGetTickCount();
    MPU_Publish();

    for (;;) {
        MPU_HandleCommand();

        /* 绝对节拍，10ms 一次，采样率 100Hz */
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(10U));

        if (MPU_ReadBytes(s_dev_addr, MPU_REG_ACCEL_XOUT_H, 6U, raw) != 0U) {
            err_cnt++;
            if ((err_cnt >= 3U) && (s_result.status != MPU6050_ERR_COMM)) {
                s_result.status = MPU6050_ERR_COMM;
                MPU_Publish();
            }
            continue;
        }

        err_cnt = 0U;
        if (s_result.status != MPU6050_OK) {
            s_result.status = MPU6050_OK;
            MPU_Publish();
        }

        ax = (int16_t)((uint16_t)(raw[0] << 8) | (uint16_t)raw[1]);
        ay = (int16_t)((uint16_t)(raw[2] << 8) | (uint16_t)raw[3]);
        az = (int16_t)((uint16_t)(raw[4] << 8) | (uint16_t)raw[5]);
        MPU_ProcessAccel(ax, ay, az);

        /* 平时 20Hz 刷新，计到步时立即刷新一次 */
        if ((s_step_pending != 0U) ||
            ((xTaskGetTickCount() - last_pub) >= pdMS_TO_TICKS(50U))) {
            last_pub = xTaskGetTickCount();
            s_step_pending = 0U;
            MPU_Publish();
        }
    }
}
