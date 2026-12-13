#pragma once

#include <stddef.h>
#include <stdint.h>

/* Ringpuffer fuer ESP-Logausgaben, abrufbar per WLAN (/api/log). */
void logbuf_init(void);
/* Kopiert die Logzeilen ab Position 'since' (fortlaufender Byte-Zaehler) nach out.
 * Gibt die Anzahl kopierter Bytes zurueck; *next = Position fuer den naechsten Aufruf. */
size_t logbuf_read(uint32_t since, char *out, size_t max, uint32_t *next);
