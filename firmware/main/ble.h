#pragma once

#include <stdbool.h>
#include "esp_err.h"

/* Startet NimBLE: Peripheral (Cycling Power + CSC fuer die Uhr) und
 * Central (verbindet sich mit der HF-Uebertragung der Uhr). */
esp_err_t ble_init(void);

bool ble_sensor_connected(void);  /* Uhr ist mit unserem Sensor verbunden */
bool ble_hr_connected(void);      /* wir sind mit der HF-Quelle verbunden */
