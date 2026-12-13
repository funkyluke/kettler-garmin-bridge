#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#define KB_NUM_LEVELS 16

typedef struct {
    uint32_t version;
    /* Gelernte Poti-Verhaeltnisse (Schleifer / Pot+) je Stufe 1..16, <0 = nicht gelernt */
    float level_ratio[KB_NUM_LEVELS];
    /* Mechanische Leistung P = power_k * U/min * Stufe (Kalibrierung: 0.50) */
    float power_k;
    /* Geschwindigkeit: km/h pro U/min (Kettler: 60 U/min = 9.5 km/h) */
    float kmh_per_rpm;
    /* Virtueller Radumfang fuer CSC (mm), muss an der Uhr gleich eingestellt sein */
    uint16_t wheel_mm;
    /* Obergrenze fuer die HF-Ausgabe an den Kettler (bpm) */
    uint8_t hr_out_max;
    /* Nur HF-Quellen verbinden, deren Name so beginnt (leer = erste gefundene) */
    char hr_name_prefix[24];
} kb_config_t;

extern kb_config_t g_cfg;

esp_err_t config_load(void);
esp_err_t config_save(void);
void config_set_defaults(kb_config_t *c);
bool config_levels_learned(void);
