#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/* HF-Empfang vom aufgesteckten ESP32-H2 (firmware-h2) per UART.
 * Protokoll, 115200 8N1, Zeilen mit '\n':
 *   "HR <bpm>"         bei jeder HF-Messung (0 = Verbindung zur Quelle weg)
 *   "ST <code> <text>" jede Sekunde: 0 sucht, 1 verbindet, 2 HF aktiv */
esp_err_t hr_uart_init(void);
const char *hr_uart_status(void);   /* Klartext fuer die Weboberflaeche */
bool hr_uart_active(void);          /* H2 meldet HF aktiv und ist nicht verstummt */
uint32_t hr_uart_count(void);       /* empfangene HR-Zeilen */

/* Standby: H2 ueber EN abschalten (true) bzw. wieder starten */
void hr_uart_set_standby(bool standby);
