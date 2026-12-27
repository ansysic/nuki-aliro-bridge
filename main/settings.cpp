#include "settings.h"

#include <esp_log.h>
#include <nvs.h>
#include <string.h>

namespace {

const char *TAG = "settings";
Settings::Values s_values;

#if CONFIG_BRIDGE_RELEASE
constexpr bool kKeepStored = true;
#else
constexpr bool kKeepStored = false;
#endif

#if CONFIG_BRIDGE_PULL_LATCH
constexpr bool kPullLatch = true;
#else
constexpr bool kPullLatch = false;
#endif

#if CONFIG_BRIDGE_AUTO_UPDATE
constexpr bool kAutoUpdate = true;
#else
constexpr bool kAutoUpdate = false;
#endif

esp_err_t s_err;

int Number(nvs_handle_t nvs, const char *key, int configured)
{
    int32_t stored;
    const esp_err_t err = nvs_get_i32(nvs, key, &stored);
    if (err == ESP_OK && (kKeepStored || stored == configured)) {
        return stored;
    }
    if (err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND) {
        s_err = s_err == ESP_OK ? nvs_set_i32(nvs, key, configured) : s_err;
    } else {
        s_err = err;
    }
    return configured;
}

template <size_t N>
void Text(nvs_handle_t nvs, const char *key, const char *configured, char (&out)[N])
{
    size_t len = N;
    const esp_err_t err = nvs_get_str(nvs, key, out, &len);
    if (err == ESP_OK && (kKeepStored || strcmp(out, configured) == 0)) {
        return;
    }
    strlcpy(out, configured, N);
    if (s_err == ESP_OK) {
        s_err = nvs_set_str(nvs, key, out);
    }
}

} // namespace

esp_err_t Settings::Init()
{
    nvs_handle_t nvs;
    s_err = nvs_open("settings", NVS_READWRITE, &nvs);
    if (s_err != ESP_OK) {
        return s_err;
    }
    s_values.nfc_tx = Number(nvs, "nfc_tx", CONFIG_BRIDGE_NFC_TX_GPIO);
    s_values.nfc_rx = Number(nvs, "nfc_rx", CONFIG_BRIDGE_NFC_RX_GPIO);
    s_values.led = Number(nvs, "led", CONFIG_BRIDGE_LED_GPIO);
    s_values.pull_latch = Number(nvs, "latch", kPullLatch);
    s_values.nuki_min_rssi = Number(nvs, "min_rssi", CONFIG_BRIDGE_NUKI_MIN_RSSI);
    s_values.auto_update = Number(nvs, "auto_update", kAutoUpdate);
    s_values.standby_hours = Number(nvs, "standby_h", CONFIG_BRIDGE_STANDBY_HOURS);
    Text(nvs, "vendor", CONFIG_BRIDGE_VENDOR_NAME, s_values.vendor);
    Text(nvs, "product", CONFIG_BRIDGE_PRODUCT_NAME, s_values.product);
    Text(nvs, "syslog", CONFIG_BRIDGE_SYSLOG_HOST, s_values.syslog_host);
    if (s_err == ESP_OK) {
        s_err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    ESP_LOGI(TAG, "%s, %s %s, NFC on GPIO %u/%u, %s, updates %s, syslog to \"%s\"", kKeepStored ? "Release build" : "Own build",
             s_values.vendor, s_values.product, s_values.nfc_tx, s_values.nfc_rx, s_values.pull_latch ? "pulls the latch" : "only unlocks",
             s_values.auto_update ? "on" : "off", s_values.syslog_host);
    return s_err;
}

const Settings::Values &Settings::Get()
{
    return s_values;
}
