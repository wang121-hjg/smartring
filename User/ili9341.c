/**
 * @file    ili9341.c
 * @brief   ILI9341 LCD 驱动实现 — 野火指南者 STM32F103VET6
 *
 * 使用 FSMC Bank1 Sector1 (NE1 = PD7) 驱动 ILI9341，8080并口16位模式。
 * 地址映射: 0x60000000 (命令), 0x60020000 (数据, RS 接 A16)
 */

#include "ili9341.h"
#include "font.h"
#include <stdlib.h>   /* abs() */

/* 读到的 LCD 控制器 ID：0x9341 = ILI9341，0x7789 = ST7789V，0 = 读取失败 */
static uint16_t s_lcd_id = 0U;

/* ========================= 内部延时 ========================= */
/**
 * @brief  毫秒级延时（调度器启动前使用，基于 SysTick 轮询）
 * @note   此时 FreeRTOS 还没接管 SysTick，直接用它做精确延时。
 *         vTaskStartScheduler() 会重新配置 SysTick，不会冲突。
 */
static void LCD_Delay_ms(uint32_t ms)
{
    uint32_t i;

    SysTick->LOAD = (SystemCoreClock / 1000UL) - 1UL;   /* 1ms */
    SysTick->VAL  = 0UL;
    SysTick->CTRL = SysTick_CTRL_ENABLE_Msk | SysTick_CTRL_CLKSOURCE_Msk;

    for (i = 0U; i < ms; i++) {
        while ((SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) == 0U) {
            /* 等待 1ms 计数到 0 */
        }
    }

    SysTick->CTRL = 0U;   /* 关闭 SysTick，交回给 FreeRTOS */
}

/* ========================= GPIO 初始化 ========================= */

/**
 * @brief  LCD 控制引脚初始化（按野火指南者原理图 JP8）
 *   LCD_RESET → PE1
 *   LCD_BL    → PD12（野火屏：低电平点亮）
 */
static void LCD_GPIO_Control_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStruct;

    /* 使能 GPIOD、GPIOE 时钟（不要用 GPIOF：LQFP100 没有 PF6） */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOD | RCC_APB2Periph_GPIOE, ENABLE);

    GPIO_InitStruct.GPIO_Mode  = GPIO_Mode_Out_PP;
    GPIO_InitStruct.GPIO_Speed = GPIO_Speed_50MHz;

    /* --- LCD_BL: PD12 推挽输出，初始化时先关背光 ---
     * 野火 LCD_BK 低电平点亮，所以关闭 = 输出高电平。 */
    GPIO_InitStruct.GPIO_Pin = GPIO_Pin_12;
    GPIO_Init(GPIOD, &GPIO_InitStruct);
#if (LCD_BL_ACTIVE_LOW != 0U)
    GPIO_SetBits(GPIOD, GPIO_Pin_12);     /* 高 = 灭，防止初始化阶段闪白 */
#else
    GPIO_ResetBits(GPIOD, GPIO_Pin_12);   /* 低 = 灭 */
#endif

    /* --- LCD_RESET: PE1 推挽输出 --- */
    GPIO_InitStruct.GPIO_Pin = GPIO_Pin_1;
    GPIO_Init(GPIOE, &GPIO_InitStruct);
    GPIO_SetBits(GPIOE, GPIO_Pin_1);      /* 默认不复位 */
}

/**
 * @brief  FSMC GPIO 初始化 (NE1=PD7, A16=PD11, NOE=PD4, NWE=PD5, D0-D15)
 *   数据线: D0=PD14, D1=PD15, D2=PD0, D3=PD1,
 *           D4~D12=PE7~PE15, D13=PD8, D14=PD9, D15=PD10
 *   控制线: NE1=PD7, A16=PD11, NOE=PD4, NWE=PD5
 * @note   旧版本漏配 PD8/PD9/PD10，导致 RGB565 高 3 位丢失、颜色不对。
 */
