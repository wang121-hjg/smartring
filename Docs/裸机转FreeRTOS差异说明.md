# 裸机 → FreeRTOS 移植差异说明（对照学习用）

工程：`C:\Users\Lenovo\Desktop\Demo_Code`（STM32F103ZE + 野火指南者，Keil MDK 5.15 / ARMCC 5.05）
分支：`freertos-task`（原裸机版保留在 `main` 分支）

---

## 1. 目录结构对比

### 裸机版
```
Demo_Code/
├── Libraries/          CMSIS + 标准外设库
├── Project/RVMDK（uv4）/iSO-STM32.uvprojx
└── User/
    ├── main.c          ← while(1) 大循环，所有业务都在这里
    ├── led.c/h         BSP：只有 GPIO 初始化 + 宏
    ├── beep.c/h        BSP：只有 GPIO 初始化 + 宏
    ├── key.c/h         业务：EXTI 中断 + SysTick 换色 + 串口命令执行
    ├── usart.c/h       业务：接收中断里回显 + 执行命令
    ├── dht11.c/h       BSP：SysTick->VAL 做微秒计时
    └── stm32f10x_it.c  中断入口：SysTick / EXTI0 / EXTI15_10 / USART1
```

### FreeRTOS 版
```
Demo_Code/
├── Libraries/               CMSIS + 标准外设库（未改动）
├── Middlewares/FreeRTOS/    ★ 新增：内核源码 + ARM_CM3 移植 + heap_4 + LICENSE.md
├── Project/RVMDK（uv4）/iSO-STM32.uvprojx   新增 FREERTOS 分组与头文件路径
├── Docs/                    ★ 新增：本说明
└── User/
    ├── main.c               只做「初始化硬件 + 创建主任务 + 启动调度器」
    ├── task.c               ★ 新增：主任务（建队列 + 建 5 个子任务 + 自删）
    ├── app_task.h           ★ 新增：队列/命令/事件类型、优先级宏
    ├── FreeRTOSConfig.h     ★ 新增：FreeRTOS 唯一配置入口
    ├── LED_task.c/h         BSP → 任务：GPIO 初始化 + 七色循环任务
    ├── BEEP_task.c/h        BSP → 任务：GPIO 初始化 + 蜂鸣器开关任务
    ├── KEY_task.c/h         业务 → 任务：20ms 轮询 + 边沿检测
    ├── UART_task.c/h        业务 → 任务：中断只投递事件，任务里回显/解析/上报
    ├── DHT11_task.c/h       BSP → 任务：DWT 计时 + 2 秒采集任务
    └── stm32f10x_it.c       只剩 USART1_IRQHandler（SysTick/PendSV/SVC 归 FreeRTOS）
```

---

## 2. 文件改名对照表

| 裸机版 | FreeRTOS 版 | 说明 |
|---|---|---|
| `User/led.c/h` | `User/LED_task.c/h` | `LED_Init()` → `LED_Task_Init()`，新增 `LED_Task_Entry()` |
| `User/beep.c/h` | `User/BEEP_task.c/h` | `BEEP_Init()` → `BEEP_Task_Init()`，新增 `BEEP_Task_Entry()` |
| `User/key.c/h` | `User/KEY_task.c/h` | 去掉 EXTI/NVIC/SysTick，新增 `KEY_Task_Entry()` |
| `User/usart.c/h` | `User/UART_task.c/h` | `USART1_Init()` → `UART_Task_Init()`，新增 `UART_Task_Entry()` |
| `User/dht11.c/h` | `User/DHT11_task.c/h` | `DHT11_Read()` → `DHT11_Task_Read()`，新增 `DHT11_Task_Entry()` |
| — | `User/task.c` | 主任务（主任务源文件名按要求叫 `task.c`） |
| — | `User/app_task.h` | 主任务头文件。**故意不叫 `task.h`**，因为 FreeRTOS 内核自带 `task.h`，而 `User` 目录在 Keil 头文件搜索路径里排最前，同名会遮蔽内核头文件 |

> 每个 `xxx_task.c` 都遵守同一套约定：`<模块>_Task_Init()`（硬件初始化）+ `<模块>_Task_Entry(void *pvParameters)`（FreeRTOS 任务入口）。

