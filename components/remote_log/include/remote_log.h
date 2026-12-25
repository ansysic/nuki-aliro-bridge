// Sends a few important messages to a syslog server, unencrypted over UDP.
// Only for messages that may leave the device: no keys, no setup code, no APDU contents.
#pragma once
#include <esp_err.h>
#include <esp_log.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    REMOTE_LOG_ERROR = 3, // values from RFC 5424
    REMOTE_LOG_WARNING = 4,
    REMOTE_LOG_INFO = 6,
} remote_log_severity_t;

// Call after the network stack has been started. An empty host turns the whole thing off.
esp_err_t remote_log_start(const char *host);

// Never waits, so it is safe on the way to opening the door. Drops the message if too
// many are waiting. Sends it a few seconds later with the time of this call.
void remote_log(remote_log_severity_t severity, const char *tag, const char *format, ...)
    __attribute__((format(printf, 3, 4)));

// On the console and to the server
#define REPORT_E(tag, ...) do { ESP_LOGE(tag, __VA_ARGS__); remote_log(REMOTE_LOG_ERROR, tag, __VA_ARGS__); } while (0)
#define REPORT_W(tag, ...) do { ESP_LOGW(tag, __VA_ARGS__); remote_log(REMOTE_LOG_WARNING, tag, __VA_ARGS__); } while (0)
#define REPORT_I(tag, ...) do { ESP_LOGI(tag, __VA_ARGS__); remote_log(REMOTE_LOG_INFO, tag, __VA_ARGS__); } while (0)

#ifdef __cplusplus
}
#endif
