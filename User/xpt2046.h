/**
 * @file    xpt2046.h
 * @brief   XPT2046 四线电阻触摸屏驱动 —— 野火指南者 STM32F103VET6
 *
 * 硬件连接（依据《野火_指南者原理图_2020-05-06.pdf》第 5 页 JP8 WF3.2LCD）：
 *   JP8.23 DCLK   -> PE0   （SPI 时钟，MCU 输出）
 *   JP8.25 DIN    -> PE2   （MOSI，MCU -> XPT2046）
 *   JP8.26 DOUT   -> PE3   （MISO，XPT2046 -> MCU）
 *   JP8.24 CS#    -> PD13  （片选，低有效）
 *   JP8.27 PENIRQ -> PE4   （触摸中断，按下为低）
 *
 * 注意：PD13 曾被旧版 ili9341.c 误当作背光，背光实际是 PD12。
 * 这里使用软件模拟 SPI（CPOL=0 / 上升沿采样命令），不占用硬件 SPI1。
 *
 * 坐标转换：XPT2046 输出 12bit ADC，需经校准矩阵换算成 LCD 像素坐标。
 * 默认参数取自野火《电阻触摸屏—触摸画板》扫描模式 2，
 * 与 ili9341.c 中 MADCTL=0x48（0x08|2<<5）一一对应。
 */
#ifndef __XPT2046_H
#define __XPT2046_H

#include "stm32f10x.h"
#include "ili9341.h"   /* 只为拿到 LCD_SCAN_MODE，保证触摸系数与屏幕方向一致 */

/* ========================= 引脚定义 ========================= */
#define XPT2046_CLK_PORT        GPIOE
#define XPT2046_CLK_PIN         GPIO_Pin_0
#define XPT2046_DIN_PORT        GPIOE
#define XPT2046_DIN_PIN         GPIO_Pin_2
#define XPT2046_DOUT_PORT       GPIOE
#define XPT2046_DOUT_PIN        GPIO_Pin_3
#define XPT2046_CS_PORT         GPIOD
#define XPT2046_CS_PIN          GPIO_Pin_13
#define XPT2046_PENIRQ_PORT     GPIOE
#define XPT2046_PENIRQ_PIN      GPIO_Pin_4

#define XPT2046_CLK_HIGH()      GPIO_SetBits(XPT2046_CLK_PORT, XPT2046_CLK_PIN)
#define XPT2046_CLK_LOW()       GPIO_ResetBits(XPT2046_CLK_PORT, XPT2046_CLK_PIN)
#define XPT2046_DIN_HIGH()      GPIO_SetBits(XPT2046_DIN_PORT, XPT2046_DIN_PIN)
#define XPT2046_DIN_LOW()       GPIO_ResetBits(XPT2046_DIN_PORT, XPT2046_DIN_PIN)
#define XPT2046_DOUT_READ()     GPIO_ReadInputDataBit(XPT2046_DOUT_PORT, XPT2046_DOUT_PIN)
#define XPT2046_CS_LOW()        GPIO_ResetBits(XPT2046_CS_PORT, XPT2046_CS_PIN)
#define XPT2046_CS_HIGH()       GPIO_SetBits(XPT2046_CS_PORT, XPT2046_CS_PIN)
#define XPT2046_PENIRQ_READ()   GPIO_ReadInputDataBit(XPT2046_PENIRQ_PORT, XPT2046_PENIRQ_PIN)

/* PENIRQ 有效电平：按下为低（若你的屏相反，改成 1） */
#ifndef XPT2046_PENIRQ_ACTIVE
#define XPT2046_PENIRQ_ACTIVE   0U
#endif

/* 按下判定方式：
 *   0 = 【默认】纯 ADC 采样判断：连读几次，数值稳定且不在满量程两端才算按下。
 *       这种方式完全不依赖 PENIRQ 引脚（PE4），走线有问题也能用。
 *   1 = 只用 PENIRQ 引脚（PE4 已配内部上拉）。老版本用这个，
 *       一旦 PENIRQ 极性相反或排线没接好，触摸就彻底没反应。 */
