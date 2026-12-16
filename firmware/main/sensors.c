#include "sensors.h"

#include <math.h>
#include <string.h>
#include "config.h"
#include "driver/gpio.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TAG "sensors"

#define REED_MIN_PERIOD_US  150000   /* max. 400 U/min, alles darunter ist Prellen */
#define REED_TIMEOUT_US     3000000  /* > 3 s ohne Impuls = Stillstand */
#define SAMPLE_PERIOD_MS    100
#define WIPER_EMA_ALPHA     0.2f
#define LEVEL_HYSTERESIS    0.25f    /* Anteil des Abstands zur Nachbarstufe */

/* Fallback ohne Lernen: Lukes Messung 0,14 V (St. 1) .. 2,71 V (St. 16), linear */
#define FALLBACK_MV_L1      140.0f
#define FALLBACK_MV_L16     2710.0f

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile int64_t s_last_edge_us;
static volatile int64_t s_period_us;
static volatile uint16_t s_crank_revs;

static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_cali;
static adc_channel_t s_ch_wiper;

static sensors_snapshot_t s_snap;
static float s_wheel_frac;
static int64_t s_prev_sample_us;

static inline uint16_t to_1024(int64_t us)
{
    return (uint16_t)((us * 1024) / 1000000);
}

static void IRAM_ATTR reed_isr(void *arg)
{
    int64_t now = esp_timer_get_time();
    int64_t dt = now - s_last_edge_us;
    if (dt < REED_MIN_PERIOD_US) {
        return;
    }
    portENTER_CRITICAL_ISR(&s_mux);
    s_period_us = (s_last_edge_us > 0) ? dt : 0;
    s_last_edge_us = now;
    s_crank_revs++;
    portEXIT_CRITICAL_ISR(&s_mux);
}

static int read_mv(adc_channel_t ch)
{
    int raw = 0, mv = 0, sum = 0;
    const int n = 8;
    for (int i = 0; i < n; i++) {
        adc_oneshot_read(s_adc, ch, &raw);
        if (s_cali) {
            adc_cali_raw_to_voltage(s_cali, raw, &mv);
        } else {
            mv = raw * 3100 / 4095;
        }
        sum += mv;
    }
    /* Hinweis: der C3-ADC ist nur bis ~2,5 V spezifiziert. Darueber (Stufe 16, 2,71 V)
     * wird der Wert ungenau, bleibt aber monoton; die Lernfunktion gleicht das aus. */
    return sum / n;
}

static float level_mv_for(int level_idx)
{
    if (config_levels_learned()) {
        return g_cfg.level_mv[level_idx];
    }
    return FALLBACK_MV_L1 + (FALLBACK_MV_L16 - FALLBACK_MV_L1) * level_idx / (KB_NUM_LEVELS - 1);
}

static int classify_level(float mv, int current)
{
    int best = 1;
    float best_d = INFINITY;
    for (int i = 0; i < KB_NUM_LEVELS; i++) {
        float d = fabsf(mv - level_mv_for(i));
        if (d < best_d) {
            best_d = d;
            best = i + 1;
        }
    }
    if (current < 1 || current > KB_NUM_LEVELS || best == current) {
        return best;
    }
    /* Hysterese: nur wechseln, wenn der Wert klar naeher an der neuen Stufe liegt */
    float d_cur = fabsf(mv - level_mv_for(current - 1));
    float gap = fabsf(level_mv_for(best - 1) - level_mv_for(current - 1));
    return (d_cur - best_d > LEVEL_HYSTERESIS * gap) ? best : current;
}

