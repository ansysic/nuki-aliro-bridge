// Turns a message into a syslog line (RFC 5424). No hardware access, testable on the host.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define REMOTE_LOG_HOSTNAME "nuki-aliro-bridge"

// unix_ms: time of the message, 0 if unknown. The server then uses the time of arrival.
// Returns the length without the terminating zero. Text that does not fit is cut off.
size_t remote_log_format(char *out, size_t size, int severity, const char *tag, int64_t unix_ms, const char *text);
