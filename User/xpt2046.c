/**
 * @file    xpt2046.c
 * @brief   XPT2046 四线电阻触摸屏驱动实现（软件模拟 SPI）
 *
 * 通讯流程：CS 拉低 -> 发 8bit 通道命令 -> 读 12bit ADC -> CS 拉高。
 * 命令 0x90 得到 X 方向 ADC，0xD0 得到 Y 方向 ADC（野火约定）。
 * 原始数据经 6 参数校准矩阵换算为 240x320 像素坐标。
 */

#include "xpt2046.h"

/* 野火官方默认触摸校准系数（下标 = LCD_SCAN_MODE 0~7）
 * 每行顺序：dX_X, dX_Y, dX, dY_X, dY_Y, dY
 *   LCD_X = dX_X*rawX + dX_Y*rawY + dX
 *   LCD_Y = dY_X*rawX + dY_Y*rawY + dY
 * 必须与 ili9341.h 的扫描方式一致，否则触摸坐标会偏移或镜像。 */
static const float s_touch_para[8][6] = {
    { -0.006464f, -0.073259f,  280.358032f,  0.074878f,  0.002052f,   -6.545977f }, /* 0 竖屏 */
    {  0.086314f,  0.001891f,  -12.836658f, -0.003722f, -0.065799f,  254.715714f }, /* 1 横屏 */
    {  0.002782f,  0.061522f,  -11.595689f,  0.083393f,  0.005159f,  -15.650089f }, /* 2 竖屏 */
    {  0.089743f, -0.000289f,  -20.612209f, -0.001374f,  0.064451f,  -16.054003f }, /* 3 横屏 */
    {  0.000767f, -0.068258f,  250.891769f, -0.085559f, -0.000195f,  334.747650f }, /* 4 竖屏 */
    { -0.084744f,  0.000047f,  323.163147f, -0.002109f, -0.066371f,  260.985809f }, /* 5 横屏 */
    { -0.001848f,  0.066984f,  -12.807136f, -0.084858f, -0.000805f,  333.395386f }, /* 6 竖屏(野火默认) */
    { -0.085470f, -0.000876f,  334.023163f, -0.003390f,  0.064725f,   -6.211169f }  /* 7 横屏 */
};

/* 校准系数（运行时可改，方便串口动态标定） */
static float s_cal_a = 0.0f;
static float s_cal_b = 0.0f;
static float s_cal_c = 0.0f;
static float s_cal_d = 0.0f;
static float s_cal_e = 0.0f;
static float s_cal_f = 0.0f;

/**
 * @brief  软件 SPI 位延时
 * @note   不依赖 SysTick，调度器启动前后都能用。
 *         72MHz 下约 0.5us，满足 XPT2046 的 >100ns 建立/保持时间。
 */
static void XPT2046_DelayBit(void)
{
    volatile uint8_t i;
    for (i = 0U; i < 12U; i++) {
        /* 空循环 */
    }
}

/**
 * @brief  转换等待（命令发完后 XPT2046 需要一点时间完成 ADC 转换）
 */
static void XPT2046_DelayConvert(void)
{
    volatile uint16_t i;
    for (i = 0U; i < 200U; i++) {
        /* 约 8~10us */
    }
}

/**
 * @brief  初始化触摸引脚
 *   CLK/DIN/CS 推挽输出；DOUT 浮空输入；PENIRQ 必须带上拉
 * @note   XPT2046 的 PENIRQ 是开漏输出，悬空会随机读到高/低电平，
 *         表现为"有时一直按住、有时完全点不动"。
 */
void XPT2046_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOE | RCC_APB2Periph_GPIOD, ENABLE);

    /* --- 输出：CLK / DIN / CS --- */
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;

    gpio.GPIO_Pin = XPT2046_CLK_PIN | XPT2046_DIN_PIN;
    GPIO_Init(XPT2046_CLK_PORT, &gpio);

    gpio.GPIO_Pin = XPT2046_CS_PIN;
    GPIO_Init(XPT2046_CS_PORT, &gpio);

    /* --- DOUT：浮空输入（由芯片驱动） --- */
    gpio.GPIO_Pin  = XPT2046_DOUT_PIN;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(XPT2046_DOUT_PORT, &gpio);

    /* --- PENIRQ：上拉输入（芯片开漏，必须上拉） --- */
    gpio.GPIO_Pin  = XPT2046_PENIRQ_PIN;
    gpio.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(XPT2046_PENIRQ_PORT, &gpio);

    XPT2046_CS_HIGH();       /* 未选中 */
    XPT2046_DIN_LOW();
    XPT2046_CLK_LOW();

    /* 载入校准系数 */
