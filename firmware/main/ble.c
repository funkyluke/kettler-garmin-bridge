#include "ble.h"

#include <string.h>
#include "config.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "hr_out.h"
#include "hr_uart.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "sensors.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#define TAG "ble"

void ble_store_config_init(void);

/* ---- UUIDs ---- */
#define UUID_SVC_CPS        0x1818
#define UUID_SVC_CSC        0x1816
#define UUID_SVC_HRS        0x180D
#define UUID_CHR_CP_MEAS    0x2A63
#define UUID_CHR_CP_FEAT    0x2A65
#define UUID_CHR_CSC_MEAS   0x2A5B
#define UUID_CHR_CSC_FEAT   0x2A5C
#define UUID_CHR_SENS_LOC   0x2A5D
#define UUID_CHR_HR_MEAS    0x2A37
#define UUID_DSC_CCCD       0x2902

#define SENSOR_LOC_OTHER    0

static uint8_t s_own_addr_type;
static uint16_t s_cp_meas_handle;
static uint16_t s_csc_meas_handle;

/* Peripheral-Verbindungen (Uhr, ggf. App) */
#define MAX_PERIPH 2
static uint16_t s_periph_conn[MAX_PERIPH] = { BLE_HS_CONN_HANDLE_NONE, BLE_HS_CONN_HANDLE_NONE };

/* Central-Verbindung zur HF-Quelle */
static uint16_t s_hr_conn = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_hr_svc_end;
static uint16_t s_hr_val_handle;
static uint16_t s_hr_cccd_handle;
static bool s_hr_shared;          /* HF ueber die bestehende Sensor-Verbindung der Uhr */
static bool s_hr_active;          /* Notifications laufen */
static bool s_hr_svc_found;
static bool s_hr_sec_tried;
static volatile uint32_t s_hr_notifies;     /* empfangene HF-Messungen (Diagnose) */
static int64_t s_hr_active_us;              /* Zeitpunkt, ab dem Notifications abonniert sind */
static uint16_t s_shared_failed_conn = BLE_HS_CONN_HANDLE_NONE;  /* auf dieser Verbindung kam nichts */
#define SHARED_NOTIFY_TIMEOUT_US 15000000
static char s_hr_status[64] = "startet";

static portMUX_TYPE s_seen_mux = portMUX_INITIALIZER_UNLOCKED;
static ble_seen_t s_seen[BLE_SEEN_MAX];
static int s_seen_n;

static void hr_set_status(const char *msg)
{
    strlcpy(s_hr_status, msg, sizeof(s_hr_status));
    ESP_LOGI(TAG, "HF: %s", msg);
}
static void hr_try_shared(uint16_t conn);
static void hr_reset(const char *why);
static int central_gap_event(struct ble_gap_event *ev, void *arg);
static void parse_hr(struct os_mbuf *om);

static void start_advertising(void);
static void start_scan(void);
static volatile bool s_standby;

/* Reihenfolge: erst die eigene HF-Verbindung zur Uhr aufbauen, dann erst als Sensor werben.
 * Der Controller lehnt eine zweite ausgehende Verbindung zur Uhr ab (0x0B), wenn die Uhr schon
 * als Sensor-Zentrale verbunden ist. Advertising wartet daher bis HF laeuft, max. HR_FIRST_US. */
#define HR_FIRST_US       20000000
#define CONNECT_BACKOFF_US 10000000
static volatile bool s_adv_hold;
static int64_t s_adv_hold_since;
static int64_t s_last_connect_try;

static void __attribute__((unused)) adv_hold_begin(void)
{
    s_adv_hold = true;
    s_adv_hold_since = esp_timer_get_time();
}

static void adv_release(const char *why)
{
    if (!s_adv_hold) {
        return;
    }
    s_adv_hold = false;
    ESP_LOGI(TAG, "Sensor-Advertising startet (%s)", why);
    start_advertising();
}

