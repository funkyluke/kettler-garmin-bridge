#include "hr_uart.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hr_out.h"
#include "sdkconfig.h"

#define TAG "hr_uart"
#define HR_UART       UART_NUM_1
#define BAUD          115200
#define SILENT_US     3000000   /* so lange ohne Zeile = H2 fehlt */
#define WD_SILENT_US  10000000  /* so lange stumm -> H2 per EN neu starten */
#define WD_CONNECT_US 90000000  /* so lange "verbinde" ohne Erfolg -> neu starten */
#define H2_EN         CONFIG_KB_GPIO_H2_EN

static volatile bool s_standby;
static int64_t s_h2_start_us;        /* letzte Freigabe von EN */
static int64_t s_code_since_us;      /* seit wann der aktuelle ST-Code gilt */
static uint32_t s_h2_resets;

static char s_status[64] = "warte auf H2";
static volatile int s_code = -1;
static volatile uint32_t s_count;
static volatile int64_t s_last_line_us;

const char *hr_uart_status(void)
{
    if (s_standby) {
        return "H2 aus (Standby)";
    }
    if (s_last_line_us == 0) {
        return "H2 meldet sich nicht (Verbindung GPIO4 / Firmware pruefen)";
    }
    if (esp_timer_get_time() - s_last_line_us > SILENT_US) {
        return "H2 verstummt";
    }
    return s_status;
}

bool hr_uart_active(void)
{
    return s_code == 2 && s_last_line_us && esp_timer_get_time() - s_last_line_us < SILENT_US;
}

uint32_t hr_uart_count(void)
{
    return s_count;
}

static void handle_line(char *l)
{
    s_last_line_us = esp_timer_get_time();
    if (strncmp(l, "HR ", 3) == 0) {
        int bpm = atoi(l + 3);
        if (bpm < 0) bpm = 0;
        if (bpm > 255) bpm = 255;
        hr_out_set_bpm((uint8_t)bpm);
        if (bpm) s_count++;
    } else if (strncmp(l, "ST ", 3) == 0) {
        char *end;
        long code = strtol(l + 3, &end, 10);
        while (*end == ' ') end++;
        if (code != s_code) {
            ESP_LOGI(TAG, "H2: %s", end);
            s_code_since_us = s_last_line_us;
        }
        s_code = (int)code;
        snprintf(s_status, sizeof(s_status), "H2: %s", end);
    }
}

/* ---- EN-Steuerung des H2 (Open-Drain, der H2 hat einen eigenen Pull-up an EN) ---- */
static void h2_en(bool run)
{
#if H2_EN >= 0
    gpio_set_level(H2_EN, run ? 1 : 0);
#endif
}

static void h2_restart(const char *why)
{
#if H2_EN >= 0
    ESP_LOGW(TAG, "H2-Neustart #%lu: %s", (unsigned long)s_h2_resets + 1, why);
    h2_en(false);
    vTaskDelay(pdMS_TO_TICKS(100));
    s_last_line_us = 0;
    s_code = -1;
    s_h2_resets++;
    s_h2_start_us = esp_timer_get_time();
    h2_en(true);
#endif
}

void hr_uart_set_standby(bool standby)
{
    if (standby == s_standby) {
        return;
    }
    s_standby = standby;
#if H2_EN >= 0
    if (standby) {
        h2_en(false);
        hr_out_set_bpm(0);
        ESP_LOGI(TAG, "H2 aus (Standby)");
    } else {
        h2_restart("Standby beendet");
    }
#endif
}

static void wd_task(void *arg)
{
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (s_standby) {
            continue;
        }
        int64_t now = esp_timer_get_time();
        int64_t ref = s_last_line_us ? s_last_line_us : s_h2_start_us;
        if (now - ref > WD_SILENT_US) {
            h2_restart("meldet sich nicht");
        } else if (s_code == 1 && now - s_code_since_us > WD_CONNECT_US) {
            h2_restart("haengt beim Verbinden");
        }
    }
}

static void rx_task(void *arg)
{
    char line[80];
    size_t n = 0;
    uint8_t buf[64];
    for (;;) {
        int r = uart_read_bytes(HR_UART, buf, sizeof(buf), pdMS_TO_TICKS(500));
        for (int i = 0; i < r; i++) {
            char c = (char)buf[i];
            if (c == '\n' || c == '\r') {
                if (n) {
                    line[n] = 0;
                    handle_line(line);
                    n = 0;
                }
            } else if (n < sizeof(line) - 1 && c >= 0x20 && c < 0x7f) {
                line[n++] = c;
            } else {
                n = 0;   /* Muell oder Ueberlauf: Zeile verwerfen */
            }
        }
    }
}

esp_err_t hr_uart_init(void)
{
    uart_config_t cfg = {
        .baud_rate = BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(HR_UART, 512, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(HR_UART, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(HR_UART, UART_PIN_NO_CHANGE, CONFIG_KB_GPIO_HR_UART_RX,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    /* Pull-up = UART-Ruhepegel: ohne H2 floatet die Leitung nicht und liefert keinen Muell */
    gpio_pullup_en(CONFIG_KB_GPIO_HR_UART_RX);
    xTaskCreate(rx_task, "hr_uart", 3072, NULL, 5, NULL);
#if H2_EN >= 0
    /* H2 erst jetzt sauber starten: beim Einschalten steigen die 3,3 V langsam,
     * dann bleibt der H2 sonst ggf. haengen. */
    gpio_config_t en = {
        .pin_bit_mask = 1ULL << H2_EN,
        .mode = GPIO_MODE_OUTPUT_OD,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    h2_en(false);
    gpio_config(&en);
    h2_en(false);
    vTaskDelay(pdMS_TO_TICKS(100));
    h2_restart("Start");
    xTaskCreate(wd_task, "h2_wd", 2560, NULL, 3, NULL);
#endif
    ESP_LOGI(TAG, "HF vom H2 an GPIO%d, %d Baud", CONFIG_KB_GPIO_HR_UART_RX, BAUD);
    return ESP_OK;
}