static void LCD_FSMC_GPIO_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStruct;

    /* 使能 FSMC + GPIO 时钟 */
    RCC_AHBPeriphClockCmd(RCC_AHBPeriph_FSMC, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOD | RCC_APB2Periph_GPIOE, ENABLE);

    /* PD: D2=PD0, D3=PD1, NOE=PD4, NWE=PD5, NE1=PD7,
     *     D13=PD8, D14=PD9, D15=PD10, A16=PD11, D0=PD14, D1=PD15 */
    GPIO_InitStruct.GPIO_Pin   = GPIO_Pin_0  | GPIO_Pin_1  | GPIO_Pin_4  |
                                 GPIO_Pin_5  | GPIO_Pin_7  | GPIO_Pin_8  |
                                 GPIO_Pin_9  | GPIO_Pin_10 | GPIO_Pin_11 |
                                 GPIO_Pin_14 | GPIO_Pin_15;
    GPIO_InitStruct.GPIO_Mode  = GPIO_Mode_AF_PP;
    GPIO_InitStruct.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOD, &GPIO_InitStruct);

    /* PE: D4~D12 = PE7~PE15 */
    GPIO_InitStruct.GPIO_Pin   = GPIO_Pin_7  | GPIO_Pin_8  | GPIO_Pin_9  |
                                 GPIO_Pin_10 | GPIO_Pin_11 | GPIO_Pin_12 |
                                 GPIO_Pin_13 | GPIO_Pin_14 | GPIO_Pin_15;
    GPIO_Init(GPIOE, &GPIO_InitStruct);
}

/**
 * @brief  FSMC 控制器初始化（Bank1 Sector1, NOR 模式, 16位, 异步模式A）
 *   NE1=PD7 -> 0x60000000 起始
 */
static void LCD_FSMC_Init(void)
{
    FSMC_NORSRAMInitTypeDef FSMC_NORSRAMInitStructure;
    FSMC_NORSRAMTimingInitTypeDef FSMC_NORSRAMTimingInitStructure;

    /* 异步模式 A，时序参数适合 ILI9341（留足余量，避免花屏）
     * ADDSET / DATAST 可在 ili9341.h 里用 LCD_FSMC_ADDSET / LCD_FSMC_DATAST 调整。 */
    FSMC_NORSRAMTimingInitStructure.FSMC_AddressSetupTime          = LCD_FSMC_ADDSET;
    FSMC_NORSRAMTimingInitStructure.FSMC_AddressHoldTime           = 0x00;
    FSMC_NORSRAMTimingInitStructure.FSMC_DataSetupTime             = LCD_FSMC_DATAST;
    FSMC_NORSRAMTimingInitStructure.FSMC_BusTurnAroundDuration     = 0x00;
    FSMC_NORSRAMTimingInitStructure.FSMC_CLKDivision               = 0x00;
    FSMC_NORSRAMTimingInitStructure.FSMC_DataLatency               = 0x00;
    FSMC_NORSRAMTimingInitStructure.FSMC_AccessMode                = FSMC_AccessMode_A;

    /* Bank1 Sector1 (NE1 = PD7) */
    FSMC_NORSRAMInitStructure.FSMC_Bank                  = FSMC_Bank1_NORSRAM1;
    FSMC_NORSRAMInitStructure.FSMC_DataAddressMux        = FSMC_DataAddressMux_Disable;
    FSMC_NORSRAMInitStructure.FSMC_MemoryType             = FSMC_MemoryType_NOR;
    FSMC_NORSRAMInitStructure.FSMC_MemoryDataWidth       = FSMC_MemoryDataWidth_16b;
    FSMC_NORSRAMInitStructure.FSMC_BurstAccessMode       = FSMC_BurstAccessMode_Disable;
    FSMC_NORSRAMInitStructure.FSMC_AsynchronousWait       = FSMC_AsynchronousWait_Disable;
    FSMC_NORSRAMInitStructure.FSMC_WaitSignalPolarity    = FSMC_WaitSignalPolarity_Low;
    FSMC_NORSRAMInitStructure.FSMC_WrapMode              = FSMC_WrapMode_Disable;
    FSMC_NORSRAMInitStructure.FSMC_WaitSignalActive       = FSMC_WaitSignalActive_BeforeWaitState;
    FSMC_NORSRAMInitStructure.FSMC_WriteOperation        = FSMC_WriteOperation_Enable;
    FSMC_NORSRAMInitStructure.FSMC_WaitSignal            = FSMC_WaitSignal_Disable;
    FSMC_NORSRAMInitStructure.FSMC_ExtendedMode          = FSMC_ExtendedMode_Disable;
    FSMC_NORSRAMInitStructure.FSMC_WriteBurst            = FSMC_WriteBurst_Disable;
    FSMC_NORSRAMInitStructure.FSMC_ReadWriteTimingStruct = &FSMC_NORSRAMTimingInitStructure;
    FSMC_NORSRAMInitStructure.FSMC_WriteTimingStruct     = &FSMC_NORSRAMTimingInitStructure;

    FSMC_NORSRAMInit(&FSMC_NORSRAMInitStructure);
    FSMC_NORSRAMCmd(FSMC_Bank1_NORSRAM1, ENABLE);
}