/* ---- Zweite Identitaet fuer die HF-Verbindung ----
 * Die Uhr ist schon als Zentrale mit uns verbunden (Sensor) und schickt ueber diese Verbindung
 * keine HF. Sie liefert HF aber an jede Zentrale, die sich neu mit ihr verbindet. Deshalb baut die
 * Bridge die HF-Verbindung mit einer eigenen zufaelligen statischen Adresse auf, fuer die Uhr ein
 * zweites Geraet. NimBLE verweigert sonst jede zweite Verbindung zur selben Peer-Adresse
 * (ble_gap_connect -> BLE_HS_EDONE); diese Pruefung wird nur waehrend unseres Connect-Aufrufs
 * per Linker-Wrap (-Wl,--wrap=ble_hs_conn_find_by_addr) uebersprungen. */
struct ble_hs_conn;
struct ble_hs_conn *__real_ble_hs_conn_find_by_addr(const ble_addr_t *addr);
static volatile bool s_bypass_dup_check;
static bool s_have_rnd_addr;

struct ble_hs_conn *__wrap_ble_hs_conn_find_by_addr(const ble_addr_t *addr)
{
    if (s_bypass_dup_check) {
        return NULL;
    }
    return __real_ble_hs_conn_find_by_addr(addr);
}

/* ================= GATT-Server ================= */

