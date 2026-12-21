/**
 * @file    ili9341.h
 * @brief   ILI9341 LCD 驱动头文件 — 野火指南者 STM32F103VET6
 *
 * 硬件连接（FSMC 8080 接口，16位数据）
 * —— 依据《野火_指南者原理图_2020-05-06.pdf》第 5 页 JP8 WF3.2LCD 接口：
 *   FSMC_D0 ~ D15  → GPIOD + GPIOE
 *   FSMC_A16       → PD11  (LCD_RS / DC: 0=命令, 1=数据)
 *   FSMC_NE1       → PD7   (LCD_CS)
 *   FSMC_NOE       → PD4   (LCD_RD)
 *   FSMC_NWE       → PD5   (LCD_WR)
 *   LCD_RESET      → PE1   <-- 原理图第5页：JP8.2 = PE1
 *   LCD_BL         → PD12  <-- 原理图第5页：JP8.28 = PD12
 *
 * 【重要修正】旧版本误把 LCD_RESET 接 PF6、LCD_BL 接 PD13。
 * 指南者是 LQFP100 封装，没有 PF6；而 PD13 实际是 XPT2046 的 CS#，
 * 所以旧版本既无法复位 LCD，也点不亮背光 —— 表现为"屏幕不显示"。
 *
 * 【背光极性】野火 3.2 寸屏 LCD_BK 是低电平点亮（接 GND 即亮）。
 * 若你的屏幕相反，把下面 LCD_BL_ACTIVE_LOW 改成 0 即可。
 *
 * FSMC 地址映射：Bank1 Sector1 = 0x60000000
 *   写命令：*(volatile uint16_t*)0x60000000 = cmd
 *   写数据：*(volatile uint16_t*)0x60000200 = data  (A16=1, 偏移 0x200 = A16)
 */

#ifndef __ILI9341_H
#define __ILI9341_H

#include "stm32f10x.h"

/* font.h 里定义的「中英混排」字模条目（前置声明，避免头文件循环依赖）。
 * 实际定义见 font.h：hz != NULL -> 16x16 汉字；hz == NULL -> ASCII 字符 ch。 */
struct Font_Glyph_s;

/* ========================= 屏幕方向（扫描方式） ========================= */
/* 按野火官方 ILI9341_GramScan() 的规则：MADCTL(0x36) = 0x08 | (mode << 5)
 *
 *   mode  MADCTL  尺寸      说明
 *   0     0x08    240x320   竖屏（相对默认上下颠倒）
 *   1     0x28    320x240   横屏
 *   2     0x48    240x320   竖屏（上下镜像，文字会倒着显示）
 *   3     0x68    320x240   横屏
 *   4     0x88    240x320   竖屏（左右镜像，文字会镜像显示）
 *   5     0xA8    320x240   横屏
 *   6     0xC8    240x320   竖屏  ← 野火官方默认（LCD_SCAN_MODE = 6），文字正向
 *   7     0xE8    320x240   横屏
 *
 * 【重要】旧版本写死 MADCTL = 0x48（模式 2），文字是上下颠倒的 —— 这是
 * "屏幕上的字看不懂"的原因之一（另一个原因是 ASCII 字模格式，见 font.h）。
 * 现在改成模式 6：竖屏 240x320，文字正向。
 *
 * 如果烧录后画面是倒的/镜像的，只改这一个数字即可（偶数=竖屏，奇数=横屏）。
 * 改完记得触摸校准系数会跟着自动切换（见 xpt2046.h）。 */
/* 【2026-12-21 实拍结论 —— 关键】
 * 用户实拍照片确认：这块面板的有效显示区是「横向」的（宽高比约 4:3），
 * 也就是一块 320x240 的横屏面板。
 *
 * 之前固件用偶数 mode（竖屏 240x320）寻址，实测出现两个现象，正好互相印证：
 *   · 屏幕最左边有 80 列永远不被刷新，显示上一版固件残留的旧画面；
 *   · 我们写的 320 行超出面板的 240 行，回绕覆盖到前 80 行 —— 文字被截断、
 *     上下颠倒，看起来就是「花屏 + 180° 旋转 + 只显示一半」。
 *
 * 所以在这块面板上：偶数 mode（MV=0，竖屏寻址）物理上不可能正确，
 * 必须用奇数 mode（MV=1，横屏 320x240）。
 *
 * 奇数 mode 1/3/5/7 之间只差 MX/MY 翻转位，具体哪个文字正向由
 * 「方向自检固件」（UI_SCAN_TEST=1，8 种 mode 轮播）实拍确定。 */
#ifndef LCD_SCAN_MODE
#define LCD_SCAN_MODE           1U
#endif

#if ((LCD_SCAN_MODE % 2U) == 0U)
#define LCD_W  240    /* 竖屏：宽 240 */
#define LCD_H  320    /* 竖屏：高 320 */
#else
#define LCD_W  320    /* 横屏：宽 320 */
#define LCD_H  240    /* 横屏：高 240 */
#endif

/* 背光极性：野火 3.2 寸屏默认低电平点亮；若你的屏相反改成 0 */
#ifndef LCD_BL_ACTIVE_LOW
#define LCD_BL_ACTIVE_LOW       1U
#endif

/* 控制器选择：
 *   0 = 按复位后读到的 ID 自动选择（0x9341 -> ILI9341，0x7789 -> ST7789V）
 *   1 = 强制 ILI9341（默认，ID 读取不可靠时最稳）
 *   2 = 强制 ST7789V */