---

## 3. main.c 差异（要求 2）

**裸机版**
```c
int main(void)
{
    KEY_Init();          /* 里面顺带配了 EXTI + NVIC + SysTick */
    USART1_Init();
    DHT11_Init();
    while (1) {                          /* ← 业务大循环 */
        status = DHT11_Read(&h, &t);     /* 阻塞读传感器 */
        USART1_SendString("Temp: ");     /* 阻塞发串口 */
        ...
        DHT11_Delay_ms(2000);            /* 阻塞空转 2 秒 */
    }
}
```

**FreeRTOS 版**
```c
int main(void)
{
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);   /* 4 位全作抢占优先级 */

    LED_Task_Init();      /* 只配外设 */
    BEEP_Task_Init();
    KEY_Task_Init();
    UART_Task_Init();
    DHT11_Task_Init();

    App_CreateMainTask();   /* 创建主任务，主任务再建 5 个业务子任务 */
    vTaskStartScheduler();  /* 启动调度器，main 不再返回 */

    for (;;) { }            /* 只有堆不足启动失败才会到这里 */
}
```

要点：
- `while(1)` 业务大循环**彻底删除**，main 不再参与任何业务。
- 主任务在 `task.c` 的 `Start_Task()` 里：建队列 → 建 5 个子任务 → `vTaskDelete(NULL)` 自删。

---

## 4. 五个模块的差异

### 4.1 LED（要求 5：功能不变）

| 项 | 裸机 | FreeRTOS |
|---|---|---|
| 初始化 | `LED_Init()` | `LED_Task_Init()`（GPIO 配置完全一样） |
| 七色循环 | `key.c` 的 `SysTick_Handler` 每 1ms 累加，满 500ms 在**中断里**换色 | `LED_Task_Entry()` 用 `xQueueReceive(队列, &cmd, pdMS_TO_TICKS(500))` 的**超时**换色 |
| 开/关来源 | `KEY_ExecuteCmd()` / EXTI 中断直接改全局标志 | 队列命令 `LED_CMD_START_CYCLE / STOP / TOGGLE` |
| 状态变量 | `static volatile` 全局 + `__disable_irq()` 临界区 | 任务私有局部变量（每个任务栈各一份，天然不冲突） |

### 4.2 BEEP

| 项 | 裸机 | FreeRTOS |
|---|---|---|
| 写 PA8 的地方 | K2 的 EXTI 中断、串口 IDLE 中断（多上下文抢同一个引脚） | 只有 `BEEP_Task_Entry()` 一个任务独占写 |
| 控制方式 | 中断里直接 `BEEP_ON()/BEEP_OFF()` | 队列命令 `BEEP_CMD_ON / OFF / TOGGLE` |

### 4.3 KEY（变化最大）

| 项 | 裸机 | FreeRTOS |
|---|---|---|
| 触发方式 | EXTI_Line0 / EXTI_Line13 上升沿中断 | `KEY_Task_Entry()` 每 **20ms 轮询** + 上升沿检测 |
| 消抖 | 中断里软件空循环 `Key_SoftDelay(50000)` | 20ms 轮询周期天然消抖 |
| SysTick | `SysTick_Config(72000)` 1ms 节拍，换色用 | 不再使用，SysTick 归 FreeRTOS（10ms 一节拍） |
| 业务 | 中断里翻转标志 + 写 LED/蜂鸣器 | 只往队列发 `LED_CMD_TOGGLE` / `BEEP_CMD_TOGGLE` |
| 好处 | — | 少 2 个中断向量；按键状态不与串口命令抢同一份标志 |

### 4.4 UART

| 项 | 裸机 | FreeRTOS |
|---|---|---|
| 中断里做什么 | 读字节 → 解析命令 → 回显 → 写 LED/蜂鸣器（一大段业务） | 只调 `xQueueSendFromISR()` 投递一个 `UART_Event_t` 就返回 |
| 帧结束判断 | IDLE 空闲中断 | 去掉，1 字节 = 1 个事件 |
| 命令解析/回显 | 中断里 | `UART_Task_Entry()` 里 |
| 中断优先级 | 抢占优先级 2（KEY_Init 里设的分组 2） | 抢占优先级 **5**（= `configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY`），FreeRTOS 硬性要求 |
| DHT11 上报 | main 循环里直接发 | DHT11 任务投 `UART_EVT_DHT` 事件，由 UART 任务统一串行发送 |

