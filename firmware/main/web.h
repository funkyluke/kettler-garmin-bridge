#pragma once

#include "esp_err.h"

/* Startet den WLAN-Access-Point und den Webserver (Status, Lernfunktion, Einstellungen, OTA). */
esp_err_t web_init(void);
