/*
 * Kettler HR Receiver (ESP32-H2)
 *
 * Holt die Herzfrequenz per BLE von der Uhr (Heart Rate Service 0x180D) und schickt
 * sie per UART an die Kettler-Bridge (ESP32-C3). Der C3 erzeugt daraus die Pulse fuer
 * den Kettler. Eigener Chip noetig, weil die Uhr schon als Sensor-Zentrale mit dem C3
 * verbunden ist und ein Geraetepaar nur eine BLE-Verbindung haben kann.
 *
 * UART-Protokoll (nur H2 -> C3, 115200 8N1, Zeilen mit '\n'):
 *   HR <bpm>              bei jeder HF-Messung
 *   ST <code> <text>      jede Sekunde: 0 = sucht, 1 = verbindet, 2 = HF aktiv
 */
#include <stdio.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_bt.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#define TAG "hrr"

#define UUID_SVC_HRS     0x180D
#define UUID_CHR_HR_MEAS 0x2A37
#define UUID_DSC_CCCD    0x2902

#define UART_PORT UART_NUM_1

enum { ST_SEARCH = 0, ST_CONNECTING = 1, ST_ACTIVE = 2 };

static uint8_t s_own_addr_type;
static uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_svc_end, s_val_handle;
static bool s_svc_found;
static volatile int s_state = ST_SEARCH;
static char s_peer_name[24];
static volatile uint8_t s_bpm;
static volatile int64_t s_last_hr_us;

static void start_scan(void);
static int gap_event(struct ble_gap_event *ev, void *arg);

/* ---------------- UART ---------------- */

static void uart_line(const char *line)
{
    uart_write_bytes(UART_PORT, line, strlen(line));
}

static void send_hr(uint8_t bpm)
{
    char b[16];
    snprintf(b, sizeof(b), "HR %u\n", bpm);
    uart_line(b);
}

