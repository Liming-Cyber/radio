#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "sdkconfig.h"
#include "audio_element.h"
#include "audio_pipeline.h"
#include "audio_event_iface.h"
#include "audio_common.h"
#include "http_stream.h"
#include "i2s_stream.h"

#include "aac_decoder.h"
#include "mp3_decoder.h"
#include "amr_decoder.h"
#include "opus_decoder.h"
#include "ogg_decoder.h"
#include "flac_decoder.h"
#include "wav_decoder.h"

#include "esp_peripherals.h"
#include "periph_wifi.h"
#include "board.h"
#include "audio_idf_version.h"

#include "fatfs_stream.h"
#include "raw_stream.h"
#include "nvs_flash.h"
#include "sdkconfig.h"
#include "ff.h"
#include <ctype.h>
#include <time.h>
#include <sys/time.h>

#include "http_file_sd_I2s.h"

#if __has_include("esp_idf_version.h")
#include "esp_idf_version.h"
#else
#define ESP_IDF_VERSION_VAL(major, minor, patch) 1
#endif

#if (ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(4, 1, 0))
#include "esp_netif.h"
#else
#include "tcpip_adapter.h"
#endif

static const char *TAG = "PLAY_LIVING_STREAM";

//电台列表与当前正在播放的电台
uint8_t HLS_list_index = 1;  //https://piccpndali.v.myalicdn.com/audio/cctv1_2.m3u8
HLS_INFO_two HLS_URL_NAME[MAX_HLS_URL_NUM]=
{ 
    {.hls_url = "http://lhttp.qingting.fm/live/20500149/64k.mp3", .program_name = "中国之声"}, 
    {.hls_url = "https://piccpndali.v.myalicdn.com/audio/cctv1_2.m3u8", .program_name = "经济之声"},  
    {.hls_url = "http://lhttp.qingting.fm/live/20500149/64k.mp3", .program_name = "音乐之声"}, 
    {.hls_url = "https://piccpndali.v.myalicdn.com/audio/cctv1_2.m3u8", .program_name = "CCTV1"}, 
    {.hls_url = "http://lhttp.qingting.fm/live/20500149/64k.mp3", .program_name = "CCTV4"}, 
};

//SD卡歌曲列表（sd/music） current_file_idx是当前
uint8_t current_file_idx = 3;
char music_file_names[MAX_MUSIC_FILES][64];   // 文件名（显示用）
int music_file_count = 0 ;                     // 找到的歌曲数量
// 支持的音频格式
static const char *audio_exts[] = {
    ".aac", ".ts", ".mp3", ".wav", ".flac", ".ogg", ".opus", ".amr", ".m4a", ".mp4"
};

//SD卡歌曲列表（sd/living_recoder）   living_recoder_file_idx是当前
uint8_t living_recoder_file_idx = 0;
char living_recoder_file_names[MAX_living_recoder_FILES][64];   // 文件名（显示用）
int living_recoder_file_count = 0;                     // 找到的歌曲数量

bool music_or_livingrecoder = 0;  //总控 决定从SD卡播放的是什么 0music 1livingrecoder

//living管道 元素
static audio_pipeline_handle_t pipe_living_I2s;
static audio_element_handle_t http_stream_reader, i2s_stream_writer, living_decoder_element;

//保存到SD卡管道 元素
static audio_pipeline_handle_t pipe_http_sd;
static audio_element_handle_t hls_fatfs_stream_writer_to_sd;
//连接living管道的http_stream_reader
static audio_element_handle_t el_raw_reader;

//从SD卡播放管道 元素
static audio_pipeline_handle_t pipeline_from_sd;
static audio_element_handle_t fatfs_stream_reader, i2s_stream_writer_from_sd, music_decoder;
static int file_size = 0;

//音量
int volume = -25;