### 4.5 DHT11

| 项 | 裸机 | FreeRTOS |
|---|---|---|
| 采集位置 | `main()` 的 `while(1)` | `DHT11_Task_Entry()`，周期 `vTaskDelay(2000ms)` |
| 微秒计时 | `SysTick->VAL`（24 位，1ms 回绕） | Cortex-M3 **DWT CYCCNT**（32 位，72MHz，约 59 秒回绕） |
| 为什么改计时 | — | SysTick 已归 FreeRTOS，10ms 才进一次中断，且临界区/挂起调度时计数不可靠；DHT11 单总线要求 20~40us 级时序 |
| 时序保护 | 不关中断 | `vTaskSuspendAll()` / `xTaskResumeAll()` 暂停任务切换（**不关中断**，串口仍能收） |
| 结果去向 | 直接串口打印 | 投 `UART_EVT_DHT` 事件给 UART 任务 |

---

## 5. 调度配置（要求 3）

全部集中在 `User/FreeRTOSConfig.h`：

| 配置 | 值 | 含义 |
|---|---|---|
| `configUSE_PREEMPTION` | 1 | 抢占式调度 |
| `configUSE_TIME_SLICING` | 1 | 同优先级时间片轮转 |
| `configTICK_RATE_HZ` | **100** | SysTick 每 **10ms** 一次 = 一个时间片 10ms |
| `configCPU_CLOCK_HZ` | 72000000 | SysTick 时钟源 |
| `configMAX_PRIORITIES` | 5 | 优先级 0~4 |
| `configTOTAL_HEAP_SIZE` | 12KB | heap_4 静态堆 |
| `configUSE_TIMERS` | 0 | 不用软件定时器，不编译 `timers.c` |

任务优先级（`app_task.h`）：

| 任务 | 优先级 | 说明 |
|---|---|---|
| `Start_Task`（主任务） | 3 | 建完子任务后自删 |
| `LED / BEEP / KEY / UART / DHT11` | **2（全部相同）** | 同优先级 → 时间片轮转 |

时间片到期时的执行链：
```
SysTick 每 10ms 中断 → xPortSysTickHandler()（port.c）
   → 检查同优先级就绪任务 → 置位 PendSV
   → xPortPendSVHandler() 保存当前任务现场到它自己的栈 → 恢复下一个任务的现场
```

---

## 6. 任务上下文与"不让 CPU"（要求 4）

- 每个任务有**独立的栈**（`xTaskCreate` 的第 3 个参数，单位：字）。
  本工程：LED 192、BEEP 128、KEY 192、UART 256、DHT11 256、主任务 256。
- 任务被切走时，FreeRTOS 把 R0~R15、PSR 等寄存器压入**该任务自己的栈**；
  切回来时再弹出，任务从被打断的那一行继续执行，**不需要任务自己写"保存现场"代码**。
- 任务主动让出 CPU 的三种方式（本工程都用了）：
  - `vTaskDelay(pdMS_TO_TICKS(n))` —— 定时阻塞（KEY 20ms、DHT11 2000ms）
  - `xQueueReceive(队列, &数据, 超时)` —— 等消息阻塞（LED/BEEP/UART）
  - 时间片到期被 SysTick 强制切走 —— 即使任务没执行完也不会长期霸占 CPU
- **唯一的例外**：DHT11 读取约 25ms 期间用 `vTaskSuspendAll()` 暂停调度，
  这是单总线时序的硬性要求（40 位数据不能被时间片轮转打断），只发生在采集瞬间。
- 空闲时 CPU 由 FreeRTOS 的 Idle 任务接管（`configIDLE_SHOULD_YIELD=1`）。

---

## 7. 任务间通信一览

