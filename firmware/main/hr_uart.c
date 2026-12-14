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

static char s_status[64] = "warte auf H2";
static volatile int s_code = -1;
static volatile uint32_t s_count;
static volatile int64_t s_last_line_us;

const char *hr_uart_status(void)
{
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
        }
        s_code = (int)code;
        snprintf(s_status, sizeof(s_status), "H2: %s", end);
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
    ESP_LOGI(TAG, "HF vom H2 an GPIO%d, %d Baud", CONFIG_KB_GPIO_HR_UART_RX, BAUD);
    return ESP_OK;
}