/* ========================= 底层读写 ========================= */

void ILI9341_Write_Cmd(uint16_t cmd)
{
    LCD_CMD = cmd;
}

void ILI9341_Write_Data(uint16_t data)
{
    LCD_DATA = data;
}

uint16_t ILI9341_Read_Data(void)
{
    return LCD_DATA;
}

uint16_t ILI9341_Read_ID(void)
{
    uint16_t id1;
    uint16_t id2;
    uint16_t id3;

    /* 0x04 Read Display ID：第 1 个字节是 dummy，之后依次是 ID1 / ID2 / ID3
     * ILI9341 -> ID2=0x93, ID3=0x41；ST7789V -> 0x77 / 0x89 */
    ILI9341_Write_Cmd(0x04);
    (void)ILI9341_Read_Data();            /* dummy */
    id1 = (uint16_t)(ILI9341_Read_Data() & 0x00FFU);
    id2 = (uint16_t)(ILI9341_Read_Data() & 0x00FFU);
    id3 = (uint16_t)(ILI9341_Read_Data() & 0x00FFU);

    s_lcd_id = (uint16_t)((id2 << 8) | id3);
    (void)id1;
    return s_lcd_id;
}

uint16_t ILI9341_Get_LCDID(void)
{
    return s_lcd_id;
}

/* ========================= ILI9341 初始化 ========================= */

/**
 * @brief  ILI9341 初始化序列（野火指南者标准配置）
 */
#if (LCD_FORCE_CHIP != 2U)
static void ILI9341_Config_ILI9341(void)
{
    /* Power on sequence */
    ILI9341_Write_Cmd(0xCF);
    ILI9341_Write_Data(0x00);
    ILI9341_Write_Data(0xD9);
    ILI9341_Write_Data(0x30);

    ILI9341_Write_Cmd(0xED);
    ILI9341_Write_Data(0x64);
    ILI9341_Write_Data(0x03);
    ILI9341_Write_Data(0x12);
    ILI9341_Write_Data(0x81);

    ILI9341_Write_Cmd(0xE8);
    ILI9341_Write_Data(0x85);
    ILI9341_Write_Data(0x00);
    ILI9341_Write_Data(0x78);

    ILI9341_Write_Cmd(0xCB);
    ILI9341_Write_Data(0x39);
    ILI9341_Write_Data(0x2C);
    ILI9341_Write_Data(0x00);
    ILI9341_Write_Data(0x34);
    ILI9341_Write_Data(0x02);

    ILI9341_Write_Cmd(0xF7);
    ILI9341_Write_Data(0x20);

    ILI9341_Write_Cmd(0xEA);
    ILI9341_Write_Data(0x00);
    ILI9341_Write_Data(0x00);

    /* Power Control */
    ILI9341_Write_Cmd(0xC0);
    ILI9341_Write_Data(0x23);

    ILI9341_Write_Cmd(0xC1);
    ILI9341_Write_Data(0x10);

    /* VCOM */
    ILI9341_Write_Cmd(0xC5);
    ILI9341_Write_Data(0x3E);
    ILI9341_Write_Data(0x28);

    ILI9341_Write_Cmd(0xC7);
    ILI9341_Write_Data(0x86);

    /* Memory Data Access Control（扫描方向）不在这里写死，
     * 统一由 ILI9341_Init() 末尾的 ILI9341_GramScan(LCD_SCAN_MODE) 设置。 */

    /* Pixel Format: RGB565 */
    ILI9341_Write_Cmd(0x3A);
    ILI9341_Write_Data(0x55);

    /* Frame Rate */
    ILI9341_Write_Cmd(0xB1);
    ILI9341_Write_Data(0x00);
    ILI9341_Write_Data(0x18);

    /* Display Function Control */
    ILI9341_Write_Cmd(0xB6);
    ILI9341_Write_Data(0x08);
    ILI9341_Write_Data(0x82);
    ILI9341_Write_Data(0x27);

    ILI9341_Write_Cmd(0xF2);
    ILI9341_Write_Data(0x00);

    /* Gamma */
    ILI9341_Write_Cmd(0x26);
    ILI9341_Write_Data(0x01);

    ILI9341_Write_Cmd(0xE0);
    ILI9341_Write_Data(0x0F);
    ILI9341_Write_Data(0x31);
    ILI9341_Write_Data(0x2B);
    ILI9341_Write_Data(0x0C);
    ILI9341_Write_Data(0x0E);
    ILI9341_Write_Data(0x08);
    ILI9341_Write_Data(0x4E);
    ILI9341_Write_Data(0xF1);
    ILI9341_Write_Data(0x37);
    ILI9341_Write_Data(0x07);
    ILI9341_Write_Data(0x10);
    ILI9341_Write_Data(0x03);
    ILI9341_Write_Data(0x0E);
    ILI9341_Write_Data(0x09);
    ILI9341_Write_Data(0x00);

    ILI9341_Write_Cmd(0xE1);
    ILI9341_Write_Data(0x00);
    ILI9341_Write_Data(0x0E);
    ILI9341_Write_Data(0x14);
    ILI9341_Write_Data(0x03);
    ILI9341_Write_Data(0x11);
    ILI9341_Write_Data(0x07);
    ILI9341_Write_Data(0x31);
    ILI9341_Write_Data(0xC1);
    ILI9341_Write_Data(0x48);
    ILI9341_Write_Data(0x08);
    ILI9341_Write_Data(0x0F);
    ILI9341_Write_Data(0x0C);
    ILI9341_Write_Data(0x31);
    ILI9341_Write_Data(0x36);
    ILI9341_Write_Data(0x0F);

    /* Exit Sleep —— ILI9341 数据手册要求 120ms，原来只有约 2ms，
     * 太短会导致屏幕初始化不完整（闪一下就灭/白屏）。 */
    ILI9341_Write_Cmd(0x11);
    LCD_Delay_ms(120U);

    /* Display ON */
    ILI9341_Write_Cmd(0x29);
    LCD_Delay_ms(10U);
}
#endif /* LCD_FORCE_CHIP != 2U */