| 队列 | 元素类型 | 生产者 | 消费者 |
|---|---|---|---|
| `g_led_cmd_queue` | `uint8_t`（`LED_CMD_*`） | KEY 任务、UART 任务 | LED 任务 |
| `g_beep_cmd_queue` | `uint8_t`（`BEEP_CMD_*`） | KEY 任务、UART 任务 | BEEP 任务 |
| `g_uart_event_queue` | `UART_Event_t` | USART1 ISR（`UART_EVT_RX`）、DHT11 任务（`UART_EVT_DHT`） | UART 任务 |

裸机版靠 `volatile` 全局变量 + `__disable_irq()` 传递状态；RTOS 版全部走队列。

---

## 8. 中断相关的硬性规则

1. `main()` 第一行必须 `NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4)`，
   FreeRTOS 断言会检查分组。
2. 任何调用 `xxxFromISR()` 的中断，其 NVIC 优先级数值必须 **>= 5**
   （`configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY`）。
   本工程只有 USART1 中断调用了 `xQueueSendFromISR()`，已设为 5。
3. `SysTick / PendSV / SVC` 三个向量由 FreeRTOS 移植层接管，
   `FreeRTOSConfig.h` 里用宏改名，`stm32f10x_it.c` **不能再定义**这三个函数。

---

## 9. 编译验证结果

- 工具链：Keil MDK 5.15.0 / Armcc V5.05.0.168 / ArmLink V5.05.0.163
- 20 个源文件全部编译通过，**0 Error / 0 Warning**
- 链接生成 `iSO-STM32.axf`，`fromelf` 生成 `iSO-STM32.hex`
- 内存占用：RO 15.40 kB / RW 13.95 kB（STM32F103ZE 有 512KB Flash、64KB SRAM，充裕）

> 尚未烧录到板子实测；行为预期与裸机版一致（K1 七色循环、K2 蜂鸣器、
> 串口 `1/2/3/4` 命令、DHT11 每 2 秒上报 `Temp: xx C  Hum: xx %`）。

---

## 10. 组件来源与许可（要求 7）

| 项 | 内容 |
|---|---|
| 组件 | FreeRTOS Kernel **V10.5.1** |
| 来源 | https://github.com/FreeRTOS/FreeRTOS-Kernel |
| 许可证 | **MIT License**，全文见 `Middlewares/FreeRTOS/LICENSE.md` |
| 商用 | MIT 允许商用、修改、再分发；再分发时必须保留版权声明与许可文本 |
| 移植层 | `portable/RVDS/ARM_CM3`（Keil MDK ARMCC 5，Cortex-M3） |
| 内存管理 | `portable/MemMang/heap_4.c` |
| 本工程自有代码 | `User/` 下所有 `xxx_task.c/h`、`task.c`、`app_task.h`、`main.c` |

源码内已在 `app_task.h`、`task.c`、`FreeRTOSConfig.h` 三个文件头部标注来源与许可。

---

## 11. V2.1 修复记录（针对"LED 只亮红色 / 换色很卡 / 蜂鸣器不灵敏"）

现象：改造后 LED 长时间停在红色、换色明显卡顿，按 K2 蜂鸣器反应迟钝。

排查后定位到三处问题，全部与"把裸机逻辑搬进 RTOS"时的实现细节有关：

### 11.1 DHT11 读取把整个系统拖住（主因）

| 项 | V2.0（有问题） | V2.1（已修） |
|---|---|---|
| 微秒时基 | DWT `CYCCNT`（本板裸机版特意注明"不碰 DWT"） | `SysTick->VAL` + 重载回绕处理（与裸机版同一套写法） |
| 20ms 起始信号 | `DHT11_Delay_us(20000)` 忙等，且处于 `vTaskSuspendAll()` 期间 | `vTaskDelay(20ms)`，期间其它任务照常运行 |
| 挂起调度的时长 | 约 25ms（含 20ms 忙等） | 约 4ms（只包住"释放总线 + 读 40 位"） |
| 时基失效的后果 | 延时空转到 guard 上限 ≈ 0.8s，读 40 位再空转 ≈ 0.5s，**每 2 秒有 1 秒多全系统不切换任务** | 加了 `dht11_diag_tb` 自检，串口 `5` 命令可查 |

