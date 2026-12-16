#pragma once

#include <stdint.h>
#include "esp_err.h"

typedef struct {
    float rpm;            /* Kurbel-Umdrehungen pro Minute (0 bei Stillstand) */
    int level;            /* Bremsstufe 1..16 */
    float power_w;        /* mechanische Leistung fuer Garmin */
    float speed_kmh;      /* Kettler-Geschwindigkeit */
    uint16_t crank_revs;  /* kumulativ, fuer BLE (laeuft ueber) */
    uint16_t crank_time;  /* Zeit des letzten Kurbel-Ereignisses, 1/1024 s */
    uint32_t wheel_revs;  /* kumulativ, virtuelles Rad fuer CSC */
    uint16_t wheel_time;  /* Zeit des letzten Rad-Ereignisses, 1/1024 s (CSC) */
    uint16_t wheel_time_2048; /* dasselbe in 1/2048 s (Cycling Power) */
    int wiper_mv;         /* Schleiferspannung, roh */
    float wiper_filt_mv;  /* Schleiferspannung, gefiltert (Basis der Stufenerkennung) */
} sensors_snapshot_t;

esp_err_t sensors_init(void);
void sensors_get(sensors_snapshot_t *out);

/* Mittelt die Schleiferspannung ueber duration_ms (fuer die Lernfunktion). */
float sensors_average_wiper_mv(uint32_t duration_ms);

/* Zeitpunkt des letzten Kurbelimpulses (esp_timer, us), 0 = noch keiner */
int64_t sensors_last_pedal_us(void);