void wifi_connect(esp_periph_set_handle_t set)
{ 
    ESP_LOGI(TAG, "[ * ] Start and wait for Wi-Fi network");
    //esp_periph_config_t periph_cfg = DEFAULT_ESP_PERIPH_SET_CONFIG();
    //set = esp_periph_set_init(&periph_cfg);
    periph_wifi_cfg_t wifi_cfg = {
        .wifi_config.sta.ssid = CONFIG_WIFI_SSID,
        .wifi_config.sta.password = CONFIG_WIFI_PASSWORD,
    };
    esp_periph_handle_t wifi_handle = periph_wifi_init(&wifi_cfg);
    esp_periph_start(set, wifi_handle);
    periph_wifi_wait_for_connected(wifi_handle, portMAX_DELAY);
}

// ======================== I2S更新任务   时间任务 ========================
static TaskHandle_t g_i2s_updater_task = NULL;
static bool g_i2s_updater_running = true;
// 保存上一次的参数，避免重复刷新
static bool song_info_printed = false;  
void refresh_i2s_by_decoder(audio_element_handle_t decoder, audio_element_handle_t i2s_el)
{
    if (!decoder || !i2s_el) return;
    i2s_alc_volume_set(i2s_el, volume);
    // 每首歌只打印 1 次
    if (song_info_printed == true) {
        return;
    }

    audio_element_info_t info = {0};
    audio_element_getinfo(decoder, &info);
    
    // 必须读到有效信息才打印
    if (info.sample_rates <= 0 || info.channels <= 0) {
        return;
    }

    // 👇 只要切歌，一定会打印一次
    int total_ms = info.duration;
    int sec = total_ms / 1000;
    int min = sec / 60;
    sec %= 60;
    ESP_LOGI(TAG, "✅ 歌曲总时间：%02d:%02d", min, sec);

    ESP_LOGI("I2S_UPDATER", "✅ 歌曲信息：采样率=%d 位深=%d 通道=%d",
             info.sample_rates, info.bits, info.channels);

    // 配置 I2S（即使参数相同也可以配置，不影响）
    i2s_stream_set_clk(i2s_el, info.sample_rates, info.bits, info.channels);

    // 标记已打印
    song_info_printed = true;
}
void i2s_auto_update_task(void *arg)
{
    audio_element_handle_t cur_dec;
    audio_element_handle_t cur_i2s;

    while (g_i2s_updater_running) {
        cur_dec = NULL;
        cur_i2s = NULL;

        // 检查 LIVING 播放
        if (living_decoder_element && i2s_stream_writer) {
            audio_element_state_t state = audio_element_get_state(living_decoder_element);
            if (state == AEL_STATE_RUNNING) {
                cur_dec = living_decoder_element;
                cur_i2s = i2s_stream_writer;
            }
        }

        // 检查 SD 播放
        if (!cur_dec && music_decoder && i2s_stream_writer_from_sd) {
            audio_element_state_t state = audio_element_get_state(music_decoder);
            if (state == AEL_STATE_RUNNING) {
                cur_dec = music_decoder;
                cur_i2s = i2s_stream_writer_from_sd;
            }
        }

        // 刷新
        if (cur_dec && cur_i2s) {
            refresh_i2s_by_decoder(cur_dec, cur_i2s);
        }

        // ✅ 延长检查时间，避免干扰 I2S
        vTaskDelay(pdMS_TO_TICKS(500));
    }

    vTaskDelete(NULL);
}

static int _http_stream_event_handle(http_stream_event_msg_t *msg)
{
    if (msg->event_id == HTTP_STREAM_RESOLVE_ALL_TRACKS) {
        return ESP_OK;
    }

    if (msg->event_id == HTTP_STREAM_FINISH_TRACK) {
        return http_stream_next_track(msg->el);
    }
    if (msg->event_id == HTTP_STREAM_FINISH_PLAYLIST) {
        return http_stream_fetch_again(msg->el);
    }
    return ESP_OK;
}

//新建http元素
static audio_element_handle_t http_element_init()
{
    ESP_LOGI(TAG, "[*] Create http stream to read data");
    http_stream_cfg_t http_cfg = HTTP_STREAM_CFG_DEFAULT();
    http_cfg.event_handle = _http_stream_event_handle;
    http_cfg.type = AUDIO_STREAM_READER;
    http_cfg.enable_playlist_parser = true;
    http_cfg.multi_out_num = 2;
    return http_stream_init(&http_cfg);
}