static void status_task(void *arg)
{
    const char *txt[] = { "sucht HF-Quelle", "verbinde", "HF aktiv" };
    for (;;) {
        char b[64];
        int st = s_state;
        if (st == ST_ACTIVE && s_peer_name[0]) {
            snprintf(b, sizeof(b), "ST %d %s: %s\n", st, txt[st], s_peer_name);
        } else {
            snprintf(b, sizeof(b), "ST %d %s\n", st, txt[st]);
        }
        uart_line(b);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

/* ---------------- LED ---------------- */

#if CONFIG_HRR_LED_GPIO >= 0
#ifdef CONFIG_HRR_LED_ACTIVE_LOW
#define LED_LEVEL(on) (!(on))
#else
#define LED_LEVEL(on) (on)
#endif
static void led(bool on)
{
    gpio_set_level(CONFIG_HRR_LED_GPIO, LED_LEVEL(on));
}

/* Suchen: kurzes Blitzen alle 2 s; HF aktiv: Blitz bei jedem Herzschlag-Update */
static void led_task(void *arg)
{
    gpio_reset_pin(CONFIG_HRR_LED_GPIO);
    gpio_set_direction(CONFIG_HRR_LED_GPIO, GPIO_MODE_OUTPUT);
    int64_t last_seen = 0;
    for (;;) {
        if (s_state == ST_ACTIVE) {
            if (s_last_hr_us != last_seen) {
                last_seen = s_last_hr_us;
                led(true);
                vTaskDelay(pdMS_TO_TICKS(40));
                led(false);
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        } else {
            led(true);
            vTaskDelay(pdMS_TO_TICKS(s_state == ST_CONNECTING ? 200 : 40));
            led(false);
            vTaskDelay(pdMS_TO_TICKS(s_state == ST_CONNECTING ? 200 : 1960));
        }
    }
}
#endif

/* ---------------- BLE Central ---------------- */

static void parse_hr(struct os_mbuf *om)
{
    uint8_t buf[4] = { 0 };
    uint16_t len = OS_MBUF_PKTLEN(om);
    if (len < 2) {
        return;
    }
    os_mbuf_copydata(om, 0, len < sizeof(buf) ? len : sizeof(buf), buf);
    uint16_t bpm = ((buf[0] & 0x01) && len >= 3) ? (buf[1] | (buf[2] << 8)) : buf[1];
    s_bpm = bpm > 255 ? 255 : bpm;
    s_last_hr_us = esp_timer_get_time();
    send_hr(s_bpm);
}

static int cccd_written(uint16_t conn, const struct ble_gatt_error *err, struct ble_gatt_attr *attr, void *arg)
{
    if (err->status == 0) {
        s_state = ST_ACTIVE;
        ESP_LOGI(TAG, "HF aktiv (%s)", s_peer_name);
    } else {
        ESP_LOGW(TAG, "HF-Abo abgelehnt: %d", err->status);
        ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
    }
    return 0;
}

static int dsc_disc(uint16_t conn, const struct ble_gatt_error *err, uint16_t chr_val_handle,
                    const struct ble_gatt_dsc *dsc, void *arg)
{
    if (err->status == 0 && ble_uuid_u16(&dsc->uuid.u) == UUID_DSC_CCCD) {
        static const uint8_t enable[2] = { 0x01, 0x00 };
        ble_gattc_write_flat(conn, dsc->handle, enable, sizeof(enable), cccd_written, NULL);
        return BLE_HS_EDONE;
    }
    return 0;
}

static int chr_disc(uint16_t conn, const struct ble_gatt_error *err, const struct ble_gatt_chr *chr, void *arg)
{
    if (err->status == 0 && ble_uuid_u16(&chr->uuid.u) == UUID_CHR_HR_MEAS) {
        s_val_handle = chr->val_handle;
    } else if (err->status == BLE_HS_EDONE) {
        if (s_val_handle) {
            ble_gattc_disc_all_dscs(conn, s_val_handle, s_svc_end, dsc_disc, NULL);
        } else {
            ESP_LOGW(TAG, "keine HR-Measurement-Characteristic");
            ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
        }
    }
    return 0;
}

static int svc_disc(uint16_t conn, const struct ble_gatt_error *err, const struct ble_gatt_svc *svc, void *arg)
{
    if (err->status == 0) {
        s_svc_found = true;
        s_svc_end = svc->end_handle;
        s_val_handle = 0;
        ble_gattc_disc_all_chrs(conn, svc->start_handle, svc->end_handle, chr_disc, NULL);
        return BLE_HS_EDONE;
    }
    if (err->status == BLE_HS_EDONE && !s_svc_found) {
        ESP_LOGW(TAG, "Quelle ohne HR-Service");
        ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
    }
    return 0;
}

static bool adv_matches(const struct ble_hs_adv_fields *f)
{
    bool hrs = false;
    for (int i = 0; i < f->num_uuids16; i++) {
        if (ble_uuid_u16(&f->uuids16[i].u) == UUID_SVC_HRS) {
            hrs = true;
        }
    }
    if (!hrs) {
        return false;
    }
    size_t plen = strlen(CONFIG_HRR_NAME_PREFIX);
    return plen == 0 || (f->name && f->name_len >= plen && memcmp(f->name, CONFIG_HRR_NAME_PREFIX, plen) == 0);
}

static int gap_event(struct ble_gap_event *ev, void *arg)
{
    switch (ev->type) {
    case BLE_GAP_EVENT_DISC: {
        struct ble_hs_adv_fields f;
        if (ble_hs_adv_parse_fields(&f, ev->disc.data, ev->disc.length_data) != 0 || !adv_matches(&f)) {
            return 0;
        }
        /* Nur auf verbindbares Advertising reagieren (nicht Scan-Response / nicht verbindbar) */
        if (ev->disc.event_type != BLE_HCI_ADV_RPT_EVTYPE_ADV_IND &&
            ev->disc.event_type != BLE_HCI_ADV_RPT_EVTYPE_DIR_IND) {
            static int64_t last_log;
            if (esp_timer_get_time() - last_log > 5000000) {
                last_log = esp_timer_get_time();
                ESP_LOGI(TAG, "HF-Quelle sichtbar, aber Paket-Typ %d (nicht verbindbar), warte", ev->disc.event_type);
            }
            return 0;
        }
        s_peer_name[0] = 0;
        if (f.name && f.name_len) {
            size_t n = f.name_len < sizeof(s_peer_name) - 1 ? f.name_len : sizeof(s_peer_name) - 1;
            memcpy(s_peer_name, f.name, n);
            s_peer_name[n] = 0;
        }
        ble_gap_disc_cancel();
        s_state = ST_CONNECTING;
        const uint8_t *a = ev->disc.addr.val;
        ESP_LOGI(TAG, "HF-Quelle gefunden (%s, %02x:%02x:%02x:%02x:%02x:%02x Typ %d, RSSI %d), verbinde",
                 s_peer_name, a[5], a[4], a[3], a[2], a[1], a[0], ev->disc.addr.type, ev->disc.rssi);
        /* Explizite Parameter: 30-50 ms Intervall, 4 s Supervision, Scan 100 % waehrend des Aufbaus */
        struct ble_gap_conn_params cp = {
            .scan_itvl = 0x0010, .scan_window = 0x0010,
            .itvl_min = 24, .itvl_max = 40, .latency = 0,
            .supervision_timeout = 400,
            .min_ce_len = 0, .max_ce_len = 0,
        };
        vTaskDelay(pdMS_TO_TICKS(50));   /* Scan sauber beenden lassen */
        int rc = ble_gap_connect(s_own_addr_type, &ev->disc.addr, 15000, &cp, gap_event, NULL);
        if (rc) {
            ESP_LOGW(TAG, "connect: %d", rc);
            s_state = ST_SEARCH;
            vTaskDelay(pdMS_TO_TICKS(2000));
            start_scan();
        }
        return 0;
    }
    case BLE_GAP_EVENT_DISC_COMPLETE:
        if (s_conn == BLE_HS_CONN_HANDLE_NONE && s_state == ST_SEARCH) {
            start_scan();
        }
        return 0;
    case BLE_GAP_EVENT_CONNECT:
        if (ev->connect.status == 0) {
            s_conn = ev->connect.conn_handle;
            s_svc_found = false;
            ESP_LOGI(TAG, "verbunden, suche HR-Service");
            ble_gattc_disc_svc_by_uuid(s_conn, BLE_UUID16_DECLARE(UUID_SVC_HRS), svc_disc, NULL);
        } else {
            ESP_LOGW(TAG, "Verbindung fehlgeschlagen: %d%s", ev->connect.status,
                     ev->connect.status == BLE_HS_ETIMEOUT ? " (Uhr hat nicht geantwortet)" :
                     ev->connect.status == BLE_HS_HCI_ERR(0x3E) ? " (Verbindung nicht zustande gekommen)" : "");
            s_state = ST_SEARCH;
            start_scan();
        }
        return 0;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "getrennt (0x%x)", ev->disconnect.reason);
        s_conn = BLE_HS_CONN_HANDLE_NONE;
        s_state = ST_SEARCH;
        send_hr(0);
        start_scan();
        return 0;
    case BLE_GAP_EVENT_NOTIFY_RX:
        if (ev->notify_rx.conn_handle == s_conn && ev->notify_rx.attr_handle == s_val_handle) {
            parse_hr(ev->notify_rx.om);
        }
        return 0;
    default:
        return 0;
    }
}

static void start_scan(void)
{
    if (ble_gap_disc_active()) {
        return;
    }
    struct ble_gap_disc_params p = { 0 };
    p.passive = 0;              /* aktiv: Name aus der Scan-Response */
    p.filter_duplicates = 1;
    p.itvl = 0x50;              /* 50 ms, H2 hat kein WLAN, Duty darf hoch sein */
    p.window = 0x30;            /* 30 ms */
    int rc = ble_gap_disc(s_own_addr_type, 30000, &p, gap_event, NULL);
    if (rc && rc != BLE_HS_EALREADY) {
        ESP_LOGE(TAG, "scan: %d", rc);
    }
}

static void on_sync(void)
{
    /* SuperMini-Antenne ist klein: Sendeleistung hoch (Default ist niedriger) */
    esp_err_t te = esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_DEFAULT, ESP_PWR_LVL_P9);
    ESP_LOGI(TAG, "TX-Leistung +9 dBm: %s", esp_err_to_name(te));
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &s_own_addr_type);
    start_scan();
}

static void host_task(void *param)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }

    uart_config_t uc = {
        .baud_rate = CONFIG_HRR_UART_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(UART_PORT, 256, 512, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(UART_PORT, &uc));
    ESP_ERROR_CHECK(uart_set_pin(UART_PORT, CONFIG_HRR_UART_TX_GPIO, UART_PIN_NO_CHANGE,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

    ESP_ERROR_CHECK(nimble_port_init());
    ble_hs_cfg.sync_cb = on_sync;
    nimble_port_freertos_init(host_task);

    xTaskCreate(status_task, "status", 2560, NULL, 4, NULL);
#if CONFIG_HRR_LED_GPIO >= 0
    xTaskCreate(led_task, "led", 2048, NULL, 2, NULL);
#endif
    ESP_LOGI(TAG, "HR-Receiver laeuft, UART-TX GPIO%d @ %d", CONFIG_HRR_UART_TX_GPIO, CONFIG_HRR_UART_BAUD);
}
