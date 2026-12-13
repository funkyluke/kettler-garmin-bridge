/*
 * WLAN-Access-Point + Webserver:
 *   GET  /              kleine Bedienseite (Status, Lernen, Einstellungen, OTA)
 *   GET  /api/status    Live-Werte als JSON
 *   POST /api/learn?level=N   aktuelles Poti-Verhaeltnis 2 s mitteln und als Stufe N speichern
 *   POST /api/learn_reset     gelernte Stufen loeschen (Fallback: lineare Zuordnung)
 *   GET  /api/config    Einstellungen als JSON
 *   POST /api/config    Einstellungen setzen (JSON-Body, nur enthaltene Felder)
 *   POST /api/ota       Firmware-Image (Rohdaten, application/octet-stream)
 */
#include <string.h>
#include <stdlib.h>
#include "web.h"
#include "config.h"
#include "sensors.h"
#include "hr_out.h"
#include "ble.h"
#include "logbuf.h"
#include "nvs.h"

#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "cJSON.h"
#include "sdkconfig.h"

static const char *TAG = "web";

/* Heim-WLAN-Status (siehe wifi_ap_start) */
static char s_sta_ssid[33];
static char s_sta_ip[16];

static const char INDEX_HTML[] =
"<!DOCTYPE html><html lang=de><head><meta charset=utf-8>"
"<meta name=viewport content='width=device-width,initial-scale=1'>"
"<title>Kettler Bridge</title><style>"
"body{font-family:system-ui,sans-serif;max-width:560px;margin:auto;padding:12px;background:#fafafa;color:#222}"
"h2{margin:18px 0 6px;font-size:1.1em}table{border-collapse:collapse;width:100%}"
"td{padding:3px 6px;border-bottom:1px solid #ddd}td:last-child{text-align:right;font-variant-numeric:tabular-nums}"
"button{margin:2px;padding:8px 10px;min-width:44px}input{width:90px}"
".grid{display:grid;grid-template-columns:repeat(4,1fr);gap:4px}.ok{color:#080}.no{color:#a00}"
"</style></head><body><h1>Kettler Bridge</h1>"
"<h2>Status</h2><table id=st></table>"
"<h2>Bluetooth-Geräte in Reichweite</h2><table id=bs></table>"
"<h2>HF-Test</h2><p>Gibt eine feste Pulsfrequenz an den Kettler aus, unabhängig von der Uhr (endet nach 30 min).</p>"
"<p><input id=tb type=number min=30 max=240 value=120> bpm <button onclick=hrt(1)>Start</button> <button onclick=hrt(0)>Stopp</button> <span id=tm></span></p>"
"<h2>Stufen lernen</h2><p>Stufe am Kettler einstellen, Motor zur Ruhe kommen lassen, dann passende Taste drücken (dauert 2 s).</p>"
"<div class=grid id=lv></div><p><button onclick=reset()>Gelernte Stufen löschen</button> <span id=lm></span></p>"
"<h2>Einstellungen</h2><table>"
"<tr><td>Leistungsfaktor W/(U/min·Stufe)</td><td><input id=power_k step=0.01 type=number></td></tr>"
"<tr><td>km/h pro U/min</td><td><input id=kmh_per_rpm step=0.001 type=number></td></tr>"
"<tr><td>Radumfang mm (wie an der Uhr)</td><td><input id=wheel_mm type=number></td></tr>"
"<tr><td>HF-Ausgabe max. bpm</td><td><input id=hr_out_max type=number></td></tr>"
"<tr><td>HF-Quelle Namensanfang</td><td><input id=hr_name_prefix></td></tr>"
"</table><button onclick=save()>Speichern</button> <span id=cm></span>"
"<h2>Heim-WLAN (für Fernwartung/Updates)</h2><p>Optional: Die Bridge bucht sich zusätzlich ins Heim-WLAN ein und ist dann im LAN unter ihrer IP erreichbar (Log: <a href=/api/log>/api/log</a>). SSID leer lassen = aus. Danach startet sie neu.</p>"
"<p><input id=ws placeholder=SSID style='width:140px'> <input id=wp type=password placeholder=Passwort style='width:140px'> <button onclick=wifi()>Speichern</button> <span id=wm></span></p>"
"<h2>Firmware-Update</h2><input type=file id=fw accept=.bin> <button onclick=ota()>Hochladen</button> <span id=om></span>"
"<script>"
"const $=i=>document.getElementById(i);"
"for(let n=1;n<=16;n++){let b=document.createElement('button');b.textContent=n;b.onclick=()=>learn(n);$('lv').appendChild(b)}"
"async function poll(){try{let s=await (await fetch('/api/status')).json();"
"const yn=v=>v?'<span class=ok>ja</span>':'<span class=no>nein</span>';"
"$('st').innerHTML=`<tr><td>Trittfrequenz</td><td>${s.rpm.toFixed(1)} U/min</td></tr>"
"<tr><td>Stufe</td><td>${s.level}${s.learned?'':' (ungelernt)'}</td></tr>"
"<tr><td>Leistung</td><td>${s.power_w.toFixed(0)} W</td></tr>"
"<tr><td>Geschwindigkeit</td><td>${s.speed_kmh.toFixed(1)} km/h</td></tr>"
"<tr><td>Poti-Schleifer</td><td>${s.wiper_mv} mV (gefiltert ${s.wiper_filt_mv.toFixed(0)})</td></tr>"
"<tr><td>HF von der Uhr</td><td>${s.hr_bpm} bpm</td></tr>"
"<tr><td>HF-Ausgabe an Kettler</td><td>${s.hr_out_bpm} bpm${s.hr_test?' (TEST)':''}</td></tr>"
"<tr><td>Uhr als Sensor verbunden</td><td>${yn(s.sensor_conn)}</td></tr>"
"<tr><td>HF-Quelle verbunden</td><td>${yn(s.hr_conn)}</td></tr>"
"<tr><td>HF-Suche</td><td>${s.hr_status} (${s.hr_notifies} Messungen)</td></tr>"
"<tr><td>Heim-WLAN</td><td>${s.sta_ssid?(s.sta_ip?s.sta_ssid+' · <a href=http://'+s.sta_ip+'/>'+s.sta_ip+'</a>':s.sta_ssid+' (verbinde…)'):'aus'}</td></tr>"
"<tr><td>Firmware</td><td>${s.fw}</td></tr>`;"
"$('bs').innerHTML=s.ble_seen.map(d=>`<tr><td>${d.name||'(ohne Name)'}<br><small>${d.addr}</small></td><td>${d.rssi} dBm${d.hrs?' · <b>HF</b>':''}</td></tr>`).join('')||'<tr><td>noch nichts gefunden</td></tr>'}catch(e){}}"
"setInterval(poll,1000);poll();"
"async function learn(n){$('lm').textContent='Stufe '+n+' wird gemessen…';"
"let r=await fetch('/api/learn?level='+n,{method:'POST'});$('lm').textContent=await r.text()}"
"async function hrt(on){let b=on?Number($('tb').value):0;let r=await fetch('/api/hrtest?bpm='+b,{method:'POST'});$('tm').textContent=await r.text()}"
"async function wifi(){let r=await fetch('/api/wifi',{method:'POST',body:JSON.stringify({ssid:$('ws').value,pass:$('wp').value})});$('wm').textContent=await r.text()}"
"async function reset(){let r=await fetch('/api/learn_reset',{method:'POST'});$('lm').textContent=await r.text()}"
"const F=['power_k','kmh_per_rpm','wheel_mm','hr_out_max','hr_name_prefix'];"
"async function load(){let c=await (await fetch('/api/config')).json();F.forEach(f=>$(f).value=c[f])}"
"async function save(){let c={};F.forEach(f=>{let v=$(f).value;c[f]=f=='hr_name_prefix'?v:Number(v)});"
"let r=await fetch('/api/config',{method:'POST',body:JSON.stringify(c)});$('cm').textContent=await r.text();load()}"
"async function ota(){let f=$('fw').files[0];if(!f)return;$('om').textContent='lädt…';"
"let r=await fetch('/api/ota',{method:'POST',body:f});$('om').textContent=await r.text()}"
"load();</script></body></html>";

