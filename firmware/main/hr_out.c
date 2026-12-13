#include "hr_out.h"

#include "config.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TAG "hr_out"
#define PULSE_MS     10      /* reicht laut Test am Kettler sicher */
#define STALE_MS     5000    /* aelter = keine Ausgabe mehr */
#define HR_MIN_BPM   30

static volatile uint8_t s_bpm;
static volatile int64_t s_last_us;

void hr_out_set_bpm(uint8_t bpm)
{
    s_bpm = bpm;
    s_last_us = esp_timer_get_time();
}

uint8_t hr_out_get_bpm(void)
{
    return s_bpm;
}

uint32_t hr_out_age_ms(void)
{
    if (s_last_us == 0) {
        return UINT32_MAX;
    }
    return (uint32_t)((esp_timer_get_time() - s_last_us) / 1000);
}

static void hr_task(void *arg)
{
    while (1) {
        uint8_t bpm = s_bpm;
        if (bpm < HR_MIN_BPM || hr_out_age_ms() > STALE_MS) {
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }
        if (bpm > g_cfg.hr_out_max) {
            bpm = g_cfg.hr_out_max;   /* Kettler steigt oberhalb ~200 bpm aus */
        }
        uint32_t interval_ms = 60000u / bpm;
        gpio_set_level(CONFIG_KB_GPIO_HR_OUT, 1);
        vTaskDelay(pdMS_TO_TICKS(PULSE_MS));
        gpio_set_level(CONFIG_KB_GPIO_HR_OUT, 0);
        vTaskDelay(pdMS_TO_TICKS(interval_ms - PULSE_MS));
    }
}

esp_err_t hr_out_init(void)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << CONFIG_KB_GPIO_HR_OUT,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&io));
    gpio_set_level(CONFIG_KB_GPIO_HR_OUT, 0);
    xTaskCreate(hr_task, "hr_out", 2048, NULL, 6, NULL);
    ESP_LOGI(TAG, "HF-Ausgang auf GPIO%d", CONFIG_KB_GPIO_HR_OUT);
    return ESP_OK;
}
