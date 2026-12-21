/**
 * @file    LCD_UI_task.c
 * @brief   答辩展示界面 v2（ILI9341 320x240 横屏）
 *
 *  页面 0「监测面板」：温度 / 湿度 / 步数三张卡片 + 晃动活动条 + 传感器状态胶囊
 *  页面 1「个人信息」：姓名 / 班级 / 学号
 *
 *  交互：
 *    轻触屏幕 -> 两页切换（松手瞬间动作）
 *    监测页长按步数卡片 1.2 秒 -> 步数清零
 *
 *  刷新策略：卡片区域局部重绘，避免整屏闪烁。
 */

#include "LCD_UI_task.h"
#include "app_task.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "ili9341.h"
#include "xpt2046.h"
#include "DHT11_task.h"

/* ========================= 页面 ========================= */
#define UI_PAGE_DASH           0U
#define UI_PAGE_INFO           1U
#define UI_PAGE_COUNT          2U

/* 面板实测：底部有一段 GRAM 超出代码里的 240 行，必须从 0 清到 319，
 * 否则那段从未写入的区域会显示随机噪声（照片里的蓝白花屏）。
 * 若控制器只有 240 行，超出部分会回绕到顶部，随后被界面绘制覆盖，无副作用。 */
#define UI_GRAM_BOTTOM         319U

/* ========================= 配色 ========================= */
#define UI_TITLE_BG            0x0217U
#define UI_PANEL               0x0821U
#define UI_TRACK               0x2104U
#define UI_ACCENT_TEMP         0xFD20U   /* 橙 */
#define UI_ACCENT_HUM          0x07FFU   /* 青 */
#define UI_ACCENT_STEP         0x07E0U   /* 绿 */
#define UI_ACCENT_DIM          0x528AU

/* ========================= 布局 ========================= */
#define UI_TITLE_H             26U
#define UI_TITLE_TEXT_Y        5U

/* 温湿度卡片：28~100 */
#define UI_TEMP_X1             8U
#define UI_TEMP_Y1             28U
#define UI_TEMP_X2             152U
#define UI_TEMP_Y2             100U
#define UI_HUM_X1              168U
#define UI_HUM_Y1              28U
#define UI_HUM_X2              312U
#define UI_HUM_Y2              100U
#define UI_CARD_LABEL_Y        34U
#define UI_CARD_VALUE_Y        50U      /* scale=3 -> 50~97 */

/* 步数卡片：106~184 */
#define UI_STEP_X1             8U
#define UI_STEP_Y1             106U
#define UI_STEP_X2             312U
#define UI_STEP_Y2             184U
#define UI_STEP_LABEL_Y        112U
#define UI_STEP_VALUE_Y        118U     /* scale=4 -> 118~181 */
#define UI_STEP_SCALE          4U
#define UI_MOTION_X            232U
#define UI_MOTION_Y            112U
#define UI_BAR_X1              20U
#define UI_BAR_X2              300U
#define UI_BAR_Y1              178U
#define UI_BAR_Y2              181U

/* 状态胶囊：190~210 */
#define UI_STATUS_Y            190U
#define UI_STATUS_TEXT_Y       195U
#define UI_PILL_L_X1           16U
#define UI_PILL_L_X2           152U
#define UI_PILL_R_X1           168U
#define UI_PILL_R_X2           304U
#define UI_PILL_Y1             190U
#define UI_PILL_Y2             208U

/* 底部提示：214~239 */
#define UI_FOOTER_Y            214U
#define UI_FOOTER_TEXT_Y       220U
#define UI_LONG_PRESS_MS       1200U

/* 个人信息页 */
#define UI_NAME_X              112U
#define UI_NAME_Y              36U
#define UI_NAME_SCALE          2U
#define UI_LABEL_X             32U
#define UI_VALUE_X             104U
#define UI_CLASS_Y             96U
#define UI_ID_Y                124U
#define UI_INFO_NOTE_Y         164U
#define UI_STUDENT_ID          "249051191005"
#define UI_FW_TAG              "FW V5.1  MPU6050 + DHT11"

/* ========================= 运行状态 ========================= */
static uint8_t s_page          = UI_PAGE_DASH;
static uint8_t s_touch_down    = 0U;
static uint8_t s_long_done     = 0U;
static TickType_t s_touch_start = 0U;
static uint16_t s_touch_x      = 0U;
static uint16_t s_touch_y      = 0U;
static DHT11_Result_t  s_dht;
static MPU6050_Result_t s_mpu;
static uint8_t s_dht_valid     = 0U;
static uint8_t s_mpu_valid     = 0U;
static uint8_t s_reset_flash   = 0U;