static int chr_read_cb(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    uint16_t uuid = ble_uuid_u16(ctxt->chr->uuid);
    switch (uuid) {
    case UUID_CHR_CP_FEAT: {
        uint32_t feat = (1u << 2) | (1u << 3);  /* Wheel + Crank Revolution Data Supported */
        return os_mbuf_append(ctxt->om, &feat, sizeof(feat)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    case UUID_CHR_CSC_FEAT: {
        uint16_t feat = 0x0003;     /* Wheel + Crank Revolution Data */
        return os_mbuf_append(ctxt->om, &feat, sizeof(feat)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    case UUID_CHR_SENS_LOC: {
        uint8_t loc = SENSOR_LOC_OTHER;
        return os_mbuf_append(ctxt->om, &loc, sizeof(loc)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    default:
        /* Measurement-Characteristics sind notify-only */
        return BLE_ATT_ERR_READ_NOT_PERMITTED;
    }
}

static const struct ble_gatt_svc_def s_gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID16_DECLARE(UUID_SVC_CPS),
        .characteristics = (struct ble_gatt_chr_def[]) {
            { .uuid = BLE_UUID16_DECLARE(UUID_CHR_CP_MEAS), .access_cb = chr_read_cb,
              .val_handle = &s_cp_meas_handle, .flags = BLE_GATT_CHR_F_NOTIFY },
            { .uuid = BLE_UUID16_DECLARE(UUID_CHR_CP_FEAT), .access_cb = chr_read_cb,
              .flags = BLE_GATT_CHR_F_READ },
            { .uuid = BLE_UUID16_DECLARE(UUID_CHR_SENS_LOC), .access_cb = chr_read_cb,
              .flags = BLE_GATT_CHR_F_READ },
            { 0 },
        },
    },
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID16_DECLARE(UUID_SVC_CSC),
        .characteristics = (struct ble_gatt_chr_def[]) {
            { .uuid = BLE_UUID16_DECLARE(UUID_CHR_CSC_MEAS), .access_cb = chr_read_cb,
              .val_handle = &s_csc_meas_handle, .flags = BLE_GATT_CHR_F_NOTIFY },
            { .uuid = BLE_UUID16_DECLARE(UUID_CHR_CSC_FEAT), .access_cb = chr_read_cb,
              .flags = BLE_GATT_CHR_F_READ },
            { .uuid = BLE_UUID16_DECLARE(UUID_CHR_SENS_LOC), .access_cb = chr_read_cb,
              .flags = BLE_GATT_CHR_F_READ },
            { 0 },
        },
    },
    { 0 },
};

static void put_u16(uint8_t *p, uint16_t v) { p[0] = v & 0xFF; p[1] = v >> 8; }
static void put_u32(uint8_t *p, uint32_t v) { put_u16(p, v & 0xFFFF); put_u16(p + 2, v >> 16); }

static void notify_all(uint16_t handle, const uint8_t *data, size_t len)
{
    for (int i = 0; i < MAX_PERIPH; i++) {
        if (s_periph_conn[i] == BLE_HS_CONN_HANDLE_NONE) {
            continue;
        }
        struct os_mbuf *om = ble_hs_mbuf_from_flat(data, len);
        if (om) {
            ble_gatts_notify_custom(s_periph_conn[i], handle, om);
        }
    }
}

static void notify_task(void *arg)
{
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (s_adv_hold && esp_timer_get_time() - s_adv_hold_since > HR_FIRST_US) {
            adv_release("keine HF-Quelle gefunden");
        }
        /* Uhr schickt ueber die geteilte Verbindung keine HF? Dann eigene Verbindung per Scan versuchen */
        if (s_hr_shared && s_hr_active && s_hr_notifies == 0 &&
            esp_timer_get_time() - s_hr_active_us > SHARED_NOTIFY_TIMEOUT_US) {
            s_shared_failed_conn = s_hr_conn;
            hr_reset("Uhr schickt ueber Sensor-Verbindung keine HF, versuche eigene Verbindung");
        }
        if (!ble_sensor_connected()) {
            continue;
        }
        sensors_snapshot_t s;
        sensors_get(&s);

        /* Cycling Power Measurement: flags, power, wheel revs (u32) + last wheel event (1/2048 s),
         * crank revs + last crank event (1/1024 s) */
        uint8_t cp[14];
        put_u16(cp, 0x0010 | 0x0020);  /* Wheel + Crank Revolution Data Present */
        int16_t pw = (int16_t)(s.power_w + 0.5f);
        put_u16(cp + 2, (uint16_t)pw);
        put_u32(cp + 4, s.wheel_revs);
        put_u16(cp + 8, s.wheel_time_2048);
        put_u16(cp + 10, s.crank_revs);
        put_u16(cp + 12, s.crank_time);
        notify_all(s_cp_meas_handle, cp, sizeof(cp));

        /* CSC Measurement: flags, wheel revs (u32), wheel time, crank revs, crank time */
        uint8_t csc[11];
        csc[0] = 0x03;
        put_u32(csc + 1, s.wheel_revs);
        put_u16(csc + 5, s.wheel_time);
        put_u16(csc + 7, s.crank_revs);
        put_u16(csc + 9, s.crank_time);
        notify_all(s_csc_meas_handle, csc, sizeof(csc));
    }
}

/* ================= Peripheral-GAP ================= */

static int periph_slot_free(void)
{
    for (int i = 0; i < MAX_PERIPH; i++) {
        if (s_periph_conn[i] == BLE_HS_CONN_HANDLE_NONE) {
            return i;
        }
    }
    return -1;
}

static int periph_gap_event(struct ble_gap_event *ev, void *arg)
{
    switch (ev->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (ev->connect.status == 0) {
            int slot = periph_slot_free();
            if (slot >= 0) {
                s_periph_conn[slot] = ev->connect.conn_handle;
                ESP_LOGI(TAG, "Sensor verbunden (conn %d)", ev->connect.conn_handle);
                /* Die Uhr ist schon verbunden: HF direkt ueber diese Verbindung versuchen.
                 * Ein zweiter Verbindungsaufbau zur selben Uhr scheitert sonst. */
                struct ble_gap_conn_desc d;
                if (ble_gap_conn_find(ev->connect.conn_handle, &d) == 0) {
                    const uint8_t *a = d.peer_id_addr.val;
                    ESP_LOGI(TAG, "Sensor-Gegenstelle %02x:%02x:%02x:%02x:%02x:%02x (Typ %d)",
                             a[5], a[4], a[3], a[2], a[1], a[0], d.peer_id_addr.type);
                }
#if !CONFIG_KB_HR_SOURCE_UART
                hr_try_shared(ev->connect.conn_handle);
#endif
            } else {
                ble_gap_terminate(ev->connect.conn_handle, BLE_ERR_CONN_LIMIT);
            }
        }
        if (periph_slot_free() >= 0) {
            start_advertising();
        }
        return 0;
    case BLE_GAP_EVENT_DISCONNECT:
        for (int i = 0; i < MAX_PERIPH; i++) {
            if (s_periph_conn[i] == ev->disconnect.conn.conn_handle) {
                s_periph_conn[i] = BLE_HS_CONN_HANDLE_NONE;
            }
        }
        ESP_LOGI(TAG, "Sensor getrennt (Grund 0x%x)", ev->disconnect.reason);
        if (ev->disconnect.conn.conn_handle == s_shared_failed_conn) {
            s_shared_failed_conn = BLE_HS_CONN_HANDLE_NONE;
        }
        if (s_hr_shared && ev->disconnect.conn.conn_handle == s_hr_conn) {
            hr_reset("Uhr getrennt, suche HF-Quelle");
        }
        start_advertising();
        return 0;
    case BLE_GAP_EVENT_NOTIFY_RX:
    case BLE_GAP_EVENT_ENC_CHANGE:
        /* gehoert zur HF ueber die geteilte Verbindung */
        return central_gap_event(ev, arg);
    case BLE_GAP_EVENT_ADV_COMPLETE:
        start_advertising();
        return 0;
    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        /* Uhr wurde neu gekoppelt: alte Bindung verwerfen */
        struct ble_gap_conn_desc desc;
        ble_gap_conn_find(ev->repeat_pairing.conn_handle, &desc);
        ble_store_util_delete_peer(&desc.peer_id_addr);
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }
    default:
        return 0;
    }
}

static void start_advertising(void)
{
    if (s_standby || s_adv_hold || ble_gap_adv_active()) {
        return;
    }
    struct ble_hs_adv_fields f = { 0 };
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    /* Keine Appearance mehr: mit "Cycling Power" zeigte die Fenix die Bridge nur bei der
     * Leistungsmesser-Suche, nicht bei Geschw./Trittfrequenz. Die Uhr soll anhand der
     * Dienst-UUIDs (CPS + CSC) entscheiden. */
    ble_uuid16_t uuids[] = { BLE_UUID16_INIT(UUID_SVC_CPS), BLE_UUID16_INIT(UUID_SVC_CSC) };
    f.uuids16 = uuids;
    f.num_uuids16 = 2;
    f.uuids16_is_complete = 1;
    int rc = ble_gap_adv_set_fields(&f);
    if (rc) {
        ESP_LOGE(TAG, "adv fields: %d", rc);
        return;
    }
    /* Name in die Scan-Response, damit das Werbepaket nicht ueberlaeuft */
    struct ble_hs_adv_fields rsp = { 0 };
    const char *name = ble_svc_gap_device_name();
    rsp.name = (uint8_t *)name;
    rsp.name_len = strlen(name);
    rsp.name_is_complete = 1;
    ble_gap_adv_rsp_set_fields(&rsp);

    struct ble_gap_adv_params p = { 0 };
    p.conn_mode = BLE_GAP_CONN_MODE_UND;
    p.disc_mode = BLE_GAP_DISC_MODE_GEN;
    rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &p, periph_gap_event, NULL);
    if (rc && rc != BLE_HS_EALREADY) {
        ESP_LOGE(TAG, "adv start: %d", rc);
    }
}

