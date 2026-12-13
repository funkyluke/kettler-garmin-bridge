#include "nvs_flash.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "config.h"
#include "sensors.h"
#include "hr_out.h"
#include "ble.h"
#include "web.h"

static const char *TAG = "main";

void app_main(void)
{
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
    ESP_ERROR_CHECK(web_init());   /* WLAN zuerst, dann BLE (Koexistenz) */
    ESP_ERROR_CHECK(ble_init());

    /* Neues OTA-Image als gut markieren, sobald alles laeuft */
    esp_ota_mark_app_valid_cancel_rollback();
    ESP_LOGI(TAG, "Kettler Bridge laeuft");
}
