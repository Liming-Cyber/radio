/* Hello World Example

   This example code is in the Public Domain (or CC0 licensed, at your option.)

   Unless required by applicable law or agreed to in writing, this
   software is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR
   CONDITIONS OF ANY KIND, either express or implied.
*/
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"
#include "esp_spi_flash.h"
#include "nvs_flash.h"
#include "esp_wifi.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_peripherals.h"

#include "web_redio_ui/i2c_oled_example_main.h"
#include "button/board_button.h"
#include "http_file_sd_I2s/http_file_sd_I2s.h"
#include "time/get_time.h"

#include <time.h>
#include <sys/time.h>

static const char *TAG = "main";

esp_periph_set_handle_t esp_periph__init()
{
    esp_periph_config_t periph_cfg = DEFAULT_ESP_PERIPH_SET_CONFIG();
    esp_periph_set_handle_t set = esp_periph_set_init(&periph_cfg);
    return set;
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
#if (ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(4, 1, 0))
    ESP_ERROR_CHECK(esp_netif_init());
#else
    tcpip_adapter_init();
#endif

    esp_periph_set_handle_t set = esp_periph__init();

    wifi_connect(set);
    
    obtain_time();
    char time_buf[50];
    get_current_time(time_buf, 50);
    printf("当前时间：%s\n", time_buf);

    living_aac_I2s___living_file_sd___pipeline_from_sd_start(set);

    /* 独立按键初始化 */
    board_button_init();
    display();
}