static void sensors_task(void *arg)
{
    bool filt_init = false;
    while (1) {
        int64_t now = esp_timer_get_time();

        int64_t last, period;
        uint16_t revs;
        portENTER_CRITICAL(&s_mux);
        last = s_last_edge_us;
        period = s_period_us;
        revs = s_crank_revs;
        portEXIT_CRITICAL(&s_mux);

        float rpm = 0.0f;
        if (last > 0 && period > 0 && (now - last) < REED_TIMEOUT_US) {
            /* waehrend des Ausrollens nicht hoeher anzeigen als die verstrichene Zeit erlaubt */
            int64_t eff = (now - last > period) ? (now - last) : period;
            rpm = 60.0e6f / (float)eff;
        }

        int wiper = read_mv(s_ch_wiper);

        sensors_snapshot_t s = s_snap;
        if (!filt_init) {
            s.wiper_filt_mv = wiper;
            filt_init = true;
        } else {
            s.wiper_filt_mv += WIPER_EMA_ALPHA * ((float)wiper - s.wiper_filt_mv);
        }
        s.wiper_mv = wiper;
        s.level = classify_level(s.wiper_filt_mv, s.level);
        s.rpm = rpm;
        s.speed_kmh = rpm * g_cfg.kmh_per_rpm;
        s.power_w = g_cfg.power_k * rpm * (float)s.level;
        s.crank_revs = revs;
        s.crank_time = to_1024(last);

        /* virtuelles Rad: Strecke aus Kettler-Geschwindigkeit. Der Zeitpunkt der Radumdrehung
         * wird innerhalb des Abtastintervalls interpoliert, sonst schwankt die Geschwindigkeit
         * an der Uhr um bis zu +-1 Abtastperiode pro Umdrehung (~0,8 s bei 9,5 km/h). */
        int64_t dt_us = s_prev_sample_us ? (now - s_prev_sample_us) : SAMPLE_PERIOD_MS * 1000;
        s_prev_sample_us = now;
        float inc = s.speed_kmh / 3.6f * ((float)dt_us / 1.0e6f) * 1000.0f / (float)g_cfg.wheel_mm;
        if (inc > 0.0f) {
            s_wheel_frac += inc;
            if (s_wheel_frac >= 1.0f) {
                uint32_t whole = (uint32_t)s_wheel_frac;
                s.wheel_revs += whole;
                s_wheel_frac -= (float)whole;
                /* letzte ganze Umdrehung lag s_wheel_frac/inc Intervalle vor "jetzt" */
                int64_t ev = now - (int64_t)((s_wheel_frac / inc) * (float)dt_us);
                s.wheel_time = to_1024(ev);
                s.wheel_time_2048 = (uint16_t)((ev * 2048) / 1000000);
            }
        }

        portENTER_CRITICAL(&s_mux);
        s_snap = s;
        portEXIT_CRITICAL(&s_mux);

        vTaskDelay(pdMS_TO_TICKS(SAMPLE_PERIOD_MS));
    }
}

int64_t sensors_last_pedal_us(void)
{
    return s_last_edge_us;
}

void sensors_get(sensors_snapshot_t *out)
{
    portENTER_CRITICAL(&s_mux);
    *out = s_snap;
    portEXIT_CRITICAL(&s_mux);
}

float sensors_average_wiper_mv(uint32_t duration_ms)
{
    const uint32_t step = 50;
    float sum = 0.0f;
    int n = 0;
    for (uint32_t t = 0; t < duration_ms; t += step) {
        sum += (float)read_mv(s_ch_wiper);
        n++;
        vTaskDelay(pdMS_TO_TICKS(step));
    }
    return n ? sum / n : -1.0f;
}

esp_err_t sensors_init(void)
{
    memset(&s_snap, 0, sizeof(s_snap));
    s_snap.level = 1;

    adc_oneshot_unit_init_cfg_t ucfg = { .unit_id = ADC_UNIT_1 };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&ucfg, &s_adc));

    adc_unit_t unit;
    ESP_ERROR_CHECK(adc_oneshot_io_to_channel(CONFIG_KB_GPIO_WIPER, &unit, &s_ch_wiper));
    adc_oneshot_chan_cfg_t ccfg = { .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12 };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(s_adc, s_ch_wiper, &ccfg));

    adc_cali_curve_fitting_config_t cal = {
        .unit_id = ADC_UNIT_1,
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
    };
    if (adc_cali_create_scheme_curve_fitting(&cal, &s_cali) != ESP_OK) {
        ESP_LOGW(TAG, "keine ADC-Kalibrierung im eFuse, nutze lineare Naeherung");
        s_cali = NULL;
    }

    gpio_config_t io = {
        .pin_bit_mask = 1ULL << CONFIG_KB_GPIO_REED,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,   /* Kettler hat eigenen Pull-up (3,9 V) */
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_NEGEDGE,
    };
    ESP_ERROR_CHECK(gpio_config(&io));
    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    ESP_ERROR_CHECK(gpio_isr_handler_add(CONFIG_KB_GPIO_REED, reed_isr, NULL));

    xTaskCreate(sensors_task, "sensors", 4096, NULL, 5, NULL);
    ESP_LOGI(TAG, "Sensoren aktiv (Reed GPIO%d, Schleifer GPIO%d)",
             CONFIG_KB_GPIO_REED, CONFIG_KB_GPIO_WIPER);
    return ESP_OK;
}
