/*
 * SPDX-FileCopyrightText: 2024 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef BOARD_BUTTON_H
#define BOARD_BUTTON_H

#include "iot_button.h"

#ifdef __cplusplus
extern "C" {
#endif

// 按钮数量定义
#define BUTTON_NUM          4

// 按钮事件类型定义
typedef enum {
    BOARD_BUTTON_PRESS_DOWN = 0,
    BOARD_BUTTON_PRESS_UP,
    BOARD_BUTTON_PRESS_REPEAT,
    BOARD_BUTTON_PRESS_REPEAT_DONE,
    BOARD_BUTTON_SINGLE_CLICK,
    BOARD_BUTTON_DOUBLE_CLICK,
    BOARD_BUTTON_MULTIPLE_CLICK,
    BOARD_BUTTON_LONG_PRESS_START,
    BOARD_BUTTON_LONG_PRESS_HOLD,
    BOARD_BUTTON_LONG_PRESS_UP,
    BOARD_BUTTON_EVENT_MAX,
    BOARD_BUTTON_NONE_PRESS,
} board_button_event_t;

// 按钮事件结构
typedef struct {
    board_button_event_t event[BUTTON_NUM];
} board_button_event_group_t;

// 按钮GPIO定义 - 根据您的硬件实际连接修改这些值
#define GPIO_INPUT_BUTTON1  5   // 按钮1的GPIO (请修改为实际值)
#define GPIO_INPUT_BUTTON2  6   // 按钮2的GPIO (请修改为实际值)
#define GPIO_INPUT_BUTTON3  7   // 按钮3的GPIO (请修改为实际值)
#define GPIO_INPUT_BUTTON4  8   // 按钮4的GPIO (请修改为实际值)

/**
 * @brief 初始化板载按钮
 */
void board_button_init(void);

/**
 * @brief 获取按钮句柄
 * @param button_num 按钮编号 (0 到 BUTTON_NUM-1)
 * @return 按钮句柄，失败返回NULL
 */
button_handle_t board_button_get_handle(int button_num);

/**
 * @brief 获取按钮状态
 * @param button_num 按钮编号 (0 到 BUTTON_NUM-1)
 * @return 按钮状态，0表示未按下，1表示按下
 */
int board_button_get_state(int button_num);

/**
 * @brief 获取按钮事件
 * @param event_group 事件组指针，用于存储按钮事件
 */
void board_button_get_event(board_button_event_group_t *event_group);

/**
 * @brief 清除按钮事件
 */
void board_button_clean_event(void);

/**
 * @brief 注销所有按钮
 */
void board_button_deinit(void);

#ifdef __cplusplus
}
#endif

#endif /* BOARD_BUTTON_H */