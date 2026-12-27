// Protects a battery at the BAT pads of the XIAO. Its voltage cannot be measured without
// extra parts, so this goes by time: when Wi-Fi is gone and no USB host is connected, the
// power has probably failed. After some hours the NFC module and the ESP32 go to sleep. A
// timer wakes the ESP32 every few minutes to look for both. While asleep, no key opens the door.
#pragma once
#include <esp_err.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t hours;            // without power until standby, 0: off
    int nfc_tx_gpio;           // stays high during standby, otherwise the module wakes up
    bool (*idle)(void);        // nobody at the door
    bool (*sleep_nfc)(void);   // may wait a few seconds, false: the module did not confirm
} standby_config_t;

// Call early, before Wi-Fi and the NFC module are started. During standby this only looks
// for Wi-Fi and a USB host and goes back to sleep, so it does not return without them.
void standby_check(const standby_config_t *config);

// Call after remote_log_start().
esp_err_t standby_start(const standby_config_t *config);

#ifdef __cplusplus
}
#endif
