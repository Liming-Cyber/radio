#pragma once 
#include "audio_element.h"
#include "esp_peripherals.h"
#include "audio_pipeline.h"

typedef struct
{
    const char * hls_url;
    const char * program_name;
} HLS_INFO_two;

#define MAX_HLS_URL_NUM 5           // 定义的电台数量,增加电台才需要增加
#define MAX_MUSIC_FILES 40          // 最大歌曲数量
#define MAX_living_recoder_FILES 40          // 最大录制曲子数量

void living_aac_I2s___living_file_sd___pipeline_from_sd_start(esp_periph_set_handle_t set);

void wifi_connect(esp_periph_set_handle_t set);

void pipe_living_I2s_end();
void pipe_living_I2s_restart(uint8_t HLS_list_index);

void pipe_http_sd_end();
void pipe_http_sd_restart(uint8_t HLS_list_index);

void pipeline_from_sd_end();
void pipeline_from_sd_restart(bool type);