这直接解释了"换色很卡"和"按键不灵敏"：DHT11 每 2 秒读取一次，读取期间任务无法切换，
LED 换色被拖住，按键在这段时间完全无响应，红灯停留时间被明显拉长。

### 11.2 串口行为与裸机不一致（次因）

| 项 | 裸机版 | V2.0（有问题） | V2.1（已修） |
|---|---|---|---|
| 收到字节 | 只缓存成"本帧最后一个字符" | 立刻回显 + 立刻执行命令 | 只缓存，不执行 |
| 一帧结束 | IDLE 中断里执行命令并回显最后一个字符 | 无 IDLE | 恢复 IDLE 事件，行为与裸机一致 |

V2.0 对 RX 引脚上的噪声非常敏感：干扰字节会不停变成控制命令，
LED 被反复打回红灯（表现为"只亮红色"），蜂鸣器被反复翻转（表现为"不灵敏"）。

### 11.3 按键检测

| 项 | V2.0 | V2.1 |
|---|---|---|
| 轮询周期 | 20ms | 10ms |
| 触发条件 | 上升沿即触发，松手抖动会重复触发 | 按下立即触发；连续 2 次（20ms）低电平才认为已松手 |
| 队列投递 | `xQueueSend(..., 0)` 满则丢弃 | 最多等 10ms |

### 11.4 LED 换色计时

V2.0 每轮固定等 500ms 超时，被拖一下周期就往后漂；V2.1 改为**绝对节拍**：
记录上次换色的 tick，每次只等"剩余时间"，被拖延后立即补上，500ms 节奏稳定。

### 11.5 新增诊断

串口发送 `5` 打印运行状态（不影响原有 `1/2/3/4` 功能）：

```
[status] tick=1234 heap=9800 dht_read_us=4100 timebase=1 k1=3 k2=2
```

- `dht_read_us`：挂起调度那段（读 40 位）实际耗时，正常应在 4000us 左右；
  如果是几十万，说明时基异常。
- `timebase`：SysTick->VAL 自检结果，应为 1。
- `k1` / `k2`：累计检测到的按键次数，用来确认按键是否被识别到。

### 11.6 验证

- 20 个源文件 ARMCC 编译 **0 Error / 0 Warning**，armlink 链接成功，fromelf 生成 hex。
- 内存占用：RO 15.87 kB / RW 13.97 kB。
- 仍需在板子上实测确认。

---

## 12. V2.2 修复记录（真正根因：SysTick 时钟源配错，全系统慢 8 倍）

现象：LED 换色要好几秒、DHT11 要过好几分钟才有一次正确读数、按 K1 开灯有明显延时。

### 12.1 根因

`User/FreeRTOSConfig.h` 里写了：

```c
#define configSYSTICK_CLOCK_HZ   (configCPU_CLOCK_HZ)   /* 错误！ */
```

而 RVDS/ARM_CM3 移植层 `port.c` 的约定是：

```c
#ifndef configSYSTICK_CLOCK_HZ
    #define configSYSTICK_CLOCK_HZ          ( configCPU_CLOCK_HZ )
    #define portNVIC_SYSTICK_CLK_BIT_CONFIG ( portNVIC_SYSTICK_CLK_BIT )  /* CLKSOURCE=1 → HCLK */
#else
    #define portNVIC_SYSTICK_CLK_BIT_CONFIG ( 0 )                          /* CLKSOURCE=0 → HCLK/8 */
#endif
```

**只要用户定义了 `configSYSTICK_CLOCK_HZ`，移植层就认为你要用 HCLK/8 计数**，
但重载值仍然按 `configSYSTICK_CLOCK_HZ = 72MHz` 计算：

```
LOAD = 72,000,000 / 100 - 1 = 719,999
实际计数频率 = 72MHz / 8 = 9MHz
=> 一个节拍 = 720,000 / 9,000,000 = 80ms   （应为 10ms）
```

于是**全系统时间慢了 8 倍**：

