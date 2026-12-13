#include "logbuf.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

#define LOGBUF_SIZE 8192

static char s_buf[LOGBUF_SIZE];
static uint32_t s_total;   /* insgesamt geschriebene Bytes */
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static vprintf_like_t s_orig;

static int log_hook(const char *fmt, va_list args)
{
    char line[256];
    va_list copy;
    va_copy(copy, args);
    int n = vsnprintf(line, sizeof(line), fmt, copy);
    va_end(copy);
    if (n > 0) {
        if (n >= (int)sizeof(line)) n = sizeof(line) - 1;
        portENTER_CRITICAL(&s_mux);
        for (int i = 0; i < n; i++) {
            s_buf[(s_total + i) % LOGBUF_SIZE] = line[i];
        }
        s_total += n;
        portEXIT_CRITICAL(&s_mux);
    }
    return s_orig ? s_orig(fmt, args) : n;
}

void logbuf_init(void)
{
    s_orig = esp_log_set_vprintf(log_hook);
}

size_t logbuf_read(uint32_t since, char *out, size_t max, uint32_t *next)
{
    portENTER_CRITICAL(&s_mux);
    uint32_t total = s_total;
    uint32_t oldest = total > LOGBUF_SIZE ? total - LOGBUF_SIZE : 0;
    if (since < oldest || since > total) since = oldest;
    size_t n = total - since;
    if (n > max) {               /* nur die neuesten max Bytes */
        since = total - max;
        n = max;
    }
    for (size_t i = 0; i < n; i++) {
        out[i] = s_buf[(since + i) % LOGBUF_SIZE];
    }
    portEXIT_CRITICAL(&s_mux);
    *next = since + n;
    return n;
}
