/**
 * @file    LCD_UI_task.h
 * @brief   LCD 界面任务：答辩展示页面，触摸切换
 *
 *  页面 0「监测面板」：温度 / 湿度 / 步数 / 传感器状态
 *  页面 1「个人信息」：姓名 / 班级 / 学号
 *  轻触屏幕任意位置：两页来回切换
 *  在监测面板长按步数卡片 1.2 秒：步数清零
 *
 * 该模块遵循工程约定：<模块>_Task_Init() 做硬件与界面初始化，
 * <模块>_Task_Entry() 是 FreeRTOS 任务入口。
 */
#ifndef __LCD_UI_TASK_H
#define __LCD_UI_TASK_H

#include "stm32f10x.h"

/* 电容按键（T-PAD = PA1）可选扩展开关：
 * 0 = 关闭（默认，不影响任何现有功能）
 * 1 = 打开：短按翻页，长按(>1s) 同样翻页 */
#ifndef CAP_KEY_ENABLE
#define CAP_KEY_ENABLE          0
#endif

void LCD_UI_Task_Init(void);
void LCD_UI_Task_Entry(void *pvParameters);

#endif /* __LCD_UI_TASK_H */
