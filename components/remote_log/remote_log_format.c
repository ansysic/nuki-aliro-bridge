#include "remote_log_format.h"

#include <stdio.h>
#include <time.h>

#define FACILITY_LOCAL0 16

size_t remote_log_format(char *out, size_t size, int severity, const char *tag, int64_t unix_ms, const char *text)
{
    char when[40] = "-";
    if (unix_ms > 0) {
        const time_t seconds = (time_t)(unix_ms / 1000);
        struct tm utc;
        gmtime_r(&seconds, &utc);
        const size_t len = strftime(when, sizeof(when), "%Y-%m-%dT%H:%M:%S", &utc);
        snprintf(when + len, sizeof(when) - len, ".%03dZ", (int)(unix_ms % 1000));
    }
    const int len = snprintf(out, size, "<%d>1 %s " REMOTE_LOG_HOSTNAME " %s - - - %s", FACILITY_LOCAL0 * 8 + severity,
                             when, tag, text);
    return len < 0 ? 0 : (size_t)len < size ? (size_t)len : size - 1;
}