/* ========================= 小工具 ========================= */

static uint8_t LCD_UI_StrLen(const char *str)
{
    uint8_t n = 0U;
    while ((*str != '\0') && (n < 48U)) {
        n++;
        str++;
    }
    return n;
}

static void LCD_UI_ShowCentered(uint16_t y, const char *str,
                                uint16_t fc, uint16_t bc)
{
    uint8_t len = LCD_UI_StrLen(str);
    uint16_t x = (uint16_t)((LCD_W - (uint16_t)len * 8U) / 2U);
    ILI9341_Show_String(x, y, str, fc, bc, 16U);
}

static uint8_t LCD_UI_ShowNumScaled(uint16_t x, uint16_t y, uint16_t num,
                                    uint16_t fc, uint16_t bc, uint8_t scale)
{
    char buf[5];
    uint8_t i = 0U;
    uint8_t n = 0U;
    uint16_t cx = x;

    if (num == 0U) {
        ILI9341_Show_Char_Scaled(cx, y, '0', fc, bc, scale);
        return 1U;
    }
    while (num > 0U) {
        buf[i] = (char)('0' + (num % 10U));
        i++;
        num = (uint16_t)(num / 10U);
    }
    n = i;
    while (i > 0U) {
        i--;
        ILI9341_Show_Char_Scaled(cx, y, buf[i], fc, bc, scale);
        cx = (uint16_t)(cx + 8U * scale);
    }
    return n;
}

static void LCD_UI_ShowNumCentered(uint16_t y, uint16_t num, uint16_t color,
                                   uint16_t bc, uint8_t scale)
{
    uint8_t digits;
    uint16_t x;

    if (num >= 1000U) {
        digits = 4U;
    } else if (num >= 100U) {
        digits = 3U;
    } else if (num >= 10U) {
        digits = 2U;
    } else {
        digits = 1U;
    }
    x = (uint16_t)((LCD_W - (uint16_t)digits * 8U * scale) / 2U);
    (void)LCD_UI_ShowNumScaled(x, y, num, color, bc, scale);
}

/** 标题栏：左侧色条 + 居中标题 + 页码 */
static void LCD_UI_DrawTitle(const char *title, uint8_t page)
{
    ILI9341_Fill(0U, 0U, (uint16_t)(LCD_W - 1U), (uint16_t)(UI_TITLE_H - 1U), UI_TITLE_BG);
    ILI9341_Fill(0U, 0U, 4U, (uint16_t)(UI_TITLE_H - 1U), UI_ACCENT_STEP);
    LCD_UI_ShowCentered(UI_TITLE_TEXT_Y, title, WHITE, UI_TITLE_BG);
    ILI9341_Show_Char(286U, UI_TITLE_TEXT_Y, (char)('0' + page), WHITE, UI_TITLE_BG, 16U);
    ILI9341_Show_String(294U, UI_TITLE_TEXT_Y, "/2", LIGHT_BLUE, UI_TITLE_BG, 16U);
}

/** 卡片：底色 + 4 条细边 + 顶部强调线 */
static void LCD_UI_DrawCard(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2,
                            uint16_t accent)
{
    ILI9341_Fill(x1, y1, x2, y2, UI_PANEL);
    ILI9341_Draw_Rect(x1, y1, x2, y2, UI_ACCENT_DIM, 0U);
    ILI9341_Fill((uint16_t)(x1 + 1U), (uint16_t)(y1 + 1U),
                 (uint16_t)(x2 - 1U), (uint16_t)(y1 + 2U), accent);
}

static void LCD_UI_DrawFooter(const char *hint)
{
    ILI9341_Fill(0U, UI_FOOTER_Y, (uint16_t)(LCD_W - 1U), UI_GRAM_BOTTOM, BLACK);
    ILI9341_Draw_Line(16U, UI_FOOTER_Y, 303U, UI_FOOTER_Y, UI_ACCENT_DIM);
    LCD_UI_ShowCentered(UI_FOOTER_TEXT_Y, hint, LIGHT_BLUE, BLACK);
}

/* ========================= 个人信息页 ========================= */