/**
 * @brief  ST7789V 初始化序列（部分批次的野火 3.2 寸屏用 ST7789V 而不是 ILI9341）
 * @note   通用 ST7789V 序列；若你的屏仍显示异常，请把串口打印的 LCD ID 发回来再调整。
 */
#if (LCD_FORCE_CHIP != 1U)
static void ILI9341_Config_ST7789V(void)
{
    /* MADCTL 同样交给 ILI9341_GramScan() 统一设置 */

    /* Pixel Format: RGB565 */
    ILI9341_Write_Cmd(0x3A);
    ILI9341_Write_Data(0x55);

    /* Porch Setting */
    ILI9341_Write_Cmd(0xB2);
    ILI9341_Write_Data(0x0C);
    ILI9341_Write_Data(0x0C);
    ILI9341_Write_Data(0x00);
    ILI9341_Write_Data(0x33);
    ILI9341_Write_Data(0x33);

    /* Gate Control */
    ILI9341_Write_Cmd(0xB7);
    ILI9341_Write_Data(0x35);

    /* VCOM Setting */
    ILI9341_Write_Cmd(0xBB);
    ILI9341_Write_Data(0x28);

    /* LCM Control */
    ILI9341_Write_Cmd(0xC0);
    ILI9341_Write_Data(0x2C);

    /* VDV and VRH Command Enable */
    ILI9341_Write_Cmd(0xC2);
    ILI9341_Write_Data(0x01);
    ILI9341_Write_Data(0xFF);

    /* VRH Set */
    ILI9341_Write_Cmd(0xC3);
    ILI9341_Write_Data(0x10);

    /* VDV Set */
    ILI9341_Write_Cmd(0xC4);
    ILI9341_Write_Data(0x20);

    /* Frame Rate Control */
    ILI9341_Write_Cmd(0xC6);
    ILI9341_Write_Data(0x0F);

    /* Power Control 1 */
    ILI9341_Write_Cmd(0xD0);
    ILI9341_Write_Data(0xA4);
    ILI9341_Write_Data(0xA1);

    /* Gamma + */
    ILI9341_Write_Cmd(0xE0);
    ILI9341_Write_Data(0xD0);
    ILI9341_Write_Data(0x00);
    ILI9341_Write_Data(0x02);
    ILI9341_Write_Data(0x07);
    ILI9341_Write_Data(0x0A);
    ILI9341_Write_Data(0x32);
    ILI9341_Write_Data(0x2B);
    ILI9341_Write_Data(0x2C);
    ILI9341_Write_Data(0x29);
    ILI9341_Write_Data(0x2E);
    ILI9341_Write_Data(0x33);
    ILI9341_Write_Data(0x30);
    ILI9341_Write_Data(0x0A);
    ILI9341_Write_Data(0x0C);
    ILI9341_Write_Data(0x05);
    ILI9341_Write_Data(0x0E);
    ILI9341_Write_Data(0x20);
    ILI9341_Write_Data(0xF0);
    ILI9341_Write_Data(0x1B);

    /* Gamma - */
    ILI9341_Write_Cmd(0xE1);
    ILI9341_Write_Data(0xD0);
    ILI9341_Write_Data(0x00);
    ILI9341_Write_Data(0x02);
    ILI9341_Write_Data(0x07);
    ILI9341_Write_Data(0x0A);
    ILI9341_Write_Data(0x32);
    ILI9341_Write_Data(0x2B);
    ILI9341_Write_Data(0x2C);
    ILI9341_Write_Data(0x29);
    ILI9341_Write_Data(0x2E);
    ILI9341_Write_Data(0x33);
    ILI9341_Write_Data(0x30);
    ILI9341_Write_Data(0x0A);
    ILI9341_Write_Data(0x0C);
    ILI9341_Write_Data(0x05);
    ILI9341_Write_Data(0x0E);
    ILI9341_Write_Data(0x20);
    ILI9341_Write_Data(0xF0);
    ILI9341_Write_Data(0x1B);

    /* Display Inversion On（ST7789V 面板需要，否则颜色发白/偏色） */
    ILI9341_Write_Cmd(0x21);

    /* Exit Sleep */
    ILI9341_Write_Cmd(0x11);
    LCD_Delay_ms(120U);

    /* Display ON */
    ILI9341_Write_Cmd(0x29);
    LCD_Delay_ms(10U);
}
#endif /* LCD_FORCE_CHIP != 1U */