/* ================= Central: HF von der Uhr ================= */

static int hr_cccd_written(uint16_t conn, const struct ble_gatt_error *err, struct ble_gatt_attr *attr, void *arg)
{
    if (err->status == 0) {
        s_hr_active = true;
        s_hr_active_us = esp_timer_get_time();
        s_hr_notifies = 0;
        hr_set_status(s_hr_shared ? "HF aktiv (ueber Sensor-Verbindung der Uhr)" : "HF aktiv (eigene Verbindung)");
        adv_release("HF laeuft");
        return 0;
    }
    int att = err->status - BLE_HS_ERR_ATT_BASE;
    if ((att == BLE_ATT_ERR_INSUFFICIENT_AUTHEN || att == BLE_ATT_ERR_INSUFFICIENT_ENC) && !s_hr_sec_tried) {
        s_hr_sec_tried = true;
        hr_set_status("HF braucht Kopplung, starte Verschluesselung");
        ble_gap_security_initiate(conn);
        return 0;
    }
    char msg[64];
    snprintf(msg, sizeof(msg), "HF-Anmeldung abgelehnt (Fehler %d)", err->status);
    hr_reset(msg);
    return 0;
}

static void hr_write_cccd(uint16_t conn)
{
    static const uint8_t enable[2] = { 0x01, 0x00 };
    ble_gattc_write_flat(conn, s_hr_cccd_handle, enable, sizeof(enable), hr_cccd_written, NULL);
}