static void LCD_UI_DrawInfoPage(void)
{
    ILI9341_Clear(BLACK);
    LCD_UI_DrawTitle("STUDENT INFO", 2U);

    LCD_UI_DrawCard(24U, 32U, 295U, 74U, UI_ACCENT_TEMP);
    ILI9341_Show_Name(UI_NAME_X, UI_NAME_Y, YELLOW, UI_PANEL, UI_NAME_SCALE);

    ILI9341_Show_String(UI_LABEL_X, UI_CLASS_Y, "CLASS:", GRAY, BLACK, 16U);
    ILI9341_Show_Class(UI_VALUE_X, UI_CLASS_Y, WHITE, BLACK, 1U);

    ILI9341_Show_String(UI_LABEL_X, UI_ID_Y, "ID   :", GRAY, BLACK, 16U);
    ILI9341_Show_String(UI_VALUE_X, UI_ID_Y, UI_STUDENT_ID, WHITE, BLACK, 16U);

    ILI9341_Draw_Line(16U, 152U, 303U, 152U, UI_ACCENT_DIM);
    LCD_UI_ShowCentered(UI_INFO_NOTE_Y, "SENSOR DEMO / STM32F103", LIGHT_BLUE, BLACK);
    LCD_UI_ShowCentered(186U, UI_FW_TAG, GRAY, BLACK);

    LCD_UI_DrawFooter("TAP -> MONITOR PAGE");
}

/* ========================= 监测面板 ========================= */

/** 两个状态胶囊 */
static void LCD_UI_UpdateStatus(void)
{
    const char *dht_txt;
    const char *mpu_txt;
    uint16_t dht_color;
    uint16_t mpu_color;

    ILI9341_Fill(0U, UI_STATUS_Y, (uint16_t)(LCD_W - 1U),
                 (uint16_t)(UI_FOOTER_Y - 1U), BLACK);

    ILI9341_Fill(UI_PILL_L_X1, UI_PILL_Y1, UI_PILL_L_X2, UI_PILL_Y2, UI_PANEL);
    ILI9341_Fill(UI_PILL_R_X1, UI_PILL_Y1, UI_PILL_R_X2, UI_PILL_Y2, UI_PANEL);
    ILI9341_Draw_Rect(UI_PILL_L_X1, UI_PILL_Y1, UI_PILL_L_X2, UI_PILL_Y2, UI_ACCENT_DIM, 0U);
    ILI9341_Draw_Rect(UI_PILL_R_X1, UI_PILL_Y1, UI_PILL_R_X2, UI_PILL_Y2, UI_ACCENT_DIM, 0U);

    if ((s_dht_valid == 0U) || (s_dht.status != DHT11_OK)) {
        dht_txt = "DHT11: ERROR";
        dht_color = RED;
    } else {
        dht_txt = "DHT11: OK";
        dht_color = GREEN;
    }
    if ((s_mpu_valid == 0U) || (s_mpu.status != MPU6050_OK)) {
        mpu_txt = "MPU6050: ERROR";
        mpu_color = RED;
    } else {
        mpu_txt = "MPU6050: OK";
        mpu_color = GREEN;
    }

    ILI9341_Show_String(24U, UI_STATUS_TEXT_Y, dht_txt, dht_color, UI_PANEL, 16U);
    ILI9341_Show_String(176U, UI_STATUS_TEXT_Y, mpu_txt, mpu_color, UI_PANEL, 16U);
}