/**
 * @brief  设置 GRAM 扫描方向（野火官方 ILI9341_GramScan 规则）
 * @param  mode 0~7；MADCTL = 0x08 | (mode << 5)
 *         偶数 = 竖屏 240x320，奇数 = 横屏 320x240
 */
void ILI9341_GramScan(uint8_t mode)
{
    if (mode > 7U) {
        return;
    }
    ILI9341_Write_Cmd(0x36);
    ILI9341_Write_Data((uint16_t)(0x08U | (uint16_t)((uint16_t)mode << 5)));
}

/**
 * @brief  按 LCD_FORCE_CHIP / 读到的 ID 选择初始化序列
 */
static void ILI9341_Config(void)
{
#if (LCD_FORCE_CHIP == 1U)
    ILI9341_Config_ILI9341();
#elif (LCD_FORCE_CHIP == 2U)
    ILI9341_Config_ST7789V();
#else
    if (s_lcd_id == 0x7789U) {
        ILI9341_Config_ST7789V();
    } else {
        ILI9341_Config_ILI9341();
    }
#endif
}

/**
 * @brief  LCD 总初始化入口
 */
void ILI9341_Init(void)
{
    /* 1. 控制引脚（Reset + Backlight）*/
    LCD_GPIO_Control_Init();

    /* 2. FSMC GPIO + 控制器 */
    LCD_FSMC_GPIO_Init();
    LCD_FSMC_Init();

    /* 3. 硬件复位 ILI9341（PE1，低电平有效） */
    GPIO_ResetBits(GPIOE, GPIO_Pin_1);
    LCD_Delay_ms(5U);          /* 复位低脉冲 > 10us 即可，留足余量 */
    GPIO_SetBits(GPIOE, GPIO_Pin_1);
    LCD_Delay_ms(120U);        /* 复位后等待 LCD 内部上电稳定 */

    /* 4. 读控制器 ID（0x9341 / 0x7789），再按型号初始化
     *    读 ID 用的是 FSMC 读周期，读完要留一点总线周转时间，
     *    否则紧接着的第一条写命令可能被冲掉（表现为初始化后局部花屏）。 */
    (void)ILI9341_Read_ID();
    LCD_Delay_ms(2U);
    ILI9341_Config();

    /* 5. 扫描方向（必须在画任何东西之前设好）
     *    竖屏 240x320 用偶数模式，野火官方默认是 6。 */
    ILI9341_GramScan((uint8_t)LCD_SCAN_MODE);

    /* 6. 开背光 */
    ILI9341_Backlight_On();
}