static int hr_dsc_disc(uint16_t conn, const struct ble_gatt_error *err, uint16_t chr_val_handle,
                       const struct ble_gatt_dsc *dsc, void *arg)
{
    if (err->status == 0 && ble_uuid_u16(&dsc->uuid.u) == UUID_DSC_CCCD) {
        s_hr_cccd_handle = dsc->handle;
        hr_write_cccd(conn);
        return BLE_HS_EDONE;
    }
    if (err->status == BLE_HS_EDONE) {
        return 0;
    }
    return err->status;
}

static int hr_chr_disc(uint16_t conn, const struct ble_gatt_error *err, const struct ble_gatt_chr *chr, void *arg)
{
    if (err->status == 0 && ble_uuid_u16(&chr->uuid.u) == UUID_CHR_HR_MEAS) {
        s_hr_val_handle = chr->val_handle;
        return 0;
    }
    if (err->status == BLE_HS_EDONE) {
        if (s_hr_val_handle) {
            ble_gattc_disc_all_dscs(conn, s_hr_val_handle, s_hr_svc_end, hr_dsc_disc, NULL);
        } else {
            if (s_hr_shared) {
                hr_reset("Uhr: HRS ohne Messwert, suche weiter");
            } else {
                hr_set_status("keine HR-Measurement-Characteristic");
                ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
            }
        }
    }
    return 0;
}

static int hr_svc_disc(uint16_t conn, const struct ble_gatt_error *err, const struct ble_gatt_svc *svc, void *arg)
{
    if (err->status == 0) {
        s_hr_svc_found = true;
        s_hr_svc_end = svc->end_handle;
        s_hr_val_handle = 0;
        ble_gattc_disc_all_chrs(conn, svc->start_handle, svc->end_handle, hr_chr_disc, NULL);
        return BLE_HS_EDONE;
    }
    if (err->status == BLE_HS_EDONE && !s_hr_svc_found) {
        if (s_hr_shared) {
            hr_reset("Uhr bietet ueber die Sensor-Verbindung keine HF an, suche per Scan");
        } else {
            hr_set_status("Quelle hat keinen HR-Service");
            ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
        }
    } else if (err->status != 0 && err->status != BLE_HS_EDONE) {
        ESP_LOGW(TAG, "HR-Service-Suche: %d", err->status);
    }
    return 0;
}

static __attribute__((unused)) void hr_try_shared(uint16_t conn)
{
    if (s_hr_conn != BLE_HS_CONN_HANDLE_NONE || conn == s_shared_failed_conn) {
        return;
    }
    s_hr_conn = conn;
    s_hr_shared = true;
    s_hr_active = false;
    s_hr_svc_found = false;
    s_hr_sec_tried = false;
    s_hr_val_handle = 0;
    hr_set_status("pruefe HF ueber die Sensor-Verbindung der Uhr");
    ble_gattc_disc_svc_by_uuid(conn, BLE_UUID16_DECLARE(UUID_SVC_HRS), hr_svc_disc, NULL);
}

static void hr_reset(const char *why)
{
    s_hr_conn = BLE_HS_CONN_HANDLE_NONE;
    s_hr_shared = false;
    s_hr_active = false;
    s_hr_val_handle = 0;
    hr_out_set_bpm(0);
    hr_set_status(why);
    adv_release("HF beendet");
    start_scan();
}