/** 温湿度卡片内容 */
static void LCD_UI_UpdateDht(void)
{
    uint16_t temp;
    uint16_t hum;
    uint8_t i;

    ILI9341_Fill((uint16_t)(UI_TEMP_X1 + 1U), (uint16_t)(UI_TEMP_Y1 + 3U),
                 (uint16_t)(UI_TEMP_X2 - 1U), (uint16_t)(UI_TEMP_Y2 - 1U), UI_PANEL);
    ILI9341_Fill((uint16_t)(UI_HUM_X1 + 1U), (uint16_t)(UI_HUM_Y1 + 3U),
                 (uint16_t)(UI_HUM_X2 - 1U), (uint16_t)(UI_HUM_Y2 - 1U), UI_PANEL);

    ILI9341_Show_String((uint16_t)(UI_TEMP_X1 + 12U), UI_CARD_LABEL_Y,
                        "TEMP", LIGHT_BLUE, UI_PANEL, 16U);
    ILI9341_Show_String((uint16_t)(UI_HUM_X1 + 12U), UI_CARD_LABEL_Y,
                        "HUMIDITY", LIGHT_BLUE, UI_PANEL, 16U);

    if ((s_dht_valid == 0U) || (s_dht.status != DHT11_OK)) {
        ILI9341_Show_String((uint16_t)(UI_TEMP_X1 + 24U), UI_CARD_VALUE_Y,
                            "---", GRAY, UI_PANEL, 16U);
        ILI9341_Show_String((uint16_t)(UI_HUM_X1 + 24U), UI_CARD_VALUE_Y,
                            "---", GRAY, UI_PANEL, 16U);
        return;
    }

    temp = s_dht.temperature;
    hum  = s_dht.humidity;
    i = LCD_UI_ShowNumScaled((uint16_t)(UI_TEMP_X1 + 16U), UI_CARD_VALUE_Y,
                             temp, UI_ACCENT_TEMP, UI_PANEL, 3U);
    ILI9341_Show_Char_Scaled((uint16_t)(UI_TEMP_X1 + 16U + (uint16_t)i * 24U + 4U),
                             (uint16_t)(UI_CARD_VALUE_Y + 16U), 'C', WHITE, UI_PANEL, 2U);

    i = LCD_UI_ShowNumScaled((uint16_t)(UI_HUM_X1 + 16U), UI_CARD_VALUE_Y,
                             hum, UI_ACCENT_HUM, UI_PANEL, 3U);
    ILI9341_Show_Char_Scaled((uint16_t)(UI_HUM_X1 + 16U + (uint16_t)i * 24U + 4U),
                             (uint16_t)(UI_CARD_VALUE_Y + 16U), '%', WHITE, UI_PANEL, 2U);
}

/** 步数卡片内容 + 活动条 */
static void LCD_UI_UpdateSteps(void)
{
    const char *motion_txt;
    uint16_t motion_color;
    uint16_t bar_len;

    ILI9341_Fill((uint16_t)(UI_STEP_X1 + 1U), (uint16_t)(UI_STEP_Y1 + 3U),
                 (uint16_t)(UI_STEP_X2 - 1U), (uint16_t)(UI_STEP_Y2 - 1U), UI_PANEL);

    ILI9341_Show_String((uint16_t)(UI_STEP_X1 + 12U), UI_STEP_LABEL_Y,
                        "STEPS", LIGHT_BLUE, UI_PANEL, 16U);

    if ((s_mpu_valid == 0U) || (s_mpu.status != MPU6050_OK)) {
        ILI9341_Show_String(112U, (uint16_t)(UI_STEP_VALUE_Y + 16U),
                            "----", GRAY, UI_PANEL, 16U);
        motion_txt = "NO SENSOR";
        motion_color = RED;
        bar_len = 0U;
    } else {
        LCD_UI_ShowNumCentered(UI_STEP_VALUE_Y, s_mpu.steps,
                               UI_ACCENT_STEP, UI_PANEL, UI_STEP_SCALE);
        motion_txt = (s_mpu.motion != 0U) ? "ACTIVE" : "IDLE";
        motion_color = (s_mpu.motion != 0U) ? YELLOW : LIGHT_GREEN;
        bar_len = (uint16_t)(s_mpu.energy / 300UL);
        if (bar_len > (UI_BAR_X2 - UI_BAR_X1)) {
            bar_len = UI_BAR_X2 - UI_BAR_X1;
        }
    }

    ILI9341_Show_String(UI_MOTION_X, UI_MOTION_Y, motion_txt, motion_color, UI_PANEL, 16U);

    /* 活动条：轨道 + 实时能量填充 */
    ILI9341_Fill(UI_BAR_X1, UI_BAR_Y1, UI_BAR_X2, UI_BAR_Y2, UI_TRACK);
    if (bar_len > 0U) {
        ILI9341_Fill(UI_BAR_X1, UI_BAR_Y1,
                     (uint16_t)(UI_BAR_X1 + bar_len), UI_BAR_Y2,
                     (s_reset_flash != 0U) ? YELLOW : UI_ACCENT_STEP);
    }
}