| 行为 | 期望 | 实际（V2.1 及之前） |
|---|---|---|
| LED 换色 500ms | 0.5 s | **4 s** |
| 按键轮询 10ms | 10 ms | **80 ms**（按 K1 有明显延时） |
| DHT11 上报周期 2s | 2 s | **16 s** |
| DHT11 微秒时序（`SysTick->VAL`） | 1us = 72 计数 | 1us 实际只有 9 计数，**所有微秒等待被放大 8 倍**，单总线时序全错，读取反复失败 |

裸机版没有这个问题，是因为 `SysTick_Config()` 默认把 CLKSOURCE 置 1（走 HCLK）。

### 12.2 修复

删除 `configSYSTICK_CLOCK_HZ` 的定义（要让 SysTick 走 HCLK 就**不能**定义它；
只有确实要用 HCLK/8 时才定义，并且必须写成 `configCPU_CLOCK_HZ / 8`）。

### 12.3 反汇编验证

对 `vPortSetupTimerInterrupt` 反汇编（`fromelf --text -c`）：

| 版本 | 写入 SysTick->CTRL | 时钟源 | LOAD | 实际节拍 |
|---|---|---|---|---|
| V2.1（修复前） | `MOVS r1,#3` → 0b011 | CLKSOURCE=0 → 9MHz | 0xAFC7F | **80 ms** |
| V2.2（修复后） | `MOVS r1,#7` → 0b111 | CLKSOURCE=1 → 72MHz | 0xAFC7F | **10 ms** |

### 12.4 状态命令新增字段

串口发 `5` 会多打印 `tick_us` 和 `mhz`，直接反推当前节拍长度：

```
[status] tick=1234 tick_us=10000 mhz=72 heap=9800 dht_read_us=4100 timebase=1 k1=3 k2=2
```

- `tick_us` 应为 **10000**（=10ms）。若看到 80000，说明时钟源又配错了。
- `mhz` 应为 72（若为 8，说明 HSE/PLL 没起来，系统跑在 HSI 上）。

---

## 13. V2.3 修复记录（按键反应慢 / 温湿度刷新慢）

现象：V2.2 修好时基后，按 K1 灯的亮灭仍然慢、按 K2 蜂鸣器反应时间长，
温湿度刷新也偏慢。

### 13.1 按键：根因是"把 EXTI 改成轮询"反而更慢

V2.1 为了"让每个子任务只管自己业务"，把裸机版的 EXTI 中断删掉，
改成 KEY 任务每 10ms 轮询。但时间片正好也是 10ms，于是：

| 环节 | 裸机版 | V2.1 / V2.2（轮询） | V2.3（EXTI + 通知） |
|---|---|---|---|
| 按键检测 | EXTI 上升沿中断，≈0ms | 等下一次轮询，**最坏 10ms** | EXTI 中断，≈0ms |
| 命令到 LED/BEEP | 中断里直接写 GPIO，≈0ms | 同优先级不抢占，等当前任务让出，**再最坏 10ms** | 通知唤醒，KEY 任务发完命令立刻阻塞，≈0ms |
| **合计** | **微秒级** | **最坏 20ms+** | **微秒级** |

这违反了需求 5「上层功能表现不变」——响应速度比裸机版明显退步。

### 13.2 修法：恢复 EXTI，但 ISR 只发任务通知

裸机版是"中断里直接写 GPIO"，RTOS 版不能照搬（中断里跑业务、
多上下文抢同一个引脚）。正确做法是**中断 + 任务通知**：

```
PA0 上升沿
  -> EXTI0_IRQHandler            （stm32f10x_it.c）
     清 EXTI->PR 标志
     KEY_Task_NotifyFromISR(KEY1_NOTIFY_BIT)   只发通知，不做业务
  -> KEY 任务立刻就绪
     xQueueSend(g_led_cmd_queue, LED_CMD_TOGGLE)
     随后立刻阻塞回 xTaskNotifyWait()
  -> LED 任务被唤醒，LED_HandleCmd() 写 GPIO
```

既保住「每个子任务只管自己业务」的分层，又把响应时间拉回微秒级。

### 13.3 消抖改为按时间判定

V2.1/V2.2 用"连续 2 次采样为低电平"判松手。改成 EXTI 后，**按键抖动会让任务
被反复提前唤醒**，按次数计会被骗过（几次抖动唤醒就凑够"2 次低电平"），
导致一次按键被识别成多次。

