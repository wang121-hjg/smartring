/**
 * @file    MPU6050_task.h
 * @brief   MPU6050 三轴加速度计 —— 软件 I2C(PB6/PB7) + 晃动计步 FreeRTOS 任务
 *
 * 硬件连接（野火指南者）：
 *   SCL -> PB6，SDA -> PB7
 *   板上 R4/R5 4.7k 上拉到 3V3，所以 GPIO 配成开漏输出即可，
 *   读电平时直接读 IDR（开漏输出高 = 释放总线）。
 *   MPU6050 的 AD0 接法未知，初始化时会自动探测 0x68 / 0x69 两个地址。
 *
 * 计步算法（答辩演示用"晃一下算一步"）：
 *   100Hz 采样加速度，用相邻三轴差值之和作为"晃动能量"，
 *   超过高阈值且距上次计步 >= 250ms 记一步；能量回落到低阈值后重新使能。
 *   这样一次连续晃动只记一步，不会在抖动过程中重复计数。
 *
 * 本模块遵循工程约定：<模块>_Task_Init() 只配外设，
 * <模块>_Task_Entry() 是 FreeRTOS 任务入口。
 */
#ifndef __MPU6050_TASK_H
#define __MPU6050_TASK_H

#include "stm32f10x.h"
#include "app_task.h"

/* ---------------- 软件 I2C 引脚 ---------------- */
#define MPU_I2C_PORT            GPIOB
#define MPU_I2C_CLK             RCC_APB2Periph_GPIOB
#define MPU_I2C_SCL_PIN         GPIO_Pin_6
#define MPU_I2C_SDA_PIN         GPIO_Pin_7

/* ---------------- MPU6050 寄存器 ---------------- */
#define MPU_REG_SMPLRT_DIV      0x19U
#define MPU_REG_CONFIG          0x1AU
#define MPU_REG_GYRO_CONFIG     0x1BU
#define MPU_REG_ACCEL_CONFIG    0x1CU
#define MPU_REG_ACCEL_XOUT_H    0x3BU
#define MPU_REG_PWR_MGMT_1      0x6BU
#define MPU_REG_PWR_MGMT_2      0x6CU
#define MPU_REG_WHO_AM_I        0x75U

/* AD0=0 -> 0x68，AD0=1 -> 0x69；这里存的是"写地址" */
#define MPU_ADDR_AD0_LOW        0xD0U
#define MPU_ADDR_AD0_HIGH       0xD2U

/* ---------------- 计步参数 ----------------
 * 加速度量程 ±2g，灵敏度 16384 LSB/g。
 * 差值绝对值之和：静止时只有几十~几百 LSB，晃动一下会到几千 LSB。 */
#define MPU_STEP_ENERGY_HIGH    9000U    /* 超过此值认为出现一次有效晃动 */
#define MPU_STEP_ENERGY_LOW     3000U    /* 回落到此值以下才允许计下一步 */
#define MPU_STEP_MIN_GAP_MS     250U     /* 两次计步的最小间隔，防重复计数 */
#define MPU_ACTIVE_TIMEOUT_MS   1200U    /* 多久没有晃动就回到 IDLE */

/* ---------------- 对外接口 ---------------- */
void MPU6050_Task_Init(void);              /* main.c 调用：只初始化 PB6/PB7 */
void MPU6050_Task_Entry(void *pvParameters); /* FreeRTOS 任务入口 */

#endif /* __MPU6050_TASK_H */