//新建I2S元素
static audio_element_handle_t I2S_element_init()
{ 
    ESP_LOGI(TAG, "[*] Create i2s stream to write data to codec chip");
    i2s_stream_cfg_t i2s_cfg_1 = I2S_STREAM_CFG_DEFAULT();
    i2s_cfg_1.type = AUDIO_STREAM_WRITER;
    i2s_cfg_1.use_alc = true;
    return i2s_stream_init(&i2s_cfg_1);
}

//新建并行处理元素
static audio_element_handle_t raw_element_init() 
{
    raw_stream_cfg_t raw_cfg = RAW_STREAM_CFG_DEFAULT();
    raw_cfg.type = AUDIO_STREAM_READER;
    return raw_stream_init(&raw_cfg);
}

//新建文件保存元素
static audio_element_handle_t file_element_write_init()
{
    fatfs_stream_cfg_t fatfs_cfg_1 = FATFS_STREAM_CFG_DEFAULT();
    fatfs_cfg_1.type = AUDIO_STREAM_WRITER;
    return fatfs_stream_init(&fatfs_cfg_1);
}

//新建文件读取元素
static audio_element_handle_t file_element_read_init()
{
    fatfs_stream_cfg_t fatfs_cfg_1 = FATFS_STREAM_CFG_DEFAULT();
    fatfs_cfg_1.type = AUDIO_STREAM_READER;
    return fatfs_stream_init(&fatfs_cfg_1);
}

//下面两个是从SD卡播放用
// 判断是否是音频文件
static bool is_audio_file(const char *name)
{
    int ext_num = sizeof(audio_exts) / sizeof(audio_exts[0]);
    for (int i = 0; i < ext_num; i++) {
        const char *ext = audio_exts[i];
        int name_len = strlen(name);
        int ext_len = strlen(ext);
        if (name_len < ext_len) continue;

        if (strcasecmp(name + name_len - ext_len, ext) == 0) {
            return true;
        }
    }
    return false;
}
 
//扫描函数
// (&music_file_count, 0); 扫描音乐文件夹  参数是扫描到的音乐数量 
//(&living_recoder_file_count, 1); 扫描录音文件夹  参数是扫描到的录音数量
void scan_audio_folder(int* file_count, int type)
{
    const char* dir_path;
    char (*target_names)[64];
    int max_files;

    // 根据 type 选择路径、数组、最大数量
    if (type == 0) {
        dir_path = "0:/Music";
        target_names = music_file_names;
        max_files = MAX_MUSIC_FILES;
    } else {
        dir_path = "0:/living_recoder";
        target_names = living_recoder_file_names;
        max_files = MAX_living_recoder_FILES;
    }

    FF_DIR dir;
    FILINFO fno;
    FRESULT res;

    // 创建目录
    res = f_mkdir(dir_path);
    if (res == FR_OK) {
        ESP_LOGI("SCAN", "自动创建 %s 成功", dir_path);
    } else if (res == FR_EXIST) {
        ESP_LOGI("SCAN", "%s 已存在", dir_path);
    } else {
        ESP_LOGE("SCAN", "创建 %s 失败", dir_path);
        *file_count = 0;
        return;
    }

    // 打开目录
    res = f_opendir(&dir, dir_path);
    if (res != FR_OK) {
        ESP_LOGE("SCAN", "打开 %s 失败", dir_path);
        *file_count = 0;
        return;
    }

    *file_count = 0;

    // 遍历文件
    while (1) {
        res = f_readdir(&dir, &fno);
        if (res != FR_OK || fno.fname[0] == 0 || *file_count >= max_files) {
            break;
        }

        if (fno.fattrib & AM_DIR) continue;

        if (is_audio_file(fno.fname)) {
            strncpy(target_names[*file_count], fno.fname, 63);
            target_names[*file_count][63] = '\0';
            ESP_LOGI("SCAN", "找到文件 [%d]: %s", *file_count, target_names[*file_count]);
            (*file_count)++;
        }
    }

    f_closedir(&dir);
    ESP_LOGI("SCAN", "%s 扫描完成，共 %d 个文件", dir_path, *file_count);
}

