#pragma once

#include <stdint.h>
#include "esp_err.h"

esp_err_t hr_out_init(void);
/* Neuer HF-Wert von der Uhr (bpm). 0 = kein Kontakt. */
void hr_out_set_bpm(uint8_t bpm);
uint8_t hr_out_get_bpm(void);
/* Alter des letzten HF-Werts in ms (UINT32_MAX = nie empfangen) */
uint32_t hr_out_age_ms(void);