static void seen_add(const struct ble_gap_disc_desc *d, const struct ble_hs_adv_fields *f, bool hrs)
{
    char addr[18];
    const uint8_t *a = d->addr.val;
    snprintf(addr, sizeof(addr), "%02x:%02x:%02x:%02x:%02x:%02x", a[5], a[4], a[3], a[2], a[1], a[0]);
    portENTER_CRITICAL(&s_seen_mux);
    int idx = -1;
    for (int i = 0; i < s_seen_n; i++) {
        if (strcmp(s_seen[i].addr, addr) == 0) { idx = i; break; }
    }
    if (idx < 0) {
        if (s_seen_n < BLE_SEEN_MAX) {
            idx = s_seen_n++;
        } else {
            memmove(&s_seen[0], &s_seen[1], sizeof(s_seen[0]) * (BLE_SEEN_MAX - 1));
            idx = BLE_SEEN_MAX - 1;
        }
        memset(&s_seen[idx], 0, sizeof(s_seen[idx]));
        strlcpy(s_seen[idx].addr, addr, sizeof(s_seen[idx].addr));
    }
    s_seen[idx].rssi = d->rssi;
    if (hrs) s_seen[idx].hrs = true;
    if (f->name && f->name_len) {
        size_t n = f->name_len < sizeof(s_seen[idx].name) - 1 ? f->name_len : sizeof(s_seen[idx].name) - 1;
        memcpy(s_seen[idx].name, f->name, n);
        s_seen[idx].name[n] = 0;
    }
    portEXIT_CRITICAL(&s_seen_mux);
}

int ble_get_seen(ble_seen_t *out, int max)
{
    portENTER_CRITICAL(&s_seen_mux);
    int n = s_seen_n < max ? s_seen_n : max;
    memcpy(out, s_seen, sizeof(ble_seen_t) * n);
    portEXIT_CRITICAL(&s_seen_mux);
    return n;
}

const char *ble_hr_status(void)
{
#if CONFIG_KB_HR_SOURCE_UART
    return hr_uart_status();
#endif
    return s_hr_status;
}

uint32_t ble_hr_notify_count(void)
{
#if CONFIG_KB_HR_SOURCE_UART
    return hr_uart_count();
#endif
    return s_hr_notifies;
}

static void parse_hr(struct os_mbuf *om)
{
    s_hr_notifies++;
    if (s_hr_notifies <= 3) {
        uint8_t raw[6] = { 0 };
        uint16_t l = OS_MBUF_PKTLEN(om);
        os_mbuf_copydata(om, 0, l < sizeof(raw) ? l : sizeof(raw), raw);
        ESP_LOGI(TAG, "HF-Messung #%lu: len %u, %02x %02x %02x %02x", (unsigned long)s_hr_notifies, l,
                 raw[0], raw[1], raw[2], raw[3]);
    }
    uint8_t buf[8];
    uint16_t len = OS_MBUF_PKTLEN(om);
    if (len < 2) {
        return;
    }
    if (len > sizeof(buf)) {
        len = sizeof(buf);
    }
    os_mbuf_copydata(om, 0, len, buf);
    uint16_t bpm = (buf[0] & 0x01) && len >= 3 ? (buf[1] | (buf[2] << 8)) : buf[1];
    hr_out_set_bpm(bpm > 255 ? 255 : (uint8_t)bpm);
}

static bool adv_has_hrs(const struct ble_hs_adv_fields *f)
{
    for (int i = 0; i < f->num_uuids16; i++) {
        if (ble_uuid_u16(&f->uuids16[i].u) == UUID_SVC_HRS) {
            return true;
        }
    }
    return false;
}

static bool adv_matches(const struct ble_hs_adv_fields *f)
{
    if (!adv_has_hrs(f)) {
        return false;
    }
    size_t plen = strlen(g_cfg.hr_name_prefix);
    if (plen == 0) {
        return true;
    }
    return f->name && f->name_len >= plen && memcmp(f->name, g_cfg.hr_name_prefix, plen) == 0;
}