//枚举解码方式
typedef enum {
    AUDIO_TYPE_MP3,
    AUDIO_TYPE_AMR,      // 包含 AMRNB/AMRWB
    AUDIO_TYPE_OPUS,
    AUDIO_TYPE_OGG,
    AUDIO_TYPE_FLAC,
    AUDIO_TYPE_WAV,
    AUDIO_TYPE_AAC,      // 包含 AAC/M4A/TS/MP4
    AUDIO_TYPE_UNKNOWN   // 未知类型
} audio_type_t;

// 新建解码元素 —— 已移除所有宏定义，纯靠 audio_type 参数判断
static audio_element_handle_t decoder_element_init(audio_type_t audio_type)
{
    audio_element_handle_t decoder_handle = NULL;

    switch (audio_type) {
        // MP3 解码器
        case AUDIO_TYPE_MP3: {
            ESP_LOGI(TAG, "[2.3] Create mp3 decoder");
            mp3_decoder_cfg_t mp3_cfg = DEFAULT_MP3_DECODER_CONFIG();
            decoder_handle = mp3_decoder_init(&mp3_cfg);
            break;
        }

        // AMR 解码器
        case AUDIO_TYPE_AMR: {
            ESP_LOGI(TAG, "[2.3] Create amr decoder");
            amr_decoder_cfg_t amr_dec_cfg = DEFAULT_AMR_DECODER_CONFIG();
            decoder_handle = amr_decoder_init(&amr_dec_cfg);
            break;
        }

        // OPUS 解码器
        case AUDIO_TYPE_OPUS: {
            ESP_LOGI(TAG, "[2.3] Create opus decoder");
            opus_decoder_cfg_t opus_dec_cfg = DEFAULT_OPUS_DECODER_CONFIG();
            decoder_handle = decoder_opus_init(&opus_dec_cfg);
            break;
        }

        // OGG 解码器
        case AUDIO_TYPE_OGG: {
            ESP_LOGI(TAG, "[2.3] Create ogg decoder");
            ogg_decoder_cfg_t ogg_dec_cfg = DEFAULT_OGG_DECODER_CONFIG();
            decoder_handle = ogg_decoder_init(&ogg_dec_cfg);
            break;
        }

        // FLAC 解码器
        case AUDIO_TYPE_FLAC: {
            ESP_LOGI(TAG, "[2.3] Create flac decoder");
            flac_decoder_cfg_t flac_dec_cfg = DEFAULT_FLAC_DECODER_CONFIG();
            decoder_handle = flac_decoder_init(&flac_dec_cfg);
            break;
        }

        // WAV 解码器
        case AUDIO_TYPE_WAV: {
            ESP_LOGI(TAG, "[2.3] Create wav decoder");
            wav_decoder_cfg_t wav_dec_cfg = DEFAULT_WAV_DECODER_CONFIG();
            decoder_handle = wav_decoder_init(&wav_dec_cfg);
            break;
        }

        // AAC / M4A / TS / MP4 解码器
        case AUDIO_TYPE_AAC: {
            ESP_LOGI(TAG, "[2.3] Create aac decoder");
            aac_decoder_cfg_t aac_dec_cfg = DEFAULT_AAC_DECODER_CONFIG();
            decoder_handle = aac_decoder_init(&aac_dec_cfg);
            break;
        }

        // 不支持的格式
        default:
            ESP_LOGE(TAG, "[2.3] Unsupported audio type: %d", audio_type);
            decoder_handle = NULL;
            break;
    }

    return decoder_handle;
}

