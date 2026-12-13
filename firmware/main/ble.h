#pragma once

#include <stdbool.h>
#include "esp_err.h"

/* Startet NimBLE: Peripheral (Cycling Power + CSC fuer die Uhr) und
 * Central (verbindet sich mit der HF-Uebertragung der Uhr). */
esp_err_t ble_init(void);

/* Standby: Advertising/Scan stoppen und alle Verbindungen trennen (true) bzw. wieder starten */
void ble_set_standby(bool standby);

bool ble_sensor_connected(void);  /* Uhr ist mit unserem Sensor verbunden */
bool ble_hr_connected(void);      /* HF-Benachrichtigungen von der Quelle sind aktiv */

/* Diagnose fuer die Weboberflaeche */
const char *ble_hr_status(void);
uint32_t ble_hr_notify_count(void);   /* empfangene HF-Messungen seit Abo */  /* Klartext: was die HF-Suche gerade macht */
typedef struct {
    char name[20];
    char addr[18];
    int8_t rssi;
    bool hrs;                     /* bietet Heart Rate Service an */
} ble_seen_t;
#define BLE_SEEN_MAX 8
int ble_get_seen(ble_seen_t *out, int max);
