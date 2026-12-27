// Settings of this device. Your own build takes them from menuconfig and stores them in
// flash. A release build, installed as an update, only reads the stored ones. So an update
// changes neither the pins nor what happens at the door.
#pragma once
#include <esp_err.h>
#include <stdint.h>

namespace Settings {

struct Values {
    uint8_t nfc_tx, nfc_rx, led; // GPIO numbers
    bool pull_latch;
    int8_t nuki_min_rssi;
    bool auto_update;
    uint8_t standby_hours; // without power, 0: off
    char vendor[33], product[33];
    char syslog_host[64]; // empty: off
};

/** Load the settings. Call once, before everything that uses Get(). */
esp_err_t Init();

const Values &Get();

} // namespace Settings