#ifndef XPT2046_USE_PENIRQ
#define XPT2046_USE_PENIRQ      0U
#endif

/* ADC 判定按下时的「合理范围」：
 * 没按的时候，电阻屏相当于开路，XPT2046 读数会贴在满量程两端（接近 0 或 4095）
 * 并且抖动很大；按下去之后读数落在中间某个稳定值上。 */
#ifndef XPT2046_RAW_MIN
#define XPT2046_RAW_MIN         250U
#endif
#ifndef XPT2046_RAW_MAX
#define XPT2046_RAW_MAX         3850U
#endif
/* 同一坐标多次采样的最大允许波动；超过说明是噪声（没按），不是有效触摸 */
#ifndef XPT2046_SPREAD_MAX
#define XPT2046_SPREAD_MAX      400U
#endif

/* ========================= 通道命令字（野火约定） ========================= */
/* 0x90: 使 X 方向通电，从 Y 通道采样 -> 得到触摸 X 方向 ADC
 * 0xD0: 使 Y 方向通电，从 X 通道采样 -> 得到触摸 Y 方向 ADC
 * 均为 12bit / 差分 / 省电模式。 */
#define XPT2046_CMD_X           0x90U
#define XPT2046_CMD_Y           0xD0U

/* ========================= 校准系数 ========================= */
/* 换算公式：
 *   LCD_X = A*rawX + B*rawY + C
 *   LCD_Y = D*rawX + E*rawY + F
 *
 * 野火官方 8 组默认系数放在 xpt2046.c 里，XPT2046_Init() 会按
 * ili9341.h 的 LCD_SCAN_MODE 自动选用对应的那一组 —— 所以你改屏幕方向时
 * 触摸系数会跟着一起切换，不用手动改。
 *
 * 如果你的屏触摸偏移/不响应，有两个办法：
 *   1) 把 XPT2046_CAL_CUSTOM 置 1，填下面 6 个宏（点屏幕四角、读串口打印的
 *      TP raw X/Y，解方程算出 6 个系数）；
 *   2) 运行时调用 XPT2046_SetCalibration() 动态设置。 */
#ifndef XPT2046_CAL_CUSTOM
#define XPT2046_CAL_CUSTOM      0U
#endif

#ifndef XPT2046_CAL_A
#define XPT2046_CAL_A           0.0f
#endif
#ifndef XPT2046_CAL_B
#define XPT2046_CAL_B           0.0f
#endif
#ifndef XPT2046_CAL_C
#define XPT2046_CAL_C           0.0f
#endif
#ifndef XPT2046_CAL_D
#define XPT2046_CAL_D           0.0f
#endif
#ifndef XPT2046_CAL_E
#define XPT2046_CAL_E           0.0f
#endif
#ifndef XPT2046_CAL_F
#define XPT2046_CAL_F           0.0f
#endif

#define XPT2046_SAMPLES         5U     /* 每次坐标采样次数（去极值后取平均） */

/* 调试开关：置 1 后，每次触摸会通过 UART 打印原始 AD 值，
 * 方便在屏幕上点击四角后重新计算 XPT2046_CAL_* 六个系数。 */
#ifndef XPT2046_DEBUG_RAW
#define XPT2046_DEBUG_RAW       1U
#endif

/* ========================= 接口 ========================= */
void     XPT2046_Init(void);
uint8_t  XPT2046_IsPressed(void);
void     XPT2046_ReadRaw(uint16_t *x, uint16_t *y);
uint8_t  XPT2046_ReadPixel(uint16_t *px, uint16_t *py);
void     XPT2046_SetCalibration(float a, float b, float c,
                                float d, float e, float f);

#endif /* __XPT2046_H */
