#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include <stdio.h>
#include <string.h>

void play_time_control(int *out_ms, const char *cmd)
{
    static int64_t last_tick = 0;
    static int accum_ms = 0;
    static uint8_t state = 0; // 0=stop 1=run 2=pause

    if (strcmp(cmd, "start") == 0) {
        last_tick = xTaskGetTickCount();
        state = 1;
    }
    else if (strcmp(cmd, "pause") == 0) {
        if (state == 1) {
            int run = (xTaskGetTickCount() - last_tick) * portTICK_PERIOD_MS;
            accum_ms += run;
            state = 2;
        }
    }
    else if (strcmp(cmd, "stop") == 0) {
        accum_ms = 0;
        state = 0;
    }

    if (state == 1) {
        int run = (xTaskGetTickCount() - last_tick) * portTICK_PERIOD_MS;
        *out_ms = accum_ms + run;
    } else {
        *out_ms = accum_ms;
    }
}