#if (XPT2046_CAL_CUSTOM != 0U)
    s_cal_a = XPT2046_CAL_A;
    s_cal_b = XPT2046_CAL_B;
    s_cal_c = XPT2046_CAL_C;
    s_cal_d = XPT2046_CAL_D;
    s_cal_e = XPT2046_CAL_E;
    s_cal_f = XPT2046_CAL_F;
#else
    {
        uint8_t m = (uint8_t)LCD_SCAN_MODE;
        if (m > 7U) {
            m = 6U;   /* 野火默认竖屏 */
        }
        s_cal_a = s_touch_para[m][0];
        s_cal_b = s_touch_para[m][1];
        s_cal_c = s_touch_para[m][2];
        s_cal_d = s_touch_para[m][3];
        s_cal_e = s_touch_para[m][4];
        s_cal_f = s_touch_para[m][5];
    }
#endif
}

/**
 * @brief  采样一组原始 AD 值并判断是否为「有效触摸」
 * @param  x,y  输出原始 AD 值（仅在返回 1 时有效）
 * @retval 1=有效触摸  0=没按或采样无效
 *
 * @note   【为什么不看 PENIRQ】老版本用 PE4 的 PENIRQ 判断是否按下，
 *         一旦排线没接好或极性相反，触摸就彻底没反应。这里改成纯 ADC 判断：
 *         没按时电阻屏是开路，读数贴在满量程两端且抖动大；
 *         按下后读数落在中间且稳定。三个条件同时满足才算有效触摸：
 *           1) X、Y 都在 [XPT2046_RAW_MIN, XPT2046_RAW_MAX] 之内
 *           2) 多次采样的波动 <= XPT2046_SPREAD_MAX
 *           3) 不是全 0 / 全满量程（芯片没接或屏没贴好）
 */
static uint8_t XPT2046_SampleRaw(uint16_t *x, uint16_t *y)
{
    uint16_t rx[XPT2046_SAMPLES];
    uint16_t ry[XPT2046_SAMPLES];
    uint16_t min_x = 0xFFFFU;
    uint16_t min_y = 0xFFFFU;
    uint16_t max_x = 0U;
    uint16_t max_y = 0U;
    uint32_t sum_x = 0UL;
    uint32_t sum_y = 0UL;
    uint8_t  i;
    uint16_t avg_x;
    uint16_t avg_y;

    for (i = 0U; i < XPT2046_SAMPLES; i++) {
        XPT2046_ReadRaw(&rx[i], &ry[i]);
        sum_x += rx[i];
        sum_y += ry[i];

        if (rx[i] < min_x) { min_x = rx[i]; }
        if (rx[i] > max_x) { max_x = rx[i]; }
        if (ry[i] < min_y) { min_y = ry[i]; }
        if (ry[i] > max_y) { max_y = ry[i]; }
    }

    /* 条件 2：波动太大说明是悬空噪声，不是真正按在屏上 */
    if (((uint16_t)(max_x - min_x) > XPT2046_SPREAD_MAX) ||
        ((uint16_t)(max_y - min_y) > XPT2046_SPREAD_MAX)) {
        return 0U;
    }

    /* 去掉一个最大、一个最小值后取平均（抗抖动） */
    avg_x = (uint16_t)((sum_x - min_x - max_x) / (XPT2046_SAMPLES - 2U));
    avg_y = (uint16_t)((sum_y - min_y - max_y) / (XPT2046_SAMPLES - 2U));

    /* 条件 1：读数必须在合理范围内（没按时会贴在 0 / 4095 两端） */
    if ((avg_x < XPT2046_RAW_MIN) || (avg_x > XPT2046_RAW_MAX) ||
        (avg_y < XPT2046_RAW_MIN) || (avg_y > XPT2046_RAW_MAX)) {
        return 0U;
    }

    /* 条件 3：全 0 说明芯片没响应（排线没接好） */
    if ((avg_x == 0U) && (avg_y == 0U)) {
        return 0U;
    }

    *x = avg_x;
    *y = avg_y;

    return 1U;
}

/**
 * @brief  判断是否有触摸
 * @retval 1=按下   0=未按下
 */
