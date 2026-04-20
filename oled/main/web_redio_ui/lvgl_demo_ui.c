#include "lvgl.h"
#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include <stdio.h>
#include <string.h>

// 按键/音频库
#include "button/board_button.h"
#include "audio_element.h"
#include "audio_pipeline.h"
#include "periph_wifi.h"
#include "http_file_sd_I2s/http_file_sd_I2s.h"
#include "http_file_sd_I2s/seek/seek.h"
#include "esp_lvgl_port.h"

#include "esp_peripherals.h"
#include "board.h"

//lvgl    
static const char *TAG = "lvgl_gui";
LV_FONT_DECLARE(lv_font_myfont_8)
static lv_obj_t* my_scr1 = NULL;            // 网络收音机屏幕
static lv_indev_t* my_indev = NULL;         // 设备对象
static lv_obj_t* radio_label = NULL;        // 网络节目名称标签
static lv_group_t* g_page1 = NULL;  // 页面1专用 // 定义焦点组
lv_obj_t* time_label = NULL; 

//函数回调
static void keypad_read_cb(struct _lv_indev_drv_t* indev_drv, lv_indev_data_t* data);
static void radio_label_event_cb(lv_event_t* e);
static void internet_radio_scr_create(lv_disp_t *disp);

extern uint8_t HLS_list_index;
extern HLS_INFO_two HLS_URL_NAME[MAX_HLS_URL_NUM];

extern uint8_t current_file_idx;
extern char music_file_names[MAX_MUSIC_FILES][64];   // 文件名（显示用）
extern int music_file_count;//扫描到的歌曲数量

extern uint8_t living_recoder_file_idx;
extern char living_recoder_file_names[MAX_living_recoder_FILES][64];   // 文件名（显示用）
extern int living_recoder_file_count ;                     // 找到的数量

extern bool music_or_livingrecoder;

static int current_play_ms = 0;
static void time_task(void *pvParameters)
{
    while (1)
    {
        vTaskDelay(pdMS_TO_TICKS(1000));

        play_time_control(&current_play_ms, "");
        // 2. 转成 00:00
        int sec = current_play_ms / 1000;
        char time_str[16];
        snprintf(time_str, 16, "%02d:%02d", sec / 60, sec % 60);
        ESP_LOGI("TIME", "播放时间：%s", time_str); // 测试用

        if (lvgl_port_lock(10)) {
            lv_label_set_text(time_label, time_str);
        }
        lvgl_port_unlock();
    }
}

/**
 * @brief LVGL读取键盘回调函数（只读取按键，只设置标志位）
 */
static void keypad_read_cb(struct _lv_indev_drv_t* indev_drv, lv_indev_data_t* data)
{
    static button_event_t g_buttons_event[BUTTON_NUM] = {0};
    board_button_get_event(g_buttons_event);

    if (g_buttons_event[0] == BUTTON_SINGLE_CLICK) {
        data->key = 'q';
        data->state = LV_INDEV_STATE_PRESSED;
        board_button_clean_event();
    }

    else if (g_buttons_event[1] == BUTTON_SINGLE_CLICK) {
        data->key = 'w';
        data->state = LV_INDEV_STATE_PRESSED;
        board_button_clean_event();
    }

    else if (g_buttons_event[2] == BUTTON_SINGLE_CLICK) {
        data->key = 'e';
        data->state = LV_INDEV_STATE_PRESSED;
        board_button_clean_event();
    }

    else if (g_buttons_event[3] == BUTTON_SINGLE_CLICK) {
        data->key = 'r';
        data->state = LV_INDEV_STATE_PRESSED;
        board_button_clean_event();
    }
    else
    data->state = LV_INDEV_STATE_RELEASED;
}

/**
 * @brief 网络电台label回调函数
 */
// static void radio_label_event_cb(lv_event_t* e)
// {
//     lv_obj_t* obj = lv_event_get_target(e);
//     lv_event_code_t code = lv_event_get_code(e);
//     if (code == LV_EVENT_KEY) {
//         uint32_t get_key = lv_indev_get_key(lv_indev_get_act());
//         if (get_key == 'w' && my_scr1 == lv_scr_act())
//         {
//             HLS_list_index++;
//             if (HLS_list_index == MAX_HLS_URL_NUM)
//                 HLS_list_index = 0;
//             lv_label_set_text_fmt(obj, "%s", HLS_URL_NAME[HLS_list_index].program_name);
//             pipe_living_I2s_end();
//             pipe_living_I2s_restart(HLS_list_index);
//             pipe_http_sd_end();
//             pipe_http_sd_restart(HLS_list_index);
//             ESP_LOGI("SCAN", "现在电台 [%d]: %s", HLS_list_index, HLS_URL_NAME[HLS_list_index].program_name);
//             play_time_control(&current_play_ms, "stop");
//             play_time_control(&current_play_ms, "start");       
//             ESP_LOGI(TAG, "**********************************");
//         }
//         else if (get_key == 'e' && my_scr1 == lv_scr_act())
//         {
//             HLS_list_index--;
//             if (HLS_list_index == 255)
//                 HLS_list_index = MAX_HLS_URL_NUM - 1;
//             lv_label_set_text_fmt(obj, "%s", HLS_URL_NAME[HLS_list_index].program_name);
//             pipe_living_I2s_end();
//             pipe_living_I2s_restart(HLS_list_index);
//             pipe_http_sd_end();
//             pipe_http_sd_restart(HLS_list_index);
//             ESP_LOGI("SCAN", "现在电台 [%d]: %s", HLS_list_index, HLS_URL_NAME[HLS_list_index].program_name);      
//             play_time_control(&current_play_ms, "stop");
//             play_time_control(&current_play_ms, "start");       
//             ESP_LOGI(TAG, "**********************************");
//         }
//     }
// }