V2.3 改成按时间判定：

```c
if (KEY1_PRESSED() != 0U) {
    k1_rel_tick = now;                  /* 还读到高电平：刷新基准时刻 */
} else if ((now - k1_rel_tick) >= pdMS_TO_TICKS(KEY_RELEASE_MS)) {
    k1_armed = 1U;                      /* 持续低电平满 20ms：确认已松手 */
}
```

### 13.4 关键代码改动清单

| 文件 | 改动 |
|---|---|
| `KEY_task.h` | 新增 EXTI 线/IRQn 宏、通知位宏 `KEY1/2_NOTIFY_BIT`；`KEY_RELEASE_STABLE`（次数）→ `KEY_RELEASE_MS`（时间）；新增 `KEY_Task_BindHandle()` / `KEY_Task_NotifyFromISR()` 声明 |
| `KEY_task.c` | `KEY_Task_Init()` 恢复 AFIO + EXTI + NVIC 配置（优先级 = `configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY`）；任务体从"10ms 轮询"改为 `xTaskNotifyWait()` 阻塞；消抖改按时间判定 |
| `stm32f10x_it.c/.h` | 恢复 `EXTI0_IRQHandler` / `EXTI15_10_IRQHandler`，但只清标志 + 发通知 |
| `task.c` | 创建 KEY 任务时取回句柄，创建后立刻 `KEY_Task_BindHandle()` |
| `DHT11_task.h` | `DHT11_PERIOD_MS` 2000 → **1000**（手册允许的最快采样间隔）；新增 `DHT11_RETRY_MS` |
| `DHT11_task.c` | 读取失败时 200ms 后快速重试一次，不必等满一个周期 |
| `UART_task.c` | 启动横幅版本号 → V2.3 |

### 13.5 DHT11 刷新提速

| 项 | V2.2 | V2.3 |
|---|---|---|
| 采集周期 | 2000ms | **1000ms** |
| 读取失败 | 等满 2000ms 才下一次 | **200ms 后快速重试一次** |

1000ms 是 DHT11 手册规定的最快采样间隔（供电后需 1s 越过不稳定期），
再快会读到无效数据，所以这是器件允许的上限。

### 13.6 验证

- 20 个源文件 ARMCC 编译 **0 Error / 0 Warning**，armlink 链接成功，fromelf 生成 hex。
- 内存占用：RO 16.30 kB / RW 13.98 kB。
- 中断向量表已核对（从 hex 反解）：

| 向量 | 地址 | 对应符号 |
|---|---|---|
| IRQ6  | `0x08001DE5` | `EXTI0_IRQHandler` |
| IRQ40 | `0x08001DF9` | `EXTI15_10_IRQHandler` |
| IRQ37 | `0x08001DE1` | `USART1_IRQHandler` |
| 异常15 | `0x08000FF3` | `SysTick_Handler`（FreeRTOS 接管，未被覆盖） |

- 仍需在板子上实测确认。

---

## 14. V2.4 调参：换色提速 + DHT11 周期收精确

这两项都是**参数调整**，不是 bug —— V2.3 的代码逻辑已逐行核对无误。

### 14.1 LED 换色：500ms -> 200ms

500ms 是裸机版原值（`key.h` 的 `COLOR_CHANGE_MS 500UL`），RTOS 版沿用。
换色用绝对节拍计时，逻辑正确、节奏稳定，只是参数偏慢。

现在周期提取到 `LED_task.h` 的 `LED_PERIOD_MS`，可直接改：

```c
#define LED_PERIOD_MS   200U    /* 想更快改 100，想跟裸机一致改回 500 */
```

注意时间片是 10ms，周期会被取整到 10ms 的整数倍。

### 14.2 DHT11：已到硬件下限，只把周期收精确

V2.3 已把周期从 2000ms 压到 **1000ms**，这已经是 DHT11 手册规定的下限：
传感器内部完成一次温湿度转换需要时间，**两次采样间隔不足 1 秒时，
读到的是上一次没刷新完的旧数据**。所以 1000ms 不是软件还能再压的。