//看当前网址后缀是什么,根据后缀决定保存文件格式以及解码格式
static audio_type_t get_audio_type_by_index(uint8_t index)
{
    // 越界保护
    if (index >= 5) {
        return AUDIO_TYPE_UNKNOWN;
    }

    // 获取当前 URL
    const char *url = HLS_URL_NAME[index].hls_url;

    // 查找最后一个 . 符号（取后缀）
    const char *dot = strrchr(url, '.');
    if (dot == NULL) {
        return AUDIO_TYPE_UNKNOWN;
    }

    // 判断后缀
    if (strcasecmp(dot, ".m3u8") == 0 ||
        strcasecmp(dot, ".aac")  == 0 ||
        strcasecmp(dot, ".m4a")  == 0 ||
        strcasecmp(dot, ".ts")   == 0 ||
        strcasecmp(dot, ".mp4")  == 0)
    {
        // HLS 流内部一般是 AAC/TS 格式
        return AUDIO_TYPE_AAC;
    }
    else if (strcasecmp(dot, ".mp3") == 0) {
        return AUDIO_TYPE_MP3;
    }
    else if (strcasecmp(dot, ".amr") == 0) {
        return AUDIO_TYPE_AMR;
    }
    else if (strcasecmp(dot, ".opus") == 0) {
        return AUDIO_TYPE_OPUS;
    }
    else if (strcasecmp(dot, ".ogg") == 0) {
        return AUDIO_TYPE_OGG;
    }
    else if (strcasecmp(dot, ".flac") == 0) {
        return AUDIO_TYPE_FLAC;
    }
    else if (strcasecmp(dot, ".wav") == 0) {
        return AUDIO_TYPE_WAV;
    }
    else {
        return AUDIO_TYPE_UNKNOWN;
    }
}

//注意：**********看当前SD卡文件后缀是什么 0看当前播放的SD卡音乐文件； 1看当前播放的录制文件
static audio_type_t get_audio_type_auto(int type)
{
    uint8_t index;
    const char *filename;
    int file_count;

    // ================================
    // 自动选择：索引 + 数组 + 数量
    // ================================
    if (type == 0) {
        index = current_file_idx;          // 自动用全局变量
        filename = music_file_names[index];
        file_count = music_file_count;
    } else {
        index = living_recoder_file_idx;   // 自动用全局变量
        filename = living_recoder_file_names[index];
        file_count = living_recoder_file_count;
    }

    // 越界检查
    if (index < 0 || index >= file_count) {
        ESP_LOGE(TAG, "文件索引非法：%d", index);
        return AUDIO_TYPE_UNKNOWN;
    }

    // 获取后缀
    const char *dot = strrchr(filename, '.');
    if (dot == NULL) {
        return AUDIO_TYPE_UNKNOWN;
    }

    // 格式判断
    if (strcasecmp(dot, ".mp3") == 0) return AUDIO_TYPE_MP3;
    else if (strcasecmp(dot, ".aac") == 0 || strcasecmp(dot, ".m4a") == 0 ||
             strcasecmp(dot, ".ts") == 0 || strcasecmp(dot, ".mp4") == 0) return AUDIO_TYPE_AAC;
    else if (strcasecmp(dot, ".amr") == 0) return AUDIO_TYPE_AMR;
    else if (strcasecmp(dot, ".opus") == 0) return AUDIO_TYPE_OPUS;
    else if (strcasecmp(dot, ".ogg") == 0) return AUDIO_TYPE_OGG;
    else if (strcasecmp(dot, ".flac") == 0) return AUDIO_TYPE_FLAC;
    else if (strcasecmp(dot, ".wav") == 0) return AUDIO_TYPE_WAV;

    return AUDIO_TYPE_UNKNOWN;
}

//三个URI设置函数
// 1、实时 HTTP URI
static void set_living_http_uri(audio_element_handle_t http_el, uint8_t index)
{
    // 防止越界
    if (index >= 5) {
        ESP_LOGE(TAG, "HLS index out of range: %d", index);
        return;
    }

    ESP_LOGW(TAG, "[1.6] Start living_stream, current URL: %s", HLS_URL_NAME[index].hls_url);
    audio_element_set_uri(http_el, HLS_URL_NAME[index].hls_url);
}