static esp_err_t send_json(httpd_req_t *req, cJSON *root)
{
    char *s = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!s) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    esp_err_t err = httpd_resp_sendstr(req, s);
    free(s);
    return err;
}

static esp_err_t h_index(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, INDEX_HTML, sizeof(INDEX_HTML) - 1);
}

static esp_err_t h_status(httpd_req_t *req)
{
    sensors_snapshot_t s;
    sensors_get(&s);
    const esp_app_desc_t *app = esp_app_get_description();

    cJSON *r = cJSON_CreateObject();
    cJSON_AddNumberToObject(r, "rpm", s.rpm);
    cJSON_AddNumberToObject(r, "level", s.level);
    cJSON_AddBoolToObject(r, "learned", config_levels_learned());
    cJSON_AddNumberToObject(r, "power_w", s.power_w);
    cJSON_AddNumberToObject(r, "speed_kmh", s.speed_kmh);
    cJSON_AddNumberToObject(r, "wiper_mv", s.wiper_mv);
    cJSON_AddNumberToObject(r, "wiper_filt_mv", s.wiper_filt_mv);
    cJSON_AddNumberToObject(r, "hr_bpm", hr_out_age_ms() < 5000 ? hr_out_get_bpm() : 0);
    cJSON_AddNumberToObject(r, "hr_out_bpm", hr_out_effective_bpm());
    cJSON_AddNumberToObject(r, "hr_test", hr_out_get_test());
    cJSON_AddBoolToObject(r, "sensor_conn", ble_sensor_connected());
    cJSON_AddBoolToObject(r, "hr_conn", ble_hr_connected());
    cJSON_AddStringToObject(r, "hr_status", ble_hr_status());
    cJSON_AddNumberToObject(r, "hr_notifies", ble_hr_notify_count());
    cJSON_AddStringToObject(r, "sta_ssid", s_sta_ssid);
    cJSON_AddStringToObject(r, "sta_ip", s_sta_ip);
    ble_seen_t seen[BLE_SEEN_MAX];
    int ns = ble_get_seen(seen, BLE_SEEN_MAX);
    cJSON *sa = cJSON_AddArrayToObject(r, "ble_seen");
    for (int i = 0; i < ns; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", seen[i].name);
        cJSON_AddStringToObject(o, "addr", seen[i].addr);
        cJSON_AddNumberToObject(o, "rssi", seen[i].rssi);
        cJSON_AddBoolToObject(o, "hrs", seen[i].hrs);
        cJSON_AddItemToArray(sa, o);
    }
    cJSON_AddStringToObject(r, "fw", app->version);
    return send_json(req, r);
}