static int central_gap_event(struct ble_gap_event *ev, void *arg)
{
    switch (ev->type) {
    case BLE_GAP_EVENT_DISC: {
        struct ble_hs_adv_fields f;
        if (ble_hs_adv_parse_fields(&f, ev->disc.data, ev->disc.length_data) != 0) {
            return 0;
        }
        seen_add(&ev->disc, &f, adv_has_hrs(&f));
        if (s_hr_conn != BLE_HS_CONN_HANDLE_NONE || !adv_matches(&f)) {
            return 0;
        }
        /* Geraet ist schon als Sensor-Zentrale verbunden: zweite Verbindung lehnt der Controller ab */
        struct ble_gap_conn_desc cd;
        if (ble_gap_conn_find_by_addr(&ev->disc.addr, &cd) == 0) {
            hr_set_status("HF-Quelle ist schon als Sensor verbunden, keine zweite Verbindung moeglich");
            return 0;
        }
        int64_t t = esp_timer_get_time();
        if (s_last_connect_try && t - s_last_connect_try < CONNECT_BACKOFF_US) {
            return 0;   /* Backoff nach Fehlversuch */
        }
        s_last_connect_try = t;
        ble_gap_disc_cancel();
        hr_set_status("HF-Quelle im Scan gefunden, verbinde");
        uint8_t own = s_have_rnd_addr ? BLE_OWN_ADDR_RANDOM : s_own_addr_type;
        s_bypass_dup_check = s_have_rnd_addr;
        int rc = ble_gap_connect(own, &ev->disc.addr, 10000, NULL, central_gap_event, NULL);
        s_bypass_dup_check = false;
        if (rc) {
            ESP_LOGW(TAG, "connect: %d", rc);
            adv_release("HF-Verbindung fehlgeschlagen");
            start_scan();
        }
        return 0;
    }
    case BLE_GAP_EVENT_DISC_COMPLETE:
        if (s_hr_conn == BLE_HS_CONN_HANDLE_NONE) {
            start_scan();
        }
        return 0;
    case BLE_GAP_EVENT_CONNECT:
        if (ev->connect.status == 0) {
            s_hr_conn = ev->connect.conn_handle;
            s_hr_shared = false;
            s_hr_active = false;
            s_hr_svc_found = false;
            s_hr_sec_tried = false;
            hr_set_status("mit HF-Quelle verbunden, suche HR-Service");
            ble_gattc_disc_svc_by_uuid(s_hr_conn, BLE_UUID16_DECLARE(UUID_SVC_HRS), hr_svc_disc, NULL);
        } else {
            char msg[64];
            snprintf(msg, sizeof(msg), "Verbindung zur HF-Quelle fehlgeschlagen (%d)", ev->connect.status);
            hr_set_status(msg);
            adv_release("HF-Verbindung fehlgeschlagen");
            start_scan();
        }
        return 0;
    case BLE_GAP_EVENT_DISCONNECT: {
        char msg[64];
        snprintf(msg, sizeof(msg), "HF-Quelle getrennt (Grund 0x%x)", ev->disconnect.reason);
        hr_reset(msg);
        return 0;
    }
    case BLE_GAP_EVENT_ENC_CHANGE:
        if (ev->enc_change.conn_handle == s_hr_conn && s_hr_cccd_handle && !s_hr_active) {
            if (ev->enc_change.status == 0) {
                hr_write_cccd(s_hr_conn);
            } else if (s_hr_shared) {
                hr_reset("Kopplung fuer HF fehlgeschlagen, suche per Scan");
            }
        }
        return 0;
    case BLE_GAP_EVENT_NOTIFY_RX:
        if (ev->notify_rx.conn_handle == s_hr_conn && ev->notify_rx.attr_handle == s_hr_val_handle) {
            parse_hr(ev->notify_rx.om);
        }
        return 0;
    default:
        return 0;
    }
}