// 2、保存到SD卡的录音文件URI（新版：带中文时间）
static void set_sd_record_uri(audio_element_handle_t fatfs_writer, uint8_t index, audio_type_t type)
{
    if (index >= MAX_HLS_URL_NUM) {
        ESP_LOGE(TAG, "SD record index out of range: %d", index);
        return;
    }

    // 根据音频类型选择后缀
    char file_ext[16] = ".aac";
    switch (type) {
        case AUDIO_TYPE_MP3:  strcpy(file_ext, ".mp3");  break;
        case AUDIO_TYPE_AMR:  strcpy(file_ext, ".amr");  break;
        case AUDIO_TYPE_OPUS: strcpy(file_ext, ".opus"); break;
        case AUDIO_TYPE_OGG:  strcpy(file_ext, ".ogg");  break;
        case AUDIO_TYPE_FLAC: strcpy(file_ext, ".flac"); break;
        case AUDIO_TYPE_WAV:  strcpy(file_ext, ".wav");  break;
        default:              strcpy(file_ext, ".aac");  break;
    }

    // 获取当前系统时间
    time_t now;
    struct tm timeinfo;
    time(&now);
    localtime_r(&now, &timeinfo);

    // 拼接文件名：节目名 + 中文时间
    char file_name[128];
    snprintf(file_name, sizeof(file_name),
             "/sdcard/living_recoder/%s%02d月%02d日%02d时%02d分%02d秒%s",
             HLS_URL_NAME[index].program_name,  // 电台名
             timeinfo.tm_mon + 1,               // 月
             timeinfo.tm_mday,                  // 日
             timeinfo.tm_hour,                  // 时
             timeinfo.tm_min,                   // 分
             timeinfo.tm_sec,                   // 秒
             file_ext);                         // 后缀

    ESP_LOGI(TAG, "[SD REC] 保存文件: %s", file_name);
    audio_element_set_uri(fatfs_writer, file_name);
}

// 3、从SD卡读取音乐文件URI（索引被封在里面了）  0使用 current_file_idx; 1使用 living_recoder_file_idx
//注意：**********
esp_err_t set_sd_play_uri_auto(audio_element_handle_t fatfs_read, int type)
{
    char file_path[128];
    const char *folder;
    char (*file_names)[64];
    uint8_t index;

    // ================================
    // 自动选择：索引 + 路径 + 文件名数组
    // ================================
    if (type == 0) {
        folder = "/sdcard/Music";
        file_names = music_file_names;
        index = current_file_idx;       // 自动用这个全局变量
    } else {
        folder = "/sdcard/living_recoder";
        file_names = living_recoder_file_names;
        index = living_recoder_file_idx; // 自动用这个全局变量
    }

    // 拼接路径
    snprintf(file_path, sizeof(file_path), "%s/%s", folder, file_names[index]);

    // 设置URI
    esp_err_t ret = audio_element_set_uri(fatfs_read, file_path);
    ESP_LOGI(TAG, "✅ SD播放路径: %s", file_path);

    return ret;
}

