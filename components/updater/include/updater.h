// Downloads signed firmware updates and falls back to the old version if a new one does not work.
#pragma once
#include <esp_err.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool enabled;              // false: only confirm the running version, never look for updates
    const char *url;           // file made by tools/release.py, must stay valid
    const char *key_hex;       // public key for its signature, must stay valid
    uint32_t interval_minutes; // time between two checks
    bool (*healthy)(void);     // does the running version do its job?
    bool (*idle)(void);        // is a restart acceptable right now?
} updater_config_t;

// Call this first thing after the start. After an update, the new version has three
// minutes to become healthy, otherwise the previous one comes back. Also covers a start
// that crashes or gets stuck.
esp_err_t updater_guard(void);

// Confirms a new version as soon as it is healthy and looks for updates.
esp_err_t updater_start(const updater_config_t *config);

#ifdef __cplusplus
}
#endif
