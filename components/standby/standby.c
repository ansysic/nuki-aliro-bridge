#include "standby.h"

#include <driver/gpio.h>
#include <driver/usb_serial_jtag.h>
#include <esp_attr.h>
#include <esp_check.h>
#include <esp_event.h>
#include <esp_netif.h>
#include <esp_sleep.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "remote_log.h"
#include "standby_logic.h"

#define TICK_S       10
#define CHECK_S      600        // during standby: look for power this often
#define HOST_WAIT_MS 2000       // a USB host needs a moment to notice the device
#define WIFI_WAIT_MS 15000
#define WIFI_TRIES   2
#define MIN_UP_US    (300 * 1000000LL) // after every start the door can be opened for a while
#define MAGIC        0x57424332 // change it together with standby_state_t

static const char *TAG = "standby";

// Survives restarts and deep sleep, but not a power-on
static RTC_NOINIT_ATTR struct {
    uint32_t magic;
    standby_state_t state;
} s_kept;

static standby_config_t s_cfg;

static bool wait_for_host(void)
{
    vTaskDelay(pdMS_TO_TICKS(100)); // the driver reports a connection until it knows better
    for (int ms = 0; ms < HOST_WAIT_MS; ms += 50) {
        if (usb_serial_jtag_is_connected()) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    return false;
}

static volatile int s_failed_tries;
static volatile bool s_connected;

static void on_connected(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    s_connected = true;
}

static void on_disconnected(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (++s_failed_tries < WIFI_TRIES) {
        esp_wifi_connect();
    }
}

// Not esp_wifi_sta_get_ap_info(): that already succeeds while an access point is refusing the bridge
static bool wifi_connected(void)
{
    esp_netif_t *wifi = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    return wifi && esp_netif_is_netif_up(wifi);
}

// Uses the network that Matter has stored. Errors go to *found as well: better awake
// with an empty battery than asleep without a way back.
static esp_err_t look_for_wifi(bool *found)
{
    *found = true;
    const wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "event loop");
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init), TAG, "Wi-Fi");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_disconnected, NULL), TAG,
                        "event");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_CONNECTED, on_connected, NULL), TAG,
                        "event");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "mode");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "start");
    ESP_RETURN_ON_ERROR(esp_wifi_connect(), TAG, "connect");
    *found = false;
    for (int ms = 0; ms < WIFI_WAIT_MS && !*found && s_failed_tries < WIFI_TRIES; ms += 100) {
        vTaskDelay(pdMS_TO_TICKS(100));
        *found = s_connected;
    }
    return ESP_OK;
}

void standby_check(const standby_config_t *config)
{
    if (s_kept.magic != MAGIC || esp_reset_reason() == ESP_RST_POWERON) {
        s_kept.state = (standby_state_t){0};
        s_kept.magic = MAGIC;
    }
    if (s_kept.state.asleep && config->hours && !wait_for_host()) {
        bool found;
        look_for_wifi(&found);
        if (found) {
            s_kept.state.asleep = false;
            esp_restart(); // Matter wants to start Wi-Fi itself
        }
        esp_wifi_stop();
        s_kept.state.gone_s += CHECK_S;
        s_kept.state.sleeps++;
        ESP_ERROR_CHECK(esp_sleep_enable_timer_wakeup(CHECK_S * 1000000ULL));
        esp_deep_sleep_start();
    }
    s_kept.state.asleep = false;
    gpio_hold_dis(config->nfc_tx_gpio);
}

static void enter(void)
{
    REPORT_W(TAG, "No power for %u h, going to standby, keys do not work until Wi-Fi or USB is back",
             (unsigned)(s_kept.state.gone_s / 3600));
    if (!s_cfg.sleep_nfc()) {
        ESP_LOGW(TAG, "NFC module does not confirm standby");
    }
    while (!s_cfg.idle()) { // somebody came just before the module went to sleep
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    gpio_hold_en(s_cfg.nfc_tx_gpio);
    s_kept.state.asleep = true;
    // Wi-Fi and Bluetooth have to be off for deep sleep. A restart does that reliably,
    // standby_check() then continues.
    esp_restart();
}

static void task(void *arg)
{
    const uint32_t limit_s = s_cfg.hours * 3600;
    standby_state_t *s = &s_kept.state;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(TICK_S * 1000));
        const bool idle = esp_timer_get_time() > MIN_UP_US && s_cfg.idle();
        switch (standby_tick(s, wifi_connected() || usb_serial_jtag_is_connected(), TICK_S, limit_s, idle)) {
        case STANDBY_NO_SIGNAL:
            REPORT_W(TAG, "Neither Wi-Fi nor USB host since power-on, standby stays off");
            break;
        case STANDBY_LOST:
            REPORT_W(TAG, "Wi-Fi and USB host gone, probably a power failure, standby after %u h", (unsigned)s_cfg.hours);
            break;
        case STANDBY_BACK:
            REPORT_I(TAG, "Power signal back after %u h %u min, of that %u min in standby",
                     (unsigned)(s->gone_s / 3600), (unsigned)(s->gone_s / 60 % 60), (unsigned)(s->sleeps * CHECK_S / 60));
            standby_reset(s);
            break;
        case STANDBY_SLEEP: enter(); break;
        case STANDBY_NONE: break;
        }
    }
}

esp_err_t standby_start(const standby_config_t *config)
{
    if (!config->hours) {
        return ESP_OK;
    }
    s_cfg = *config;
    return xTaskCreate(task, "standby", 3584, NULL, 1, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