static esp_err_t h_learn(httpd_req_t *req)
{
    char q[32], v[8];
    int level = 0;
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK &&
        httpd_query_key_value(q, "level", v, sizeof(v)) == ESP_OK) {
        level = atoi(v);
    }
    if (level < 1 || level > KB_NUM_LEVELS) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "level muss 1..16 sein");
    }
    float mv = sensors_average_wiper_mv(2000);
    g_cfg.level_mv[level - 1] = mv;
    esp_err_t err = config_save();

    int learned = 0;
    for (int i = 0; i < KB_NUM_LEVELS; i++) {
        if (g_cfg.level_mv[i] >= 0) learned++;
    }
    char msg[96];
    snprintf(msg, sizeof(msg), "Stufe %d = %.0f mV gespeichert%s (%d/16 gelernt)",
             level, mv, err == ESP_OK ? "" : " (NVS-Fehler!)", learned);
    ESP_LOGI(TAG, "%s", msg);
    return httpd_resp_sendstr(req, msg);
}

static esp_err_t h_hrtest(httpd_req_t *req)
{
    char q[32], v[8];
    int bpm = -1;
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK &&
        httpd_query_key_value(q, "bpm", v, sizeof(v)) == ESP_OK) {
        bpm = atoi(v);
    }
    if (bpm < 0 || bpm > 240 || (bpm > 0 && bpm < 30)) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "bpm muss 0 (aus) oder 30..240 sein");
    }
    hr_out_set_test((uint8_t)bpm);
    char msg[48];
    if (bpm) snprintf(msg, sizeof(msg), "Test laeuft: %d bpm", bpm);
    else snprintf(msg, sizeof(msg), "Test aus");
    return httpd_resp_sendstr(req, msg);
}

