#pragma once

#include <stdbool.h>
#include "esp_err.h"

/* Startet den WLAN-Access-Point und den Webserver (Status, Lernfunktion, Einstellungen, OTA). */
esp_err_t web_init(void);

/* Standby: WLAN aus/an. web_busy() = gerade Firmware-Update oder Client im AP verbunden */
void web_wifi_standby(bool standby);
bool web_busy(void);
