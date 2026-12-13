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
#define TEST_MAX_BPM 240
#define TEST_TIMEOUT_US (30LL * 60 * 1000000)

static volatile uint8_t s_bpm;
static volatile int64_t s_last_us;
static volatile uint8_t s_test_bpm;
static volatile int64_t s_test_start_us;

void hr_out_set_test(uint8_t bpm)
{
    if (bpm > TEST_MAX_BPM) bpm = TEST_MAX_BPM;
    if (bpm && bpm < HR_MIN_BPM) bpm = HR_MIN_BPM;
    s_test_start_us = esp_timer_get_time();
    s_test_bpm = bpm;
    if (bpm) {
        ESP_LOGI(TAG, "HF-Test: %u bpm", bpm);
    } else {
        ESP_LOGI(TAG, "HF-Test aus");
    }
}

uint8_t hr_out_get_test(void)
{
    if (s_test_bpm && esp_timer_get_time() - s_test_start_us > TEST_TIMEOUT_US) {
        s_test_bpm = 0;
        ESP_LOGI(TAG, "HF-Test nach 30 min beendet");
    }
    return s_test_bpm;
}

uint8_t hr_out_effective_bpm(void)
{
    uint8_t t = hr_out_get_test();
    if (t) return t;
    uint8_t bpm = s_bpm;
    if (bpm < HR_MIN_BPM || hr_out_age_ms() > STALE_MS) return 0;
    return bpm > g_cfg.hr_out_max ? g_cfg.hr_out_max : bpm;
}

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
        /* Test hat Vorrang; sonst HF der Uhr, begrenzt auf hr_out_max (Kettler steigt ~200 aus) */
        uint8_t bpm = hr_out_effective_bpm();
        if (bpm == 0) {
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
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