#ifndef LCD_FORCE_CHIP
#define LCD_FORCE_CHIP          1U
#endif

/* FSMC 时序（单位：HCLK 周期，实际值 = 该数 + 1）
 * 72MHz 下 ADDSET=2/DATAST=15 约 220ns 写脉冲；出现局部花屏可再加大。 */
#ifndef LCD_FSMC_ADDSET
#define LCD_FSMC_ADDSET         0x02U
#endif
#ifndef LCD_FSMC_DATAST
#define LCD_FSMC_DATAST         0x0FU
#endif

/* ========================= FSMC 地址定义 ========================= */
/* Bank1 Sector1 起始地址 0x60000000，RS 接 FSMC_A16 (PD11)
 * 【关键】16 位数据宽度下，外部地址线 A16 对应 CPU 地址 bit17，
 * 所以数据地址偏移是 2^17 = 0x20000（不是 0x200！）。
 * 写成 0x200 只会拉高 A9，RS 恒为 0，所有写入都被当成命令 -> 花屏。 */
#define LCD_BASE    ((uint32_t)(0x60000000))
#define LCD_CMD     (*(volatile uint16_t *)(LCD_BASE))          /* A16=0 写命令 */
#define LCD_DATA    (*(volatile uint16_t *)(LCD_BASE + 0x20000)) /* A16=1 写数据 */

/* ========================= 颜色定义 (RGB565) ========================= */
#define WHITE        0xFFFF
#define BLACK        0x0000
#define RED          0xF800
#define GREEN        0x07E0
#define BLUE         0x001F
#define YELLOW       0xFFE0
#define MAGENTA      0xF81F
#define CYAN         0x07FF
#define GRAY         0x8410
#define BROWN        0xA145
#define ORANGE       0xFD20
#define LIGHT_BLUE   0x7D57
#define LIGHT_GREEN  0x9772
#define LIGHT_YELLOW 0xFF9E

/* ========================= 函数声明 ========================= */
void ILI9341_Init(void);
/* 设置 GRAM 扫描方向（mode 0~7，规则见上方 LCD_SCAN_MODE 说明） */
void ILI9341_GramScan(uint8_t mode);

/* 底层读写 */
void ILI9341_Write_Cmd(uint16_t cmd);
void ILI9341_Write_Data(uint16_t data);
uint16_t ILI9341_Read_Data(void);
uint16_t ILI9341_Read_ID(void);
uint16_t ILI9341_Get_LCDID(void);   /* 初始化时读到的控制器 ID：0x9341 / 0x7789 / 0 */

/* 基本绘图 */
void ILI9341_SetCursor(uint16_t x, uint16_t y);
void ILI9341_SetWindow(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2);
void ILI9341_Draw_Point(uint16_t x, uint16_t y, uint16_t color);
void ILI9341_Fill(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color);
void ILI9341_Clear(uint16_t color);
void ILI9341_Draw_Line(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color);
void ILI9341_Draw_Rect(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color, uint8_t filled);

/* 文字显示 */
void ILI9341_Show_Char(uint16_t x, uint16_t y, char ch, uint16_t fc, uint16_t bc, uint8_t size);
/* 8x16 ASCII 字符放大 scale 倍（scale=2 即 16x32），供中英混排放大时使用 */
void ILI9341_Show_Char_Scaled(uint16_t x, uint16_t y, char ch, uint16_t fc,
                              uint16_t bc, uint8_t scale);
void ILI9341_Show_String(uint16_t x, uint16_t y, const char *str, uint16_t fc, uint16_t bc, uint8_t size);
void ILI9341_Show_Chinese(uint16_t x, uint16_t y, const uint8_t *hz_code, uint16_t fc, uint16_t bc);
/* 16x16 汉字放大 scale 倍（scale=2 即 32x32） */
void ILI9341_Show_Chinese_Scaled(uint16_t x, uint16_t y, const uint8_t *hz_code,
                                 uint16_t fc, uint16_t bc, uint8_t scale);
/* 显示姓名「王一博」，scale=1 为 16x16，scale=2 为 32x32（三个字共 48/96 像素宽） */
void ILI9341_Show_Wangyibo(uint16_t x, uint16_t y, uint16_t fc, uint16_t bc, uint8_t scale);
/* 中英混排一行：glyphs 里 hz!=NULL 画 16x16 汉字，hz==NULL 画 ASCII 字符 ch。
 * 汉字占 16*scale 像素宽，ASCII 占 8*scale 像素宽。 */
void ILI9341_Show_GlyphLine(uint16_t x, uint16_t y, const struct Font_Glyph_s *glyphs,
                            uint8_t count, uint16_t fc, uint16_t bc, uint8_t scale);
/* 姓名「王一博」和班级「24应物一班」两行固定内容（字模在 font.h） */
void ILI9341_Show_Name(uint16_t x, uint16_t y, uint16_t fc, uint16_t bc, uint8_t scale);
void ILI9341_Show_Class(uint16_t x, uint16_t y, uint16_t fc, uint16_t bc, uint8_t scale);
void ILI9341_Show_UInt(uint16_t x, uint16_t y, uint16_t num, uint16_t fc,
                       uint16_t bc, uint8_t size);   /* 只输出十进制数字，不依赖 printf */

/* 背光控制 */
void ILI9341_Backlight_On(void);
void ILI9341_Backlight_Off(void);

#endif /* __ILI9341_H */
