/*
 * SPDX-FileCopyrightText: 2024 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "board_button.h"
#include "iot_button.h"

static const char *TAG = "board_button";

// 按钮GPIO端口定义
static const int button_gpio_port[BUTTON_NUM] = {
    GPIO_INPUT_BUTTON1,
    GPIO_INPUT_BUTTON2,
    GPIO_INPUT_BUTTON3,
    GPIO_INPUT_BUTTON4,
};

// 按钮句柄数组
static button_handle_t g_buttons[BUTTON_NUM];

// 按钮事件存储
static board_button_event_group_t g_button_events = {0};

// 获取按钮索引
static int get_btn_index(button_handle_t btn)
{
    for (size_t i = 0; i < BUTTON_NUM; i++) {
        if (g_buttons[i] == btn) {
            return i;
        }
    }
    return -1;
}

// 通用按钮回调函数 - 适配 button 3.2.0 的回调类型
static void button_common_cb(void *arg)
{
    button_handle_t btn = (button_handle_t)arg;
    int btn_index = get_btn_index(btn);
    
    if (btn_index < 0 || btn_index >= BUTTON_NUM) {
        return;
    }
    
    // 获取按钮事件类型
    button_event_t event = iot_button_get_event(btn);
    
    switch (event) {
        case BUTTON_SINGLE_CLICK:
            g_button_events.event[btn_index] = BUTTON_SINGLE_CLICK;
            ESP_LOGI(TAG, "Button %d single click", btn_index);
            break;
        case BUTTON_DOUBLE_CLICK:
            g_button_events.event[btn_index] = BUTTON_DOUBLE_CLICK;
            ESP_LOGI(TAG, "Button %d double click", btn_index);
            break;
        case BUTTON_LONG_PRESS_START:
            g_button_events.event[btn_index] = BUTTON_LONG_PRESS_START;
            ESP_LOGI(TAG, "Button %d long press start", btn_index);
            break;
        case BUTTON_LONG_PRESS_HOLD:
            g_button_events.event[btn_index] = BUTTON_LONG_PRESS_HOLD;
            ESP_LOGI(TAG, "Button %d long press hold", btn_index);
            break;
        default:
            break;
    }
}

// 板载按钮初始化函数
void board_button_init(void)
{
    ESP_LOGI(TAG, "Initializing board buttons");

    // 初始化所有按钮
    for (int i = 0; i < BUTTON_NUM; i++) {
        // button 3.2.0 使用 button_config_t 结构
        button_config_t gpio_btn_cfg = {
            .type = BUTTON_TYPE_GPIO,
            .gpio_button_config = {
                .gpio_num = button_gpio_port[i],
                .active_level = 0,  // 0表示低电平触发（根据实际硬件调整）
            },
        };
        
        // 创建按钮 - button 3.2.0 只需要一个参数
        g_buttons[i] = iot_button_create(&gpio_btn_cfg);
        
        if (g_buttons[i] == NULL) {
            ESP_LOGE(TAG, "Button %d create failed", i);
        } else {
            ESP_LOGI(TAG, "Button %d created successfully on GPIO %d", 
                     i, button_gpio_port[i]);
        }
    }
    
    // 注册按钮回调函数 - 使用统一的回调函数
    for (int i = 0; i < BUTTON_NUM; i++) {
        if (g_buttons[i] != NULL) {
            // 注册各种事件
            iot_button_register_cb(g_buttons[i], BUTTON_SINGLE_CLICK, button_common_cb, g_buttons[i]);
            iot_button_register_cb(g_buttons[i], BUTTON_DOUBLE_CLICK, button_common_cb, g_buttons[i]);
            iot_button_register_cb(g_buttons[i], BUTTON_LONG_PRESS_START, button_common_cb, g_buttons[i]);
            iot_button_register_cb(g_buttons[i], BUTTON_LONG_PRESS_HOLD, button_common_cb, g_buttons[i]);
        }
    }
    
    // 清除事件
    board_button_clean_event();
    
    ESP_LOGI(TAG, "Board button initialization completed");
}

// 获取按钮句柄
button_handle_t board_button_get_handle(int button_num)
{
    if (button_num >= 0 && button_num < BUTTON_NUM) {
        return g_buttons[button_num];
    }
    return NULL;
}

// 获取按钮状态 - 使用 iot_button_get_io_level
int board_button_get_state(int button_num)
{
    if (button_num >= 0 && button_num < BUTTON_NUM && g_buttons[button_num] != NULL) {
        return iot_button_get_key_level(g_buttons[button_num]);
    }
    return 0;
}


// 获取按钮事件
void board_button_get_event(board_button_event_group_t *event_group)
{
    if (event_group != NULL) {
        memcpy(event_group, &g_button_events, sizeof(board_button_event_group_t));
    }
}

// 清除按钮事件
void board_button_clean_event(void)
{
    memset(&g_button_events, 0, sizeof(board_button_event_group_t));
}

// 注销所有按钮
void board_button_deinit(void)
{
    ESP_LOGI(TAG, "Deinitializing board buttons");
    
    for (int i = 0; i < BUTTON_NUM; i++) {
        if (g_buttons[i] != NULL) {
            iot_button_delete(g_buttons[i]);
            g_buttons[i] = NULL;
        }
    }
    
    board_button_clean_event();
    
    ESP_LOGI(TAG, "Board button deinitialization completed");
}