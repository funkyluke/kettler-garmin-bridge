#include "nvs_flash.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "config.h"
#include "sensors.h"
#include "hr_out.h"
#include "hr_uart.h"
#include "ble.h"
#include "web.h"
#include "logbuf.h"
#include "hr_out.h"
#include "esp_timer.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "main";

static volatile bool s_standby;

#if CONFIG_KB_STANDBY_S > 0
/* Standby: nach KB_STANDBY_S ohne Kurbelimpuls WLAN + Bluetooth aus, beim naechsten Tritt wieder an.
 * Nicht waehrend HF-Test, Firmware-Update oder solange jemand im Bridge-WLAN haengt. */
static void standby_task(void *arg)
{
    const int64_t timeout_us = (int64_t)CONFIG_KB_STANDBY_S * 1000000;
    int64_t active_since = esp_timer_get_time();
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        int64_t now = esp_timer_get_time();
        int64_t pedal = sensors_last_pedal_us();
        if (!s_standby) {
            int64_t last = pedal > active_since ? pedal : active_since;
            if (now - last > timeout_us && hr_out_get_test() == 0 && !web_busy()) {
                ESP_LOGI(TAG, "%d s kein Trittsignal -> Standby", CONFIG_KB_STANDBY_S);
                s_standby = true;
                ble_set_standby(true);
#if CONFIG_KB_HR_SOURCE_UART
                hr_uart_set_standby(true);
#endif
                web_wifi_standby(true);
            }
        } else if (pedal > active_since && now - pedal < 2000000) {
            ESP_LOGI(TAG, "Trittsignal -> aufwachen");
            s_standby = false;
            active_since = now;
            web_wifi_standby(false);
            ble_set_standby(false);
#if CONFIG_KB_HR_SOURCE_UART
            hr_uart_set_standby(false);
#endif
        }
    }
}
#endif

#if CONFIG_KB_GPIO_LED >= 0
static void led_set(bool on)
{
    gpio_set_level(CONFIG_KB_GPIO_LED, CONFIG_KB_LED_ACTIVE_LOW ? !on : on);
}

/* Status-LED:
 *   kurzes Blitzen alle 2 s   = wartet (Uhr nicht verbunden)
 *   1 Hz Blinken              = nur HF-Quelle verbunden
 *   Dauerlicht                = Uhr als Sensor verbunden
 *   Dauerlicht, kurz aus/2 s  = Sensor + HF verbunden */
static void led_task(void *arg)
{
    gpio_reset_pin(CONFIG_KB_GPIO_LED);
    gpio_set_direction(CONFIG_KB_GPIO_LED, GPIO_MODE_OUTPUT);
    for (;;) {
        if (s_standby) {   /* Standby: LED aus */
            led_set(false);
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        bool sensor = ble_sensor_connected();
        bool hr = ble_hr_connected();
        if (sensor) {
            led_set(true);
            vTaskDelay(pdMS_TO_TICKS(1900));
            if (hr) led_set(false);
            vTaskDelay(pdMS_TO_TICKS(100));
        } else if (hr) {
            led_set(true);
            vTaskDelay(pdMS_TO_TICKS(500));
            led_set(false);
            vTaskDelay(pdMS_TO_TICKS(500));
        } else {
            led_set(true);
            vTaskDelay(pdMS_TO_TICKS(50));
            led_set(false);
            vTaskDelay(pdMS_TO_TICKS(1950));
        }
    }
}
#endif

void app_main(void)
{
    logbuf_init();   /* ab hier landen alle Logs auch im WLAN-Puffer (/api/log) */
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    config_load();
    ESP_LOGI(TAG, "Konfiguration: k=%.2f, Rad %u mm, HF max %u, Stufen %s",
             g_cfg.power_k, g_cfg.wheel_mm, g_cfg.hr_out_max,
             config_levels_learned() ? "gelernt" : "linear (ungelernt)");

    ESP_ERROR_CHECK(sensors_init());
    ESP_ERROR_CHECK(hr_out_init());
#if CONFIG_KB_HR_SOURCE_UART
    ESP_ERROR_CHECK(hr_uart_init());
#endif
    ESP_ERROR_CHECK(web_init());   /* WLAN zuerst, dann BLE (Koexistenz) */
    ESP_ERROR_CHECK(ble_init());
#if CONFIG_KB_GPIO_LED >= 0
    xTaskCreate(led_task, "led", 2048, NULL, 2, NULL);
#endif

    /* Neues OTA-Image als gut markieren, sobald alles laeuft */
#if CONFIG_KB_STANDBY_S > 0
    xTaskCreate(standby_task, "standby", 3072, NULL, 3, NULL);
#endif
    esp_ota_mark_app_valid_cancel_rollback();
    ESP_LOGI(TAG, "Kettler Bridge laeuft");
}
