#include "config.h"

#include <string.h>
#include "esp_log.h"
#include "nvs.h"

#define TAG "config"
#define CFG_NS "kb"
#define CFG_KEY "cfg"
#define CFG_VERSION 2   /* 2: absolute mV statt Verhaeltnis */

kb_config_t g_cfg;

void config_set_defaults(kb_config_t *c)
{
    memset(c, 0, sizeof(*c));
    c->version = CFG_VERSION;
    for (int i = 0; i < KB_NUM_LEVELS; i++) {
        c->level_mv[i] = -1.0f;
    }
    c->power_k = 0.50f;
    c->kmh_per_rpm = 9.5f / 60.0f;
    c->wheel_mm = 2096;
    c->hr_out_max = 195;
    c->hr_name_prefix[0] = '\0';
}

esp_err_t config_load(void)
{
    config_set_defaults(&g_cfg);
    nvs_handle_t h;
    esp_err_t err = nvs_open(CFG_NS, NVS_READONLY, &h);
    if (err != ESP_OK) {
        ESP_LOGI(TAG, "keine gespeicherte Konfiguration, nutze Defaults");
        return ESP_OK;
    }
    kb_config_t tmp;
    size_t len = sizeof(tmp);
    err = nvs_get_blob(h, CFG_KEY, &tmp, &len);
    nvs_close(h);
    if (err == ESP_OK && len == sizeof(tmp) && tmp.version == CFG_VERSION) {
        g_cfg = tmp;
        g_cfg.hr_name_prefix[sizeof(g_cfg.hr_name_prefix) - 1] = '\0';
        ESP_LOGI(TAG, "Konfiguration geladen");
    } else {
        ESP_LOGW(TAG, "Konfiguration ungueltig (%s), nutze Defaults", esp_err_to_name(err));
    }
    return ESP_OK;
}

esp_err_t config_save(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(CFG_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_blob(h, CFG_KEY, &g_cfg, sizeof(g_cfg));
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    ESP_LOGI(TAG, "Konfiguration gespeichert: %s", esp_err_to_name(err));
    return err;
}

bool config_levels_learned(void)
{
    for (int i = 0; i < KB_NUM_LEVELS; i++) {
        if (g_cfg.level_mv[i] < 0.0f) {
            return false;
        }
    }
    return true;
}
