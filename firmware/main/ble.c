#include "ble.h"

#include <string.h>
#include "config.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "hr_out.h"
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

#define APPEARANCE_CYCLING_POWER 0x0484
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

static void start_advertising(void);
static void start_scan(void);

/* ================= GATT-Server ================= */

static int chr_read_cb(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    uint16_t uuid = ble_uuid_u16(ctxt->chr->uuid);
    switch (uuid) {
    case UUID_CHR_CP_FEAT: {
        uint32_t feat = (1u << 3);  /* Crank Revolution Data Supported */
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
        if (!ble_sensor_connected()) {
            continue;
        }
        sensors_snapshot_t s;
        sensors_get(&s);

        /* Cycling Power Measurement: flags, power, crank revs, last crank event */
        uint8_t cp[8];
        put_u16(cp, 0x0020);  /* Crank Revolution Data Present */
        int16_t pw = (int16_t)(s.power_w + 0.5f);
        put_u16(cp + 2, (uint16_t)pw);
        put_u16(cp + 4, s.crank_revs);
        put_u16(cp + 6, s.crank_time);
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
        start_advertising();
        return 0;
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
    if (ble_gap_adv_active()) {
        return;
    }
    struct ble_hs_adv_fields f = { 0 };
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    f.appearance = APPEARANCE_CYCLING_POWER;
    f.appearance_is_present = 1;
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
    ESP_LOGI(TAG, "HF-Benachrichtigungen %s", err->status == 0 ? "aktiv" : "fehlgeschlagen");
    return 0;
}

static int hr_dsc_disc(uint16_t conn, const struct ble_gatt_error *err, uint16_t chr_val_handle,
                       const struct ble_gatt_dsc *dsc, void *arg)
{
    if (err->status == 0 && ble_uuid_u16(&dsc->uuid.u) == UUID_DSC_CCCD) {
        static const uint8_t enable[2] = { 0x01, 0x00 };
        ble_gattc_write_flat(conn, dsc->handle, enable, sizeof(enable), hr_cccd_written, NULL);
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
            ESP_LOGW(TAG, "keine HR-Measurement-Characteristic gefunden");
            ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
        }
    }
    return 0;
}

static int hr_svc_disc(uint16_t conn, const struct ble_gatt_error *err, const struct ble_gatt_svc *svc, void *arg)
{
    if (err->status == 0) {
        s_hr_svc_end = svc->end_handle;
        s_hr_val_handle = 0;
        ble_gattc_disc_all_chrs(conn, svc->start_handle, svc->end_handle, hr_chr_disc, NULL);
        return BLE_HS_EDONE;
    }
    if (err->status != BLE_HS_EDONE) {
        ESP_LOGW(TAG, "HR-Service-Suche: %d", err->status);
    }
    return 0;
}

static void parse_hr(struct os_mbuf *om)
{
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

static bool adv_matches(const struct ble_hs_adv_fields *f)
{
    bool has_hrs = false;
    for (int i = 0; i < f->num_uuids16; i++) {
        if (ble_uuid_u16(&f->uuids16[i].u) == UUID_SVC_HRS) {
            has_hrs = true;
        }
    }
    if (!has_hrs) {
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
        if (ble_hs_adv_parse_fields(&f, ev->disc.data, ev->disc.length_data) != 0 || !adv_matches(&f)) {
            return 0;
        }
        ble_gap_disc_cancel();
        ESP_LOGI(TAG, "HF-Quelle gefunden, verbinde");
        int rc = ble_gap_connect(s_own_addr_type, &ev->disc.addr, 10000, NULL, central_gap_event, NULL);
        if (rc) {
            ESP_LOGW(TAG, "connect: %d", rc);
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
            ESP_LOGI(TAG, "mit HF-Quelle verbunden");
            ble_gattc_disc_svc_by_uuid(s_hr_conn, BLE_UUID16_DECLARE(UUID_SVC_HRS), hr_svc_disc, NULL);
        } else {
            start_scan();
        }
        return 0;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "HF-Quelle getrennt (Grund 0x%x)", ev->disconnect.reason);
        s_hr_conn = BLE_HS_CONN_HANDLE_NONE;
        hr_out_set_bpm(0);
        start_scan();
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
    if (ble_gap_disc_active()) {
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
    return s_hr_conn != BLE_HS_CONN_HANDLE_NONE;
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
    ble_svc_gap_device_appearance_set(APPEARANCE_CYCLING_POWER);
    ESP_ERROR_CHECK(ble_gatts_count_cfg(s_gatt_svcs));
    ESP_ERROR_CHECK(ble_gatts_add_svcs(s_gatt_svcs));
    ble_store_config_init();

    nimble_port_freertos_init(host_task);
    xTaskCreate(notify_task, "ble_notify", 4096, NULL, 5, NULL);
    return ESP_OK;
}