V2.4 只做了一处改进 —— 把 `vTaskDelay()` 换成 `vTaskDelayUntil()`：

| 项 | V2.3 `vTaskDelay` | V2.4 `vTaskDelayUntil` |
|---|---|---|
| 语义 | 先睡 1000ms 再干活 | 到绝对时刻再干活 |
| 实际周期 | 1000 + 20(起始信号) + 4(读40位) ≈ **1024ms** | **精确 1000ms** |
| 累积漂移 | 某次读取偏慢会越拖越久 | 不会，自动追回 |

配套改动：`FreeRTOSConfig.h` 新增 `#define INCLUDE_xTaskDelayUntil 1`
（否则链接报 `L6218E: Undefined symbol xTaskDelayUntil`）。

**要更快只能换传感器**：DHT22 / SHT30 的响应时间短得多，不受 1 秒限制。

### 14.3 验证

- FreeRTOSConfig.h 变更后**全量重编** 20 个源文件，0 Error / 0 Warning，链接 + hex 成功。
- 内存占用：RO 16.45 kB / RW 13.98 kB。
- 仍需在板子上实测确认。

---

## 15. V2.5 关键交付：修复"改了没变化"——固件从未同步到烧录目录

### 15.1 真正的问题

用户连续 4 轮反馈"变色慢 / 传感器慢 / 按键慢"，而 V2.1~V2.4 每轮都已改代码并通过编译。
核对时间戳后发现根因：

| 项 | 时间 |
|---|---|
| 用户烧录目录 `Output/iSO-STM32.hex` 的时间 | 16:19（旧版，从未更新） |
| V2.3/V2.4 源码修改时间 | 16:31 ~ 16:38 |

**之前每轮都在独立验证目录（`build_checkN/`）里编译，从未把新固件生成到用户实际烧录的
`Desktop\Demo_Code\Output\`。用户一直烧的是 16:19 的旧固件**，所以每轮修复都"看不到效果"。

### 15.2 本次处理

1. 直接在用户工程目录用 ARMCC 完整重编 20 个源文件（0 Error / 0 Warning），
   armlink 链接，`fromelf` 生成 hex **到 `Desktop\Demo_Code\Output\`（16:44）**。
2. 旧固件备份到 `Output/_old_firmware_backup/`。
3. 新增**上电自检**：main() 在启动调度器前让红灯快闪 3 下（裸机延时）。
   - 看到快闪 3 下 = 烧的是新固件（V2.5+）
   - 没看到 = 烧的还是旧固件
4. 串口横幅升级为 V2.5，并直接打印关键参数 `KEY=EXTI LED=200ms DHT=1000ms tick=10ms`。

### 15.3 硬校验结果（从新 hex 反解）

- 版本字符串 `V2.5` / `KEY=EXTI` / `blinked 3 times` 均内嵌在固件中（FOUND）。
- SysTick 控制寄存器写入 `MOVS r1,#7` → CTRL=0b111，CLKSOURCE=1 → HCLK=72MHz → 节拍 10ms。
- 中断向量：EXTI0 @ `0x08001E75`、EXTI15_10 @ `0x08001E89`、USART1 @ `0x08001E71`，均已挂载。
- 内存占用：RO 16.45 kB / RW 13.98 kB。

### 15.4 当前生效的全部优化（汇总）

| 功能 | 参数/机制 | 位置 |
|---|---|---|
| LED 换色 | 200ms 绝对节拍 | `LED_task.h: LED_PERIOD_MS` |
| 按键 K1/K2 | EXTI 中断 + 任务通知，按下即响应 | `KEY_task.c` / `stm32f10x_it.c` |
| DHT11 | 精确 1000ms（vTaskDelayUntil）+ 失败 200ms 重试 | `DHT11_task.h/.c` |
| 系统节拍 | SysTick HCLK=72MHz，10ms | `FreeRTOSConfig.h`（不定义 configSYSTICK_CLOCK_HZ） |
| 上电自检 | 红灯快闪 3 下 | `main.c: LED_BootBlink()` |

**仍需板子实测确认。** 请烧录 `Output\iSO-STM32.hex`（16:44 那个），上电先看红灯是否快闪 3 下。