/* ========================= 背光控制 ========================= */

void ILI9341_Backlight_On(void)
{
    /* 野火 LCD_BK = PD12，低电平点亮（PD13 是触摸 CS，不能动） */
#if (LCD_BL_ACTIVE_LOW != 0U)
    GPIO_ResetBits(GPIOD, GPIO_Pin_12);   /* 低 = 亮 */
#else
    GPIO_SetBits(GPIOD, GPIO_Pin_12);     /* 高 = 亮 */
#endif
}

void ILI9341_Backlight_Off(void)
{
#if (LCD_BL_ACTIVE_LOW != 0U)
    GPIO_SetBits(GPIOD, GPIO_Pin_12);     /* 高 = 灭 */
#else
    GPIO_ResetBits(GPIOD, GPIO_Pin_12);   /* 低 = 灭 */
#endif
}

/* ========================= 窗口 / 光标 ========================= */

void ILI9341_SetWindow(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2)
{
    ILI9341_Write_Cmd(0x2A);        /* Column Address Set */
    ILI9341_Write_Data(x1 >> 8);
    ILI9341_Write_Data(x1 & 0xFF);
    ILI9341_Write_Data(x2 >> 8);
    ILI9341_Write_Data(x2 & 0xFF);

    ILI9341_Write_Cmd(0x2B);        /* Page Address Set */
    ILI9341_Write_Data(y1 >> 8);
    ILI9341_Write_Data(y1 & 0xFF);
    ILI9341_Write_Data(y2 >> 8);
    ILI9341_Write_Data(y2 & 0xFF);

    ILI9341_Write_Cmd(0x2C);        /* Memory Write */
}

void ILI9341_SetCursor(uint16_t x, uint16_t y)
{
    ILI9341_SetWindow(x, y, x, y);
}

/* ========================= 基本绘图 ========================= */

void ILI9341_Draw_Point(uint16_t x, uint16_t y, uint16_t color)
{
    if ((x >= LCD_W) || (y >= LCD_H)) return;
    ILI9341_SetCursor(x, y);
    ILI9341_Write_Data(color);
}

void ILI9341_Fill(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color)
{
    uint32_t i;
    uint32_t total;

    if (x1 > x2) { uint16_t t = x1; x1 = x2; x2 = t; }
    if (y1 > y2) { uint16_t t = y1; y1 = y2; y2 = t; }

    ILI9341_SetWindow(x1, y1, x2, y2);
    total = (uint32_t)(x2 - x1 + 1) * (y2 - y1 + 1);

    for (i = 0; i < total; i++) {
        ILI9341_Write_Data(color);
    }
}

void ILI9341_Clear(uint16_t color)
{
    ILI9341_Fill(0, 0, LCD_W - 1, LCD_H - 1, color);
}

/**
 * @brief  Bresenham 直线算法
 */
void ILI9341_Draw_Line(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color)
{
    int16_t X1 = (int16_t)x1;
    int16_t Y1 = (int16_t)y1;
    int16_t X2 = (int16_t)x2;
    int16_t Y2 = (int16_t)y2;
    int16_t dx, dy, sx, sy, err, e2;

    dx = abs(X2 - X1);
    dy = abs(Y2 - Y1);
    sx = (X1 < X2) ? 1 : -1;
    sy = (Y1 < Y2) ? 1 : -1;
    err = dx - dy;

    while (1) {
        ILI9341_Draw_Point((uint16_t)X1, (uint16_t)Y1, color);
        if ((X1 == X2) && (Y1 == Y2)) break;
        e2 = 2 * err;
        if (e2 > -dy) { err -= dy; X1 += sx; }
        if (e2 <  dx) { err += dx; Y1 += sy; }
    }
}

void ILI9341_Draw_Rect(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color, uint8_t filled)
{
    if (filled) {
        ILI9341_Fill(x1, y1, x2, y2, color);
    } else {
        ILI9341_Draw_Line(x1, y1, x2, y1, color);
        ILI9341_Draw_Line(x1, y2, x2, y2, color);
        ILI9341_Draw_Line(x1, y1, x1, y2, color);
        ILI9341_Draw_Line(x2, y1, x2, y2, color);
    }
}

/* ========================= 文字显示 ========================= */