//创建管道  living_aac_I2s  和  living_file_sd  和  pipeline_from_sd
void living_aac_I2s___living_file_sd___pipeline_from_sd_start(esp_periph_set_handle_t set)
{
    int sample_rate = 0;

    esp_log_level_set("*", ESP_LOG_INFO);
    esp_log_level_set(TAG, ESP_LOG_DEBUG);

    ESP_LOGI(TAG, "[1.0] Create audio pipeline for living radio");
    audio_pipeline_cfg_t pipeline_cfg = DEFAULT_AUDIO_PIPELINE_CONFIG();
    pipe_living_I2s = audio_pipeline_init(&pipeline_cfg);

    //1、http元素  设置URI
    http_stream_reader = http_element_init();
    set_living_http_uri(http_stream_reader,  HLS_list_index);
    //2、解码元素  读取当前网址的后缀，选择对应解码器
    audio_type_t current_audio_type = get_audio_type_by_index(HLS_list_index);
    living_decoder_element = decoder_element_init(current_audio_type);
    //3、I2S元素
    i2s_stream_writer = I2S_element_init();

    ESP_LOGI(TAG, "[1.4] Register all elements to audio pipeline");
    audio_pipeline_register(pipe_living_I2s, http_stream_reader,            "http");
    audio_pipeline_register(pipe_living_I2s, living_decoder_element,        "decoder");
    audio_pipeline_register(pipe_living_I2s, i2s_stream_writer,             "i2s");

    ESP_LOGI(TAG, "[1.5] Link it together http_stream-->decoder-->i2s_stream-->[codec_chip]");
    const char *link_tag[3] = {"http", "decoder", "i2s"};
    audio_pipeline_link(pipe_living_I2s, &link_tag[0], 3);
/************************************************************************************* */
    //挂载SD卡
    audio_board_sdcard_init(set, SD_MODE_SPI);

    //新建保存到SD卡的管道
    pipe_http_sd = audio_pipeline_init(&pipeline_cfg);
    mem_assert(pipe_http_sd);

    //创建并行元素  设置从哪来到哪去
    el_raw_reader = raw_element_init();

    //创建文件保存元素  读取当前网址的后缀，选择对应的保存格式与保存名称
    hls_fatfs_stream_writer_to_sd= file_element_write_init();
    audio_type_t current_audio_type_2 = get_audio_type_by_index(HLS_list_index);
    set_sd_record_uri(hls_fatfs_stream_writer_to_sd, HLS_list_index, current_audio_type_2);

    audio_pipeline_register(pipe_http_sd, el_raw_reader, "http_raw");
    audio_pipeline_register(pipe_http_sd, hls_fatfs_stream_writer_to_sd, "http_sd_file");
    const char *link_amr[2] = {"http_raw", "http_sd_file"};
    audio_pipeline_link(pipe_http_sd, &link_amr[0], 2);

    ringbuf_handle_t rb = audio_element_get_output_ringbuf(el_raw_reader);
    audio_element_set_multi_output_ringbuf(http_stream_reader, rb, 0);
/************************************************************************************* */
    scan_audio_folder(&music_file_count, 0);  //因为需要改变music_file_count的值因此不再封装为1个
    scan_audio_folder(&living_recoder_file_count, 1);//需要改变music_file_count的值

    //新建从SD卡播放管道
    ESP_LOGI(TAG, "[*] Create audio pipeline for play from SD");
    pipeline_from_sd = audio_pipeline_init(&pipeline_cfg);
    mem_assert(pipeline_from_sd);

    //1、创建文件读取元素
    fatfs_stream_reader = file_element_read_init();
    //设置文件读取URI，读取文件后缀创建解码器
    set_sd_play_uri_auto(fatfs_stream_reader, music_or_livingrecoder);

    //2、创建解码器，读取后缀
    music_decoder = decoder_element_init(get_audio_type_auto(music_or_livingrecoder));
   
    //3、I2S
    i2s_stream_writer_from_sd = I2S_element_init();

    ESP_LOGI(TAG, "[*] Register all elements to audio pipeline");
    audio_pipeline_register(pipeline_from_sd, fatfs_stream_reader, "file");
    audio_pipeline_register(pipeline_from_sd, music_decoder, "dec");
    audio_pipeline_register(pipeline_from_sd, i2s_stream_writer_from_sd, "i2s");

    ESP_LOGI(TAG, "[*] Link it together [sdcard]-->fatfs_stream-->music_decoder-->i2s_stream-->[codec_chip]");
    const char *link_living[3] = {"file", "dec", "i2s"};
    audio_pipeline_link(pipeline_from_sd, &link_living[0], 3);

    ESP_LOGI(TAG, "[ 4 ] Start audio_pipeline");
    //audio_pipeline_run(pipe_living_I2s);
    //audio_pipeline_run(pipe_http_sd);
    audio_pipeline_run(pipeline_from_sd);

    g_i2s_updater_running = true;
    xTaskCreate(i2s_auto_update_task, "i2s_updater", 4096, NULL, 5, &g_i2s_updater_task);
}

