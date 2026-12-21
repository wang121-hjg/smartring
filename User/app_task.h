#ifndef APP_TASK_H
#define APP_TASK_H

/*
 * ============================================================================
 * 【组件来源与许可 —— 商用必读】
 *   本工程使用的 RTOS 内核：FreeRTOS Kernel V10.5.1
 *   官方来源：https://github.com/FreeRTOS/FreeRTOS-Kernel  (tag: V10.5.1)
 *   许可证  ：MIT License，许可全文见 Middlewares/FreeRTOS/LICENSE.md
 *   商用    ：MIT 允许商用、修改、再分发；再分发时必须保留版权声明与许可文本
 *   移植层  ：portable/RVDS/ARM_CM3（Keil MDK ARMCC 5，STM32F103 Cortex-M3）
 * ============================================================================
 *
 * 【为什么本文件不叫 task.h】
 *   FreeRTOS 内核自带 task.h（任务 API），而 User 目录在 Keil 的头文件搜索
 *   路径里排在最前。若这里也放一个 task.h，#include "task.h" 会先命中本目录，
 *   内核的任务 API 就找不到了。所以：主任务源文件按要求命名为 task.c，
 *   它的头文件改名为 app_task.h。
 */

#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"          /* 命中的是 FreeRTOS 内核的 task.h */

/* ---------------- 调度参数（与 FreeRTOSConfig.h 配套） ---------------- */
#define APP_MAIN_TASK_PRIORITY   3     /* 主任务：建完子任务后自删 */
#define APP_SUB_TASK_PRIORITY    2     /* 业务子任务：全部同一优先级 */
#define APP_MAIN_TASK_STACK      256   /* 单位：字（word），1 字 = 4 字节 */

/* ---------------- 阶段开关 ----------------
 * 1 = 仅阶段1：LCD 基础显示（英文/数字/简单字符），不上触摸
 * 2 = 阶段1+2：加入 XPT2046 触摸 + back/abort 虚拟按键
 * 3 = 阶段1+2+3：再把 DHT11 温湿度显示到屏幕上
 * 4 = 全部：阶段4 分屏显示（上半数据区 / 下半控制区，带分区标题栏）
 *
 * 建议：先在 1 下确认屏幕点亮、字符正常，再逐档调到 3/4。
 */
#ifndef APP_STAGE
#define APP_STAGE                3
#endif

/* 调度策略（FreeRTOSConfig.h 中已开启）：
 *   configUSE_PREEMPTION = 1  固定优先级 + 抢占式
 *   configUSE_TIME_SLICING = 1 同优先级时间片轮转
 *   configTICK_RATE_HZ = 100   SysTick 每 10ms 一次 => 一个时间片 = 10ms */

/* ---------------- LED 命令（KEY / UART -> LED 任务） ---------------- */
#define LED_CMD_STOP             0U    /* 灭灯并停止循环 */
#define LED_CMD_START_CYCLE      1U    /* 从红灯开始七色循环 */
#define LED_CMD_TOGGLE           2U    /* 翻转：开<->关 */

/* ---------------- BEEP 命令（KEY / UART -> BEEP 任务） ---------------- */
#define BEEP_CMD_OFF             0U
#define BEEP_CMD_ON              1U
#define BEEP_CMD_TOGGLE          2U

/* ---------------- DHT11 采集结果 ---------------- */
typedef struct
{
    uint8_t status;          /* DHT11_OK / DHT11_ERR_TIMEOUT / DHT11_ERR_CHECKSUM */
    uint8_t humidity;
    uint8_t temperature;
} DHT11_Result_t;

/* ---------------- MPU6050 采集/计步结果 ---------------- */
#define MPU6050_OK              0U   /* 初始化成功、通信正常 */
#define MPU6050_ERR_NODEV       1U   /* 没找到 MPU6050（检查 PB6/PB7 与供电） */
#define MPU6050_ERR_COMM        2U   /* 通信失败（I2C 超时 / NACK） */

typedef struct
{
    uint8_t  status;          /* MPU6050_OK / MPU6050_ERR_xxx */
    uint8_t  motion;          /* 0=IDLE，1=正在晃动 */
    uint16_t steps;           /* 累计步数（晃一下记一步，最大 9999） */
    uint16_t energy;          /* 最近一次晃动能量，调试用 */
} MPU6050_Result_t;

/* ---------------- 串口事件（USART ISR / DHT11 任务 -> UART 任务） ---------------- */
#define UART_EVT_RX              0U    /* ISR 收到一个字节（只缓存，不执行） */
#define UART_EVT_DHT             1U    /* DHT11 任务送来一组采集结果 */
#define UART_EVT_IDLE            2U    /* ISR 检测到线路空闲（一帧结束） */

typedef struct
{
    uint8_t        type;
    char           ch;       /* UART_EVT_RX 时有效 */
    DHT11_Result_t dht;      /* UART_EVT_DHT 时有效 */
} UART_Event_t;

/* ---------------- UI 命令（触摸按键 / 电容按键 -> UI 任务） ---------------- */
#define UI_CMD_BACK             0U    /* 返回主界面 */
#define UI_CMD_ABORT            1U    /* 中止：关灯 + 关蜂鸣器 */

/* ---------------- MPU6050 命令（UI 任务 -> MPU6050 任务） ---------------- */
#define MPU_CMD_RESET_STEPS     0U    /* 长按步数卡片：步数清零 */

/* ---------------- 队列句柄（在 task.c 中创建） ---------------- */
extern QueueHandle_t g_led_cmd_queue;     /* 元素：uint8_t 命令 */
extern QueueHandle_t g_beep_cmd_queue;    /* 元素：uint8_t 命令 */
extern QueueHandle_t g_uart_event_queue;  /* 元素：UART_Event_t */
extern QueueHandle_t g_ui_cmd_queue;      /* 元素：uint8_t UI_CMD_xxx */
extern QueueHandle_t g_dht_display_queue; /* 元素：DHT11_Result_t */
extern QueueHandle_t g_mpu_display_queue; /* 元素：MPU6050_Result_t */
extern QueueHandle_t g_mpu_cmd_queue;     /* 元素：uint8_t MPU_CMD_xxx */

/* ---------------- 主任务接口 ---------------- */
void App_CreateMainTask(void);            /* main.c 调用：创建主任务 */

#endif /* APP_TASK_H */