static void start_scan(void)
{
#if CONFIG_KB_HR_SOURCE_UART
    return;     /* HF kommt vom H2, kein Scan noetig (mehr Funkzeit fuer WLAN + Sensor) */
#endif
    if (s_standby || ble_gap_disc_active()) {
        return;
    }
    struct ble_gap_disc_params p = { 0 };
    p.passive = 0;          /* aktiv, damit wir den Namen aus der Scan-Response bekommen */
    p.filter_duplicates = 1;
    /* niedriger Duty-Cycle (10 %), damit WLAN (gleiches Radio, Koexistenz) Luft bekommt */
    p.itvl = 0xA0;    /* 100 ms */
    p.window = 0x10;  /* 10 ms */
    int rc = ble_gap_disc(s_own_addr_type, 30000, &p, central_gap_event, NULL);
    if (rc && rc != BLE_HS_EALREADY) {
        ESP_LOGE(TAG, "scan start: %d", rc);
    }
}

/* ================= Host ================= */

static void on_sync(void)
{
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &s_own_addr_type);
    if (s_own_addr_type == BLE_OWN_ADDR_PUBLIC) {
        ble_addr_t rnd;
        if (ble_hs_id_gen_rnd(0, &rnd) == 0 && ble_hs_id_set_rnd(rnd.val) == 0) {
            s_have_rnd_addr = true;
            ESP_LOGI(TAG, "HF-Identitaet: %02x:%02x:%02x:%02x:%02x:%02x (random static)",
                     rnd.val[5], rnd.val[4], rnd.val[3], rnd.val[2], rnd.val[1], rnd.val[0]);
        }
    }
#if CONFIG_KB_HR_FIRST
    if (s_have_rnd_addr) {
        adv_hold_begin();
    }
#endif
    start_advertising();
    start_scan();
}

static void on_reset(int reason)
{
    ESP_LOGW(TAG, "BLE-Host Reset, Grund %d", reason);
}

static void host_task(void *param)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void ble_set_standby(bool standby)
{
    if (standby == s_standby) {
        return;
    }
    s_standby = standby;
    if (standby) {
        ble_gap_adv_stop();
        ble_gap_disc_cancel();
        for (int i = 0; i < MAX_PERIPH; i++) {
            if (s_periph_conn[i] != BLE_HS_CONN_HANDLE_NONE) {
                ble_gap_terminate(s_periph_conn[i], BLE_ERR_REM_USER_CONN_TERM);
            }
        }
        if (s_hr_conn != BLE_HS_CONN_HANDLE_NONE && !s_hr_shared) {
            ble_gap_terminate(s_hr_conn, BLE_ERR_REM_USER_CONN_TERM);
        }
        hr_set_status("Standby");
        ESP_LOGI(TAG, "Bluetooth im Standby");
    } else {
        ESP_LOGI(TAG, "Bluetooth aktiv");
        hr_set_status("suche HF-Quelle");
#if CONFIG_KB_HR_FIRST
        if (s_have_rnd_addr) {
            adv_hold_begin();
        }
#endif
        start_advertising();
        start_scan();
    }
}

bool ble_sensor_connected(void)
{
    for (int i = 0; i < MAX_PERIPH; i++) {
        if (s_periph_conn[i] != BLE_HS_CONN_HANDLE_NONE) {
            return true;
        }
    }
    return false;
}

bool ble_hr_connected(void)
{
#if CONFIG_KB_HR_SOURCE_UART
    return hr_uart_active();
#endif
    return s_hr_active;
}

esp_err_t ble_init(void)
{
    ESP_ERROR_CHECK(nimble_port_init());
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;

    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_appearance_set(0x0480);  /* Generic Cycling */
    ESP_ERROR_CHECK(ble_gatts_count_cfg(s_gatt_svcs));
    ESP_ERROR_CHECK(ble_gatts_add_svcs(s_gatt_svcs));
    ble_store_config_init();

    nimble_port_freertos_init(host_task);
    xTaskCreate(notify_task, "ble_notify", 4096, NULL, 5, NULL);
    return ESP_OK;
}