void pipe_living_I2s_end()
{
    song_info_printed = false;  
    ESP_LOGI(TAG, "[ * ] Stop the pipe pipeline_from_sd , Stop play from SD ");
    audio_pipeline_stop(pipe_living_I2s);
    audio_pipeline_wait_for_stop(pipe_living_I2s);

    vTaskDelay(pdMS_TO_TICKS(150));

    audio_pipeline_terminate(pipe_living_I2s);
    audio_pipeline_reset_ringbuffer(pipe_living_I2s);
    audio_pipeline_reset_elements(pipe_living_I2s);

    audio_pipeline_breakup_elements(pipe_living_I2s, living_decoder_element);
    audio_pipeline_unregister(pipe_living_I2s, living_decoder_element);
    audio_element_deinit(living_decoder_element);

    vTaskDelay(pdMS_TO_TICKS(150));
}
void pipe_living_I2s_restart(uint8_t HLS_list_index)
{
    song_info_printed = false;  
    ESP_LOGI("Living index", "现在电台 [%d]: %s", HLS_list_index, HLS_URL_NAME[HLS_list_index].program_name);
    //1、重新设置URI
    set_living_http_uri(http_stream_reader, HLS_list_index);

    //2、重新设置解码器
    living_decoder_element = decoder_element_init(get_audio_type_by_index(HLS_list_index));

    audio_pipeline_register(pipe_living_I2s, http_stream_reader,            "http");
    audio_pipeline_register(pipe_living_I2s, living_decoder_element,        "decoder");
    audio_pipeline_register(pipe_living_I2s, i2s_stream_writer,             "i2s");
    audio_pipeline_relink(pipe_living_I2s, (const char *[]) {"http", "decoder", "i2s"}, 3);

    audio_element_reset_state(http_stream_reader);
    audio_pipeline_run(pipe_living_I2s);
}

void pipe_http_sd_end()
{
    ESP_LOGI(TAG, "[ * ] Stop the pipe pipeline_from_sd , Stop play from SD ");
    audio_pipeline_stop(pipe_http_sd);
    audio_pipeline_wait_for_stop(pipe_http_sd);

    vTaskDelay(pdMS_TO_TICKS(150));

    audio_pipeline_terminate(pipe_http_sd);
    audio_pipeline_reset_ringbuffer(pipe_http_sd);
    audio_pipeline_reset_elements(pipe_http_sd);
 
}
void pipe_http_sd_restart(uint8_t HLS_list_index)
{
    set_sd_record_uri(hls_fatfs_stream_writer_to_sd, HLS_list_index, get_audio_type_by_index(HLS_list_index));
    audio_pipeline_run(pipe_http_sd);
}

void pipeline_from_sd_end()
{
    song_info_printed = false;  
    ESP_LOGI(TAG, "[ * ] Stop the pipe pipeline_from_sd , Stop play from SD ");
    audio_pipeline_stop(pipeline_from_sd);
    audio_pipeline_wait_for_stop(pipeline_from_sd);

    audio_pipeline_terminate(pipeline_from_sd);
    audio_pipeline_reset_ringbuffer(pipeline_from_sd);
    audio_pipeline_reset_elements(pipeline_from_sd);

    audio_pipeline_breakup_elements(pipeline_from_sd, music_decoder);
    audio_pipeline_unregister(pipeline_from_sd, music_decoder);
    audio_element_deinit(music_decoder);
}
void pipeline_from_sd_restart(bool type)//0代表切换音乐  1代表切换录制的电台
{
    song_info_printed = false;  
    //1、重新设置URI
    set_sd_play_uri_auto(fatfs_stream_reader, type);

    //2、创建解码器，读取后缀
    music_decoder = decoder_element_init(get_audio_type_auto(type));

    audio_pipeline_register(pipeline_from_sd, fatfs_stream_reader, "file");
    audio_pipeline_register(pipeline_from_sd, music_decoder, "dec");
    audio_pipeline_register(pipeline_from_sd, i2s_stream_writer_from_sd, "i2s");
    audio_pipeline_relink(pipeline_from_sd, (const char *[]) {"file", "dec", "i2s"}, 3);

    audio_element_reset_state(fatfs_stream_reader);
    audio_pipeline_run(pipeline_from_sd);
}






