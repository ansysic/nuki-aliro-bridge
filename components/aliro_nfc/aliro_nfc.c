#include "aliro_nfc.h"

#include "ecp.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "pn532.h"
#include "remote_log.h"
#include <string.h>

#define MODULE_RETRY_US   2000000 // module unreachable: next start attempt
#define TAP_RETRY_US       300000 // pause after a failed conversation
#define TAP_RETRIES             4 // after that the device has to leave first
#define PROBE_INTERVAL_US  200000
// The RF field badly disturbs the Wi-Fi of the ESP32: with the field permanently on,
// about 90 % of all packets are lost. So poll briefly and switch it off in between.
#define QUIET_US           200000
#define ROUNDS                  3 // polls each time the field is on
#define FIELD_SETTLE_MS        10 // a device needs 5 ms after the field comes on
#define ABSENT_US          600000 // silent for this long means the device is gone
#define MAX_BUS_ERRORS          3

static const char *TAG = "aliro_nfc";

static volatile enum { DOWN, READY, ACTIVE, WAIT_REMOVAL } s_state;
static volatile enum { AWAKE, REQUESTED, ASLEEP, FAILED } s_sleep;
static bool s_broken;       // conversation broke off
static bool s_down_logged;
static int s_bus_errors;
static int s_failed_taps;
static int64_t s_next_us;   // do nothing before this
static int64_t s_absent_since_us;
static int64_t s_last_seen_us;

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t s_group[ECP_READER_ID_LEN];
static bool s_has_group;

esp_err_t aliro_nfc_init(uart_port_t port, int tx_gpio, int rx_gpio)
{
    s_state = DOWN;
    return pn532_uart_init(port, tx_gpio, rx_gpio);
}

void aliro_nfc_set_group(const uint8_t *id)
{
    portENTER_CRITICAL(&s_mux);
    s_has_group = id != NULL;
    if (id) {
        memcpy(s_group, id, sizeof(s_group));
    }
    portEXIT_CRITICAL(&s_mux);
    ESP_LOGI(TAG, "%s", id ? "Reader identifier set, calling iPhones" : "No reader identifier, RF field stays off");
}

static bool get_group(uint8_t out[ECP_READER_ID_LEN])
{
    portENTER_CRITICAL(&s_mux);
    const bool has = s_has_group;
    memcpy(out, s_group, sizeof(s_group));
    portEXIT_CRITICAL(&s_mux);
    return has;
}

// Counts module errors. After a few in a row the module is restarted.
static bool bus_ok(esp_err_t err)
{
    if (err == ESP_OK) {
        s_bus_errors = 0;
        return true;
    }
    if (++s_bus_errors >= MAX_BUS_ERRORS) {
        REPORT_W(TAG, "NFC module stopped answering (%s), restarting it", esp_err_to_name(err));
        s_bus_errors = 0;
        s_state = DOWN;
        s_next_us = 0;
    }
    return false;
}

static void start_module(void)
{
    pn532_firmware_t fw;
    esp_err_t err = pn532_begin(&fw);
    if (err == ESP_OK) {
        err = pn532_set_patient(false);
    }
    if (err == ESP_OK) {
        err = pn532_field(false);
    }
    if (err != ESP_OK) {
        if (!s_down_logged) {
            REPORT_E(TAG, "NFC module not reachable (%s), retrying", esp_err_to_name(err));
            s_down_logged = true;
        }
        s_next_us = esp_timer_get_time() + MODULE_RETRY_US;
        return;
    }
    REPORT_I(TAG, "NFC module ready, firmware %u.%u", fw.version, fw.revision);
    s_down_logged = false;
    s_bus_errors = 0;
    s_state = READY;
}

// The field goes off after every attempt. A selected or sleeping device would not
// answer otherwise and look as if it were gone.
static void probe_removal(void)
{
    pn532_tag_t tag;
    if (!bus_ok(pn532_field(true))) {
        s_absent_since_us = 0;
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(FIELD_SETTLE_MS));
    const esp_err_t err = pn532_poll_type_a(&tag);
    if (err == ESP_OK || err == ESP_ERR_NOT_FOUND) {
        pn532_field(false);
    }
    const int64_t now = esp_timer_get_time();
    s_next_us = now + PROBE_INTERVAL_US;
    if (err != ESP_ERR_NOT_FOUND) {
        s_absent_since_us = 0;
        bus_ok(err);
        return;
    }
    s_bus_errors = 0;
    if (s_absent_since_us == 0) {
        s_absent_since_us = now;
    } else if (now - s_absent_since_us >= ABSENT_US) {
        ESP_LOGI(TAG, "Device gone, ready");
        s_failed_taps = 0;
        s_state = READY;
    }
}