uint8_t XPT2046_IsPressed(void)
{
    uint16_t rx = 0U;
    uint16_t ry = 0U;

#if (XPT2046_USE_PENIRQ != 0U)
    return (XPT2046_PENIRQ_READ() == XPT2046_PENIRQ_ACTIVE) ? 1U : 0U;
#else
    return XPT2046_SampleRaw(&rx, &ry);
#endif
}

/**
 * @brief  向 XPT2046 发送 8bit 命令（高位先发，上升沿锁存）
 */
static void XPT2046_WriteByte(uint8_t cmd)
{
    uint8_t i;

    XPT2046_CLK_LOW();
    for (i = 0U; i < 8U; i++) {
        if ((cmd & 0x80U) != 0U) {
            XPT2046_DIN_HIGH();
        } else {
            XPT2046_DIN_LOW();
        }
        cmd <<= 1;

        XPT2046_DelayBit();
        XPT2046_CLK_HIGH();
        XPT2046_DelayBit();
        XPT2046_CLK_LOW();
    }
}

/**
 * @brief  从 XPT2046 读取 12bit ADC
 * @note   时序要点：命令的最后一个下降沿之后，MSB 已经出现在 DOUT 上；
 *         数据在 DCLK 下降沿更新，所以必须「拉高 -> 读 -> 拉低」，
 *         旧版本写成「拉低 -> 读」会丢掉最高位、整体右移一位，坐标全错。
 */
static uint16_t XPT2046_Read12(void)
{
    uint8_t i;
    uint16_t value = 0U;

    for (i = 0U; i < 12U; i++) {
        XPT2046_CLK_HIGH();
        XPT2046_DelayBit();
        value <<= 1;
        if (XPT2046_DOUT_READ() != 0U) {
            value |= 0x0001U;
        }
        XPT2046_CLK_LOW();
        XPT2046_DelayBit();
    }

    return value;
}

/**
 * @brief  读取一个通道的 12bit 原始 AD 值
 */
static uint16_t XPT2046_ReadChannel(uint8_t cmd)
{
    uint16_t value;

    XPT2046_CS_LOW();
    XPT2046_DelayBit();
    XPT2046_WriteByte(cmd);      /* 结束时 CLK 已拉低，MSB 已在 DOUT 上 */
    XPT2046_DelayConvert();      /* 等 ADC 转换完成 */
    value = XPT2046_Read12();
    XPT2046_CS_HIGH();

    return value;
}

/**
 * @brief  读取 X / Y 原始 AD 值（各一次）
 */
void XPT2046_ReadRaw(uint16_t *x, uint16_t *y)
{
    *x = XPT2046_ReadChannel(XPT2046_CMD_X);
    XPT2046_DelayBit();
    *y = XPT2046_ReadChannel(XPT2046_CMD_Y);
}

/**
 * @brief  更新校准矩阵
 * @param  a,b,c  LCD_X = a*rawX + b*rawY + c
 * @param  d,e,f  LCD_Y = d*rawX + e*rawY + f
 */
void XPT2046_SetCalibration(float a, float b, float c,
                            float d, float e, float f)
{
    s_cal_a = a;
    s_cal_b = b;
    s_cal_c = c;
    s_cal_d = d;
    s_cal_e = e;
    s_cal_f = f;
}

/**
 * @brief  读取并换算为屏幕像素坐标（多次采样去极值平均）
 * @param  px,py 输出像素坐标
 * @retval 1=读到有效触摸   0=未按下/采样无效
 */
uint8_t XPT2046_ReadPixel(uint16_t *px, uint16_t *py)
{
    uint16_t raw_x = 0U;
    uint16_t raw_y = 0U;
    float fx;
    float fy;

    /* 采样 + 有效性判断都在 SampleRaw 里，和 IsPressed() 用的是同一套逻辑 */
    if (XPT2046_SampleRaw(&raw_x, &raw_y) == 0U) {
        return 0U;
    }

    fx = s_cal_a * (float)raw_x + s_cal_b * (float)raw_y + s_cal_c;
    fy = s_cal_d * (float)raw_x + s_cal_e * (float)raw_y + s_cal_f;

    /* 裁剪到屏幕范围（跟随 LCD_SCAN_MODE 的竖屏/横屏尺寸） */
    if (fx < 0.0f)                        { fx = 0.0f; }
    if (fy < 0.0f)                        { fy = 0.0f; }
    if (fx > (float)(LCD_W - 1))          { fx = (float)(LCD_W - 1); }
    if (fy > (float)(LCD_H - 1))          { fy = (float)(LCD_H - 1); }

    *px = (uint16_t)fx;
    *py = (uint16_t)fy;

    return 1U;
}