static esp_err_t h_learn_reset(httpd_req_t *req)
{
    for (int i = 0; i < KB_NUM_LEVELS; i++) g_cfg.level_mv[i] = -1.0f;
    config_save();
    return httpd_resp_sendstr(req, "Gelernte Stufen geloescht, lineare Zuordnung aktiv");
}

static esp_err_t h_config_get(httpd_req_t *req)
{
    cJSON *r = cJSON_CreateObject();
    cJSON_AddNumberToObject(r, "power_k", g_cfg.power_k);
    cJSON_AddNumberToObject(r, "kmh_per_rpm", g_cfg.kmh_per_rpm);
    cJSON_AddNumberToObject(r, "wheel_mm", g_cfg.wheel_mm);
    cJSON_AddNumberToObject(r, "hr_out_max", g_cfg.hr_out_max);
    cJSON_AddStringToObject(r, "hr_name_prefix", g_cfg.hr_name_prefix);
    cJSON *lv = cJSON_AddArrayToObject(r, "level_mv");
    for (int i = 0; i < KB_NUM_LEVELS; i++) {
        cJSON_AddItemToArray(lv, cJSON_CreateNumber(g_cfg.level_mv[i]));
    }
    return send_json(req, r);
}

static esp_err_t h_config_post(httpd_req_t *req)
{
    char buf[512];
    int len = req->content_len;
    if (len <= 0 || len >= (int)sizeof(buf)) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "Body fehlt oder zu gross");
    }
    int got = 0;
    while (got < len) {
        int n = httpd_req_recv(req, buf + got, len - got);
        if (n <= 0) {
            if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
            return ESP_FAIL;
        }
        got += n;
    }
    buf[got] = 0;

    cJSON *j = cJSON_Parse(buf);
    if (!j) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "Ungueltiges JSON");
    }
    kb_config_t c = g_cfg;
    cJSON *it;
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(j, "power_k")) && it->valuedouble > 0 && it->valuedouble < 5)
        c.power_k = it->valuedouble;
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(j, "kmh_per_rpm")) && it->valuedouble > 0 && it->valuedouble < 2)
        c.kmh_per_rpm = it->valuedouble;
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(j, "wheel_mm")) && it->valueint >= 500 && it->valueint <= 4000)
        c.wheel_mm = it->valueint;
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(j, "hr_out_max")) && it->valueint >= 60 && it->valueint <= 220)
        c.hr_out_max = it->valueint;
    if (cJSON_IsString(it = cJSON_GetObjectItem(j, "hr_name_prefix"))) {
        strlcpy(c.hr_name_prefix, it->valuestring, sizeof(c.hr_name_prefix));
    }
    cJSON_Delete(j);

    g_cfg = c;
    esp_err_t err = config_save();
    return httpd_resp_sendstr(req, err == ESP_OK ? "Gespeichert" : "NVS-Fehler");
}

/* GET /api/log?since=N  ->  Text; Header X-Log-Next = Position fuer den naechsten Abruf */
static esp_err_t h_log(httpd_req_t *req)
{
    char q[32], v[12];
    uint32_t since = 0;
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK &&
        httpd_query_key_value(q, "since", v, sizeof(v)) == ESP_OK) {
        since = strtoul(v, NULL, 10);
    }
    static char buf[8192];
    uint32_t next;
    size_t n = logbuf_read(since, buf, sizeof(buf), &next);
    char hdr[12];
    snprintf(hdr, sizeof(hdr), "%lu", (unsigned long)next);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "X-Log-Next", hdr);
    return httpd_resp_send(req, buf, n);
}

static void restart_task(void *arg);