// Turns the field on, polls a few times and calls the iPhone in between.
// On ESP_OK the field stays on for the conversation.
static esp_err_t search(const uint8_t group[ECP_READER_ID_LEN], pn532_tag_t *tag)
{
    uint8_t frame[ECP_MAX_FRAME], status;
    const size_t len = ecp_build(ECP_ALIRO, group, frame);
    esp_err_t err = pn532_field(true);
    for (int i = 0; err == ESP_OK && i < ROUNDS; i++) {
        vTaskDelay(pdMS_TO_TICKS(FIELD_SETTLE_MS));
        err = pn532_poll_type_a(tag);
        if (err != ESP_ERR_NOT_FOUND) {
            return err;
        }
        err = pn532_broadcast(frame, len, &status);
    }
    if (err == ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(FIELD_SETTLE_MS)); // answer to the last call
        err = pn532_poll_type_a(tag);
    }
    if (err == ESP_ERR_NOT_FOUND) {
        const esp_err_t off = pn532_field(false);
        return off == ESP_OK ? ESP_ERR_NOT_FOUND : off;
    }
    return err;
}

bool aliro_nfc_ready(void) { return s_state != DOWN; }

bool aliro_nfc_sleep(void)
{
    s_sleep = REQUESTED;
    for (int i = 0; i < 50 && s_sleep == REQUESTED; i++) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return s_sleep == ASLEEP;
}

static void go_to_sleep(void)
{
    esp_err_t err = ESP_FAIL;
    for (int i = 0; i < 3 && err != ESP_OK; i++) {
        pn532_field(false);
        err = pn532_power_down();
    }
    s_sleep = err == ESP_OK ? ASLEEP : FAILED;
}

bool aliro_nfc_poll(void)
{
    uint8_t group[ECP_READER_ID_LEN];
    if (s_sleep != AWAKE) {
        if (s_sleep == REQUESTED) {
            go_to_sleep();
        }
        return false;
    }
    if (esp_timer_get_time() < s_next_us) {
        return false;
    }
    if (s_state == DOWN) {
        start_module();
        return false;
    }
    if (s_state == WAIT_REMOVAL) {
        probe_removal();
        return false;
    }
    if (s_state == ACTIVE) {
        return true;
    }
    if (!get_group(group)) {
        return false;
    }

    pn532_tag_t tag;
    const esp_err_t err = search(group, &tag);
    if (err == ESP_ERR_NOT_FOUND) {
        s_bus_errors = 0;
        s_next_us = esp_timer_get_time() + QUIET_US;
        if (s_failed_taps && esp_timer_get_time() - s_last_seen_us > 2 * TAP_RETRY_US + ABSENT_US) {
            s_failed_taps = 0;
        }
        return false;
    }
    if (!bus_ok(err)) {
        pn532_field(false);
        return false;
    }
    s_last_seen_us = esp_timer_get_time();
    if (!(tag.sak & 0x20)) { // plain card, cannot do Aliro
        pn532_release();
        bus_ok(pn532_field(false));
        s_next_us = s_last_seen_us + TAP_RETRY_US;
        return false;
    }
    if (!bus_ok(pn532_set_patient(true))) {
        pn532_field(false);
        return false;
    }
    ESP_LOGI(TAG, "Device detected (SAK %02X)", tag.sak);
    s_broken = false;
    s_state = ACTIVE;
    return true;
}

esp_err_t aliro_nfc_exchange(const uint8_t *cmd, size_t cmd_len, uint8_t *resp, size_t *resp_len)
{
    if (!cmd || !resp || !resp_len || cmd_len == 0 || *resp_len == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_state != ACTIVE || s_broken) {
        *resp_len = 0;
        return ESP_ERR_INVALID_STATE;
    }
    const size_t capacity = *resp_len;
    const int64_t start = esp_timer_get_time();
    const esp_err_t err = pn532_apdu(cmd, cmd_len, resp, capacity, resp_len);
    const int ms = (int)((esp_timer_get_time() - start) / 1000);
    if (err != ESP_OK) {
        *resp_len = 0;
        s_broken = true;
        ESP_LOGW(TAG, "Command %02X broke off after %d ms: %s", cmd_len > 1 ? cmd[1] : 0, ms, esp_err_to_name(err));
        return err;
    }
    // Command, lengths and status word only, no contents
    if (*resp_len >= 2) {
        ESP_LOGI(TAG, "Command %02X: %u -> %u bytes, %02X%02X, %d ms", cmd_len > 1 ? cmd[1] : 0, (unsigned)cmd_len,
                 (unsigned)*resp_len, resp[*resp_len - 2], resp[*resp_len - 1], ms);
    }
    return ESP_OK;
}

bool aliro_nfc_finish(bool accepted)
{
    if (s_state != ACTIVE) {
        return false;
    }
    pn532_release();
    s_state = READY;
    s_last_seen_us = esp_timer_get_time();
    s_next_us = s_last_seen_us + TAP_RETRY_US;
    const bool again = !accepted && ++s_failed_taps < TAP_RETRIES;
    if (!again) {
        s_absent_since_us = 0;
        s_state = WAIT_REMOVAL;
    }
    // May set the state to DOWN, so do it last
    if (bus_ok(pn532_field(false))) {
        bus_ok(pn532_set_patient(false));
    }
    return again;
}