//播放SD卡里的音乐文件，按键切歌
static void radio_label_event_cb(lv_event_t* e)
{
    lv_obj_t* obj = lv_event_get_target(e);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_KEY) {
        uint32_t get_key = lv_indev_get_key(lv_indev_get_act());
        if (get_key == 'w' && my_scr1 == lv_scr_act())
        {
            if(music_or_livingrecoder == 0){
                current_file_idx++;
                if (current_file_idx == music_file_count)
                    current_file_idx = 0;
                //lv_label_set_text_fmt(obj, "%s", HLS_URL_NAME[current_file_idx].program_name);              
                pipeline_from_sd_end();
                pipeline_from_sd_restart(music_or_livingrecoder);
                ESP_LOGI("SCAN", "现在歌曲 [%d]: %s", current_file_idx, music_file_names[current_file_idx]);                     
                play_time_control(&current_play_ms, "stop");
                play_time_control(&current_play_ms, "start");          
                ESP_LOGI(TAG, "**********************************");
            }
            else{
                living_recoder_file_idx++;
                if (living_recoder_file_idx == living_recoder_file_count)
                    living_recoder_file_idx = 0;
                //lv_label_set_text_fmt(obj, "%s", HLS_URL_NAME[current_file_idx].program_name);            
                pipeline_from_sd_end();
                pipeline_from_sd_restart(music_or_livingrecoder);
                ESP_LOGI("SCAN", "现在录制的电台 [%d]: %s", living_recoder_file_idx, living_recoder_file_names[living_recoder_file_idx]);                     
                play_time_control(&current_play_ms, "stop");
                play_time_control(&current_play_ms, "start");      
                ESP_LOGI(TAG, "**********************************");
            }     
        }
        else if (get_key == 'e' && my_scr1 == lv_scr_act())
        {
            if(music_or_livingrecoder == 0){
                current_file_idx--;
                if (current_file_idx == 255)
                    current_file_idx = music_file_count - 1;
                //lv_label_set_text_fmt(obj, "%s", HLS_URL_NAME[current_file_idx].program_name);               
                pipeline_from_sd_end();
                pipeline_from_sd_restart(music_or_livingrecoder);
                ESP_LOGI("SCAN", "现在歌曲 [%d]: %s", current_file_idx, music_file_names[current_file_idx]);
                play_time_control(&current_play_ms, "stop");
                play_time_control(&current_play_ms, "start"); 
                ESP_LOGI(TAG, "**********************************");
            }
            else{
                living_recoder_file_idx--;
                if (living_recoder_file_idx == 255)
                    living_recoder_file_idx = living_recoder_file_count - 1;
                //lv_label_set_text_fmt(obj, "%s", HLS_URL_NAME[current_file_idx].program_name);             
                pipeline_from_sd_end();
                pipeline_from_sd_restart(music_or_livingrecoder);
                ESP_LOGI("SCAN", "现在录制的电台 [%d]: %s", living_recoder_file_idx, living_recoder_file_names[living_recoder_file_idx]);
                play_time_control(&current_play_ms, "stop");
                play_time_control(&current_play_ms, "start"); 
                ESP_LOGI(TAG, "**********************************");
            }    
        }
    }
}

//创建屏幕一
static void internet_radio_scr_create(lv_disp_t *disp)
{
    my_scr1 = lv_obj_create(NULL);

    lv_obj_set_flex_flow(my_scr1, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(my_scr1, 0, 0);

    radio_label = lv_label_create(my_scr1);
    lv_obj_set_width(radio_label, 128);
    lv_obj_set_style_text_font(radio_label, &lv_font_myfont_8, 0);
    lv_label_set_text_fmt(radio_label, "%s", HLS_URL_NAME[HLS_list_index].program_name);

    time_label = lv_label_create(my_scr1);
    lv_obj_set_width(time_label, 128);
    char time_str[16];
    snprintf(time_str, 16, "%02d:%02d", current_play_ms / 1000 / 60, current_play_ms / 1000 % 60);
    lv_label_set_text(time_label, time_str);

    lv_group_add_obj(g_page1, radio_label);
    lv_obj_add_event_cb(radio_label, radio_label_event_cb, LV_EVENT_KEY, NULL);
}

/**
 * @brief LVGL GUI程序
 */
void my_lvgl_app(lv_disp_t *disp)
{
    static lv_indev_drv_t indev_drv;
    lv_indev_drv_init(&indev_drv);
    indev_drv.type = LV_INDEV_TYPE_KEYPAD;
    indev_drv.read_cb = keypad_read_cb;
    my_indev = lv_indev_drv_register(&indev_drv);

    // 1. 创建两个独立焦点组
    g_page1 = lv_group_create();

    internet_radio_scr_create(disp);

    lv_group_focus_obj(radio_label);
    lv_scr_load(my_scr1);
    lv_indev_set_group(my_indev, g_page1);

    xTaskCreate(time_task, "time_task", 1024*4, NULL, 1, NULL);
}

void example_lvgl_demo_ui(lv_disp_t *disp)
{
    lv_obj_t *scr = lv_disp_get_scr_act(disp);
    lv_obj_t *label = lv_label_create(scr);
    lv_label_set_long_mode(label, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_label_set_text(label, "Hello Espressif, Hello LVGL.");
    lv_obj_set_width(label, disp->driver->hor_res);
    lv_obj_align(label, LV_ALIGN_TOP_MID, 0, 0);
}