/**
 * @brief  显示单个 ASCII 字符（8x16 点阵，行式存储）
 * @note   先开 8x16 窗口再连续写 128 个像素，比逐像素 SetWindow 快几十倍。
 *         字模为行式：font[i] 是第 i 行，bit7 在最左。
 */
void ILI9341_Show_Char(uint16_t x, uint16_t y, char ch, uint16_t fc, uint16_t bc, uint8_t size)
{
    uint8_t i;
    uint8_t j;
    uint8_t line;
    const uint8_t *font;

    (void)size;   /* 目前只有 8x16 一种字号 */

    if ((x > (uint16_t)(LCD_W - 8U)) || (y > (uint16_t)(LCD_H - 16U))) {
        return;
    }
    if ((ch < ' ') || (ch > '~')) {
        ch = '?';
    }

    font = &ascii_8x16[(uint8_t)(ch - ' ')][0];

    ILI9341_SetWindow(x, y, (uint16_t)(x + 7U), (uint16_t)(y + 15U));

    for (i = 0U; i < 16U; i++) {
        line = font[i];
        for (j = 0U; j < 8U; j++) {
            ILI9341_Write_Data(((line & (uint8_t)(0x80U >> j)) != 0U) ? fc : bc);
        }
    }
}

/**
 * @brief  显示 8x16 ASCII 字符，可放大 scale 倍
 * @note   ILI9341_Show_Char() 固定按 8x16 绘制；中英混排放大时必须用本函数，
 *         否则汉字放大而数字/字母不放大，字符间距会出现空洞。
 */
void ILI9341_Show_Char_Scaled(uint16_t x, uint16_t y, char ch, uint16_t fc,
                              uint16_t bc, uint8_t scale)
{
    uint8_t row;
    uint8_t col;
    uint8_t dx;
    uint8_t dy;
    uint8_t line;
    uint16_t w;
    uint16_t h;
    const uint8_t *font;

    if (scale == 0U) {
        scale = 1U;
    }
    w = (uint16_t)(8U * scale);
    h = (uint16_t)(16U * scale);

    if (((uint32_t)x + w > (uint32_t)LCD_W) ||
        ((uint32_t)y + h > (uint32_t)LCD_H)) {
        return;
    }
    if ((ch < ' ') || (ch > '~')) {
        ch = '?';
    }

    font = &ascii_8x16[(uint8_t)(ch - ' ')][0];

    ILI9341_SetWindow(x, y, (uint16_t)(x + w - 1U), (uint16_t)(y + h - 1U));

    for (row = 0U; row < 16U; row++) {
        line = font[row];
        for (dy = 0U; dy < scale; dy++) {
            for (col = 0U; col < 8U; col++) {
                uint16_t color = ((line & (uint8_t)(0x80U >> col)) != 0U) ? fc : bc;
                for (dx = 0U; dx < scale; dx++) {
                    ILI9341_Write_Data(color);
                }
            }
        }
    }
}

/**
 * @brief  显示字符串（8x16 字体，每个字符宽8像素）
 */
void ILI9341_Show_String(uint16_t x, uint16_t y, const char *str, uint16_t fc, uint16_t bc, uint8_t size)
{
    while (*str) {
        ILI9341_Show_Char(x, y, *str, fc, bc, size);
        x += 8;   /* 每字符宽 8 像素 */
        str++;
    }
}

/**
 * @brief  显示一个汉字（16x16 点阵，行式存储）
 *   hz_code: 32 字节 = 16 行 x 2 字节/行，每行 16 bit，高位在左
 */
void ILI9341_Show_Chinese(uint16_t x, uint16_t y, const uint8_t *hz_code, uint16_t fc, uint16_t bc)
{
    ILI9341_Show_Chinese_Scaled(x, y, hz_code, fc, bc, 1U);
}

/**
 * @brief  显示一个 16x16 汉字，可放大 scale 倍
 * @param  scale 放大倍数（1 = 16x16，2 = 32x32）
 * @note   字模为行式：每行 2 字节，高位在左。先开窗口再连续写。
 */