/* POST /api/wifi  {"ssid":"..","pass":".."}  (ssid leer = Heim-WLAN aus), danach Neustart */
static esp_err_t h_wifi(httpd_req_t *req)
{
    char buf[200];
    int len = req->content_len;
    if (len <= 0 || len >= (int)sizeof(buf) || httpd_req_recv(req, buf, len) != len) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "Body fehlt");
    }
    buf[len] = 0;
    cJSON *j = cJSON_Parse(buf);
    cJSON *s = j ? cJSON_GetObjectItem(j, "ssid") : NULL;
    cJSON *p = j ? cJSON_GetObjectItem(j, "pass") : NULL;
    if (!cJSON_IsString(s) || strlen(s->valuestring) > 32 ||
        (p && (!cJSON_IsString(p) || strlen(p->valuestring) > 64))) {
        cJSON_Delete(j);
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "ssid/pass ungueltig");
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open("kbwifi", NVS_READWRITE, &h);
    if (err == ESP_OK) {
        nvs_set_str(h, "ssid", s->valuestring);
        nvs_set_str(h, "pass", p ? p->valuestring : "");
        err = nvs_commit(h);
        nvs_close(h);
    }
    cJSON_Delete(j);
    if (err != ESP_OK) return httpd_resp_send_500(req);
    httpd_resp_sendstr(req, "Gespeichert, Neustart…");
    xTaskCreate(restart_task, "restart", 2048, NULL, 5, NULL);
    return ESP_OK;
}

static void restart_task(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS(1000));
    esp_restart();
}

static volatile bool s_ota_active;

bool web_busy(void)
{
    if (s_ota_active) return true;
    wifi_sta_list_t l;
    return esp_wifi_ap_get_sta_list(&l) == ESP_OK && l.num > 0;
}

void web_wifi_standby(bool standby)
{
    if (standby) {
        esp_wifi_stop();
        ESP_LOGI(TAG, "WLAN im Standby");
    } else {
        esp_wifi_start();
        esp_wifi_set_max_tx_power(34);   /* gilt nur bis zum naechsten Stop */
        ESP_LOGI(TAG, "WLAN aktiv");
    }
}

static esp_err_t h_ota(httpd_req_t *req)
{
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    if (!part) return httpd_resp_send_500(req);

    esp_ota_handle_t h;
    s_ota_active = true;
    esp_err_t err = esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &h);
    if (err != ESP_OK) {
        s_ota_active = false;
        ESP_LOGE(TAG, "esp_ota_begin: %s", esp_err_to_name(err));
        return httpd_resp_send_500(req);
    }

    static char buf[2048];
    int remaining = req->content_len;
    while (remaining > 0) {
        int n = httpd_req_recv(req, buf, remaining < (int)sizeof(buf) ? remaining : (int)sizeof(buf));
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0) {
            esp_ota_abort(h);
            s_ota_active = false;
            return ESP_FAIL;
        }
        if ((err = esp_ota_write(h, buf, n)) != ESP_OK) {
            esp_ota_abort(h);
            s_ota_active = false;
            httpd_resp_set_status(req, "500 Internal Server Error");
            return httpd_resp_sendstr(req, "Schreibfehler");
        }
        remaining -= n;
    }
    if ((err = esp_ota_end(h)) != ESP_OK || (err = esp_ota_set_boot_partition(part)) != ESP_OK) {
        ESP_LOGE(TAG, "OTA: %s", esp_err_to_name(err));
        s_ota_active = false;
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "Image ungueltig");
    }
    httpd_resp_sendstr(req, "OK, Neustart…");
    xTaskCreate(restart_task, "restart", 2048, NULL, 5, NULL);
    return ESP_OK;
}

/* ---- Heim-WLAN (Station), optional: dann ist die Bridge auch aus dem LAN erreichbar ---- */

static void sta_load(char *ssid, size_t ssid_len, char *pass, size_t pass_len)
{
    ssid[0] = pass[0] = 0;
    nvs_handle_t h;
    if (nvs_open("kbwifi", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_str(h, "ssid", ssid, &ssid_len);
        nvs_get_str(h, "pass", pass, &pass_len);
        nvs_close(h);
    }
}

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_sta_ip[0] = 0;
        vTaskDelay(pdMS_TO_TICKS(5000));   /* laeuft im Event-Task, kurz und unkritisch */
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = data;
        snprintf(s_sta_ip, sizeof(s_sta_ip), IPSTR, IP2STR(&e->ip_info.ip));
        ESP_LOGI(TAG, "Heim-WLAN '%s' verbunden: http://%s/", s_sta_ssid, s_sta_ip);
    }
}