static void LCD_UI_DrawDashboard(void)
{
    ILI9341_Clear(BLACK);
    LCD_UI_DrawTitle("ENV / STEP MONITOR", 1U);

    LCD_UI_DrawCard(UI_TEMP_X1, UI_TEMP_Y1, UI_TEMP_X2, UI_TEMP_Y2, UI_ACCENT_TEMP);
    LCD_UI_DrawCard(UI_HUM_X1,  UI_HUM_Y1,  UI_HUM_X2,  UI_HUM_Y2,  UI_ACCENT_HUM);
    LCD_UI_DrawCard(UI_STEP_X1, UI_STEP_Y1, UI_STEP_X2, UI_STEP_Y2, UI_ACCENT_STEP);

    LCD_UI_UpdateDht();
    LCD_UI_UpdateSteps();
    LCD_UI_UpdateStatus();

    LCD_UI_DrawFooter("TAP: INFO   HOLD STEP CARD: RESET");
}

static void LCD_UI_ShowPage(uint8_t page)
{
    s_page = page;
    if (page == UI_PAGE_DASH) {
        LCD_UI_DrawDashboard();
    } else {
        LCD_UI_DrawInfoPage();
    }
}

static void LCD_UI_TogglePage(void)
{
    LCD_UI_ShowPage((uint8_t)((s_page + 1U) % UI_PAGE_COUNT));
}

/* ========================= 对外接口 ========================= */

void LCD_UI_Task_Init(void)
{
    s_dht_valid = 0U;
    s_mpu_valid = 0U;
    /* 清到 319 行：冲掉底部从未写入的 GRAM（蓝白噪声花屏） */
    ILI9341_Fill(0U, 0U, (uint16_t)(LCD_W - 1U), UI_GRAM_BOTTOM, BLACK);
    ILI9341_Fill(0U, 0U, (uint16_t)(LCD_W - 1U), UI_GRAM_BOTTOM, BLACK);
    LCD_UI_ShowPage(UI_PAGE_DASH);
}

void LCD_UI_Task_Entry(void *pvParameters)
{
    uint8_t cmd;
    uint16_t tx;
    uint16_t ty;
    DHT11_Result_t dht;
    MPU6050_Result_t mpu;
    uint8_t pressed;
    TickType_t now;

    (void)pvParameters;

    for (;;) {
        now = xTaskGetTickCount();

        while (xQueueReceive(g_ui_cmd_queue, &cmd, 0U) == pdTRUE) {
            if (cmd == UI_CMD_BACK) {
                LCD_UI_TogglePage();
            }
        }

        while (xQueueReceive(g_dht_display_queue, &dht, 0U) == pdTRUE) {
            s_dht = dht;
            s_dht_valid = 1U;
            if (s_page == UI_PAGE_DASH) {
                LCD_UI_UpdateDht();
                LCD_UI_UpdateStatus();
            }
        }

        while (xQueueReceive(g_mpu_display_queue, &mpu, 0U) == pdTRUE) {
            s_mpu = mpu;
            s_mpu_valid = 1U;
            if (s_page == UI_PAGE_DASH) {
                LCD_UI_UpdateSteps();
                LCD_UI_UpdateStatus();
            }
        }

        pressed = XPT2046_ReadPixel(&tx, &ty);
        if (pressed != 0U) {
            if (s_touch_down == 0U) {
                s_touch_down = 1U;
                s_long_done = 0U;
                s_touch_start = now;
                s_touch_x = tx;
                s_touch_y = ty;
            } else if ((s_long_done == 0U) && (s_page == UI_PAGE_DASH) &&
                       (s_touch_x >= UI_STEP_X1) && (s_touch_x <= UI_STEP_X2) &&
                       (s_touch_y >= UI_STEP_Y1) && (s_touch_y <= UI_STEP_Y2) &&
                       ((now - s_touch_start) >= pdMS_TO_TICKS(UI_LONG_PRESS_MS))) {
                cmd = MPU_CMD_RESET_STEPS;
                (void)xQueueSend(g_mpu_cmd_queue, &cmd, 0U);
                s_long_done = 1U;
                s_reset_flash = 1U;
                LCD_UI_UpdateSteps();
            }
        } else {
            if ((s_touch_down != 0U) && (s_long_done == 0U)) {
                LCD_UI_TogglePage();
            }
            if ((s_reset_flash != 0U) &&
                ((now - s_touch_start) >= pdMS_TO_TICKS(2000U))) {
                s_reset_flash = 0U;
                if (s_page == UI_PAGE_DASH) {
                    LCD_UI_UpdateSteps();
                }
            }
            s_touch_down = 0U;
            s_long_done = 0U;
        }

        vTaskDelay(pdMS_TO_TICKS(20U));
    }
}