void ILI9341_Show_Chinese_Scaled(uint16_t x, uint16_t y, const uint8_t *hz_code,
                                 uint16_t fc, uint16_t bc, uint8_t scale)
{
    uint8_t row;
    uint8_t col;
    uint8_t dx;
    uint8_t dy;
    uint16_t bits;
    uint16_t size;

    if (scale == 0U) {
        scale = 1U;
    }
    size = (uint16_t)(16U * scale);

    if (((uint32_t)x + size > (uint32_t)LCD_W) ||
        ((uint32_t)y + size > (uint32_t)LCD_H)) {
        return;
    }

    ILI9341_SetWindow(x, y, (uint16_t)(x + size - 1U), (uint16_t)(y + size - 1U));

    for (row = 0U; row < 16U; row++) {
        bits = (uint16_t)(((uint16_t)hz_code[row * 2U] << 8) | hz_code[row * 2U + 1U]);

        for (dy = 0U; dy < scale; dy++) {
            for (col = 0U; col < 16U; col++) {
                uint16_t color = ((bits & (uint16_t)(0x8000U >> col)) != 0U) ? fc : bc;
                for (dx = 0U; dx < scale; dx++) {
                    ILI9341_Write_Data(color);
                }
            }
        }
    }
}

/**
 * @brief  显示姓名 "王一博"（三个 16x16 汉字）
 * @param  scale 放大倍数：1 = 16x16（宽48），2 = 32x32（宽96）
 */
void ILI9341_Show_Wangyibo(uint16_t x, uint16_t y, uint16_t fc, uint16_t bc, uint8_t scale)
{
    uint8_t step = (uint8_t)(16U * scale);

    ILI9341_Show_Chinese_Scaled(x,                y, hz_wang, fc, bc, scale);
    ILI9341_Show_Chinese_Scaled((uint16_t)(x + step), y, hz_yi,   fc, bc, scale);
    ILI9341_Show_Chinese_Scaled((uint16_t)(x + step * 2U), y, hz_bo, fc, bc, scale);
}

/**
 * @brief  中英混排显示一行
 * @param  glyphs 字模条目表：hz != NULL -> 画 16x16 汉字；hz == NULL -> 画 ASCII 字符 ch
 * @param  scale  放大倍数（1 = 原始大小；汉字 16*scale 宽，ASCII 8*scale 宽）
 * @note   用来显示「24应物一班」这种中文和数字混排的内容。
 */
void ILI9341_Show_GlyphLine(uint16_t x, uint16_t y, const struct Font_Glyph_s *glyphs,
                            uint8_t count, uint16_t fc, uint16_t bc, uint8_t scale)
{
    uint8_t i;

    if ((glyphs == NULL) || (scale == 0U)) {
        return;
    }

    for (i = 0U; i < count; i++) {
        if (glyphs[i].hz != NULL) {
            ILI9341_Show_Chinese_Scaled(x, y, glyphs[i].hz, fc, bc, scale);
            x = (uint16_t)(x + (uint16_t)(16U * scale));
        } else {
            /* 必须用缩放版本：Show_Char 固定 8x16，放大时字距会出现空洞 */
            ILI9341_Show_Char_Scaled(x, y, glyphs[i].ch, fc, bc, scale);
            x = (uint16_t)(x + (uint16_t)(8U * scale));
        }
    }
}

/**
 * @brief  显示姓名「王一博」
 */
void ILI9341_Show_Name(uint16_t x, uint16_t y, uint16_t fc, uint16_t bc, uint8_t scale)
{
    ILI9341_Show_GlyphLine(x, y, glyph_name, (uint8_t)FONT_NAME_LEN, fc, bc, scale);
}

/**
 * @brief  显示班级「24应物一班」
 */
void ILI9341_Show_Class(uint16_t x, uint16_t y, uint16_t fc, uint16_t bc, uint8_t scale)
{
    ILI9341_Show_GlyphLine(x, y, glyph_class, (uint8_t)FONT_CLASS_LEN, fc, bc, scale);
}

/**
 * @brief  显示一个无符号十进制整数（不依赖 printf / sprintf，省 ROM）
 * @note   最多 5 位（0~65535），按 8x16 字体显示，占 8*(实际位数) 像素宽
 */
void ILI9341_Show_UInt(uint16_t x, uint16_t y, uint16_t num, uint16_t fc,
                       uint16_t bc, uint8_t size)
{
    char buf[5];
    uint8_t i = 0U;

    if (num == 0U) {
        ILI9341_Show_Char(x, y, '0', fc, bc, size);
        return;
    }

    while (num > 0U) {
        buf[i] = (char)('0' + (num % 10U));
        i++;
        num /= 10U;
    }

    while (i > 0U) {
        i--;
        ILI9341_Show_Char(x, y, buf[i], fc, bc, size);
        x += 8U;
    }
}