static void wifi_ap_start(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_ap();

    char sta_pass[65];
    sta_load(s_sta_ssid, sizeof(s_sta_ssid), sta_pass, sizeof(sta_pass));
    bool sta = s_sta_ssid[0] != 0;
    if (sta) {
        esp_netif_t *n = esp_netif_create_default_wifi_sta();
        esp_netif_set_hostname(n, "kettler-bridge");
        esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL);
        esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL);
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    wifi_config_t ap = {0};
    strlcpy((char *)ap.ap.ssid, CONFIG_KB_WIFI_AP_SSID, sizeof(ap.ap.ssid));
    ap.ap.ssid_len = strlen(CONFIG_KB_WIFI_AP_SSID);
    strlcpy((char *)ap.ap.password, CONFIG_KB_WIFI_AP_PASS, sizeof(ap.ap.password));
    ap.ap.channel = 6;
    ap.ap.max_connection = 2;
    ap.ap.authmode = strlen(CONFIG_KB_WIFI_AP_PASS) >= 8 ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;

    ESP_ERROR_CHECK(esp_wifi_set_mode(sta ? WIFI_MODE_APSTA : WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    if (sta) {
        wifi_config_t sc = {0};
        strlcpy((char *)sc.sta.ssid, s_sta_ssid, sizeof(sc.sta.ssid));
        strlcpy((char *)sc.sta.password, sta_pass, sizeof(sc.sta.password));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sc));
        ESP_LOGI(TAG, "verbinde mit Heim-WLAN '%s'", s_sta_ssid);
    }
    ESP_ERROR_CHECK(esp_wifi_start());
    /* ESP32-C3 SuperMini: das Antennen-Layout verkraftet volle Sendeleistung schlecht,
     * WLAN ist dann oft unsichtbar. 8,5 dBm (Einheit 0,25 dBm) ist die verbreitete Abhilfe. */
    esp_err_t perr = esp_wifi_set_max_tx_power(34);
    int8_t pwr = 0;
    esp_wifi_get_max_tx_power(&pwr);
    wifi_config_t chk = {0};
    esp_wifi_get_config(WIFI_IF_AP, &chk);
    ESP_LOGI(TAG, "AP: ssid='%.*s' ch=%d auth=%d hidden=%d, TX-Leistung %.2f dBm (%s)",
             chk.ap.ssid_len, (char *)chk.ap.ssid, chk.ap.channel, chk.ap.authmode,
             chk.ap.ssid_hidden, pwr * 0.25f, esp_err_to_name(perr));
    ESP_LOGI(TAG, "AP '%s' gestartet, http://192.168.4.1/", CONFIG_KB_WIFI_AP_SSID);
}

esp_err_t web_init(void)
{
    wifi_ap_start();

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 6144;
    cfg.max_uri_handlers = 16;
    httpd_handle_t srv = NULL;
    esp_err_t err = httpd_start(&srv, &cfg);
    if (err != ESP_OK) return err;

    static const httpd_uri_t uris[] = {
        {.uri = "/",                .method = HTTP_GET,  .handler = h_index},
        {.uri = "/api/status",      .method = HTTP_GET,  .handler = h_status},
        {.uri = "/api/learn",       .method = HTTP_POST, .handler = h_learn},
        {.uri = "/api/learn_reset", .method = HTTP_POST, .handler = h_learn_reset},
        {.uri = "/api/hrtest",      .method = HTTP_POST, .handler = h_hrtest},
        {.uri = "/api/config",      .method = HTTP_GET,  .handler = h_config_get},
        {.uri = "/api/config",      .method = HTTP_POST, .handler = h_config_post},
        {.uri = "/api/ota",         .method = HTTP_POST, .handler = h_ota},
        {.uri = "/api/log",         .method = HTTP_GET,  .handler = h_log},
        {.uri = "/api/wifi",        .method = HTTP_POST, .handler = h_wifi},
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        httpd_register_uri_handler(srv, &uris[i]);
    }
    return ESP_OK;
}
