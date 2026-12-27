#include "pn532.h"

#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "pn532_chain.h"
#include "pn532_frame.h"
#include <string.h>

#define CMD_GET_FIRMWARE   0x02
#define CMD_READ_REGISTER  0x06
#define CMD_WRITE_REGISTER 0x08
#define CMD_SAM_CONFIG     0x14
#define CMD_POWER_DOWN     0x16
#define CMD_RF_CONFIG      0x32
#define CMD_DATA_EXCHANGE  0x40
#define CMD_COMM_THRU      0x42
#define CMD_LIST_TARGET    0x4A
#define CMD_RELEASE        0x52
#define ACK_TIMEOUT_MS     50

static const char *TAG = "pn532";
static uart_port_t s_port;

static bool read_byte(void *ctx, uint8_t *byte)
{
    const int64_t left_us = *(const int64_t *)ctx - esp_timer_get_time();
    if (left_us <= 0) {
        return false;
    }
    return uart_read_bytes(s_port, byte, 1, pdMS_TO_TICKS(left_us / 1000) + 1) == 1;
}

esp_err_t pn532_uart_init(uart_port_t port, int tx_gpio, int rx_gpio)
{
    const uart_config_t cfg = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    s_port = port;
    ESP_RETURN_ON_ERROR(uart_driver_install(port, 1024, 0, 0, NULL, 0), TAG, "UART driver");
    ESP_RETURN_ON_ERROR(uart_param_config(port, &cfg), TAG, "UART config");
    return uart_set_pin(port, tx_gpio, rx_gpio, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
}

esp_err_t pn532_command(uint8_t cmd, const uint8_t *data, size_t len, uint8_t *resp,
                        size_t resp_size, size_t *resp_len, uint32_t timeout_ms)
{
    uint8_t frame[PN532_MAX_DATA + 9];
    const size_t n = pn532_frame_build(cmd, data, len, frame, sizeof(frame));
    if (n == 0) {
        return ESP_ERR_INVALID_SIZE;
    }
    uart_flush_input(s_port);
    if (uart_write_bytes(s_port, frame, n) != (int)n) {
        return ESP_FAIL;
    }
    ESP_RETURN_ON_ERROR(uart_wait_tx_done(s_port, pdMS_TO_TICKS(100)), TAG, "send");

    uint8_t code = 0;
    size_t got = 0;
    int64_t deadline = esp_timer_get_time() + ACK_TIMEOUT_MS * 1000LL;
    pn532_frame_type_t type = pn532_frame_read(read_byte, &deadline, &code, resp, resp_size, &got);
    if (type != PN532_FRAME_ACK) {
        return type == PN532_FRAME_TIMEOUT ? ESP_ERR_TIMEOUT : ESP_ERR_INVALID_RESPONSE;
    }

    deadline = esp_timer_get_time() + timeout_ms * 1000LL;
    type = pn532_frame_read(read_byte, &deadline, &code, resp, resp_size, &got);
    if (type == PN532_FRAME_TIMEOUT) {
        // An ACK from the host aborts the running command
        static const uint8_t ack[] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};
        uart_write_bytes(s_port, ack, sizeof(ack));
        return ESP_ERR_TIMEOUT;
    }
    if (type != PN532_FRAME_DATA || code != (uint8_t)(cmd + 1)) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    if (resp_len) {
        *resp_len = got;
    }
    return ESP_OK;
}

esp_err_t pn532_begin(pn532_firmware_t *fw)
{
    // On UART the PN532 sleeps after power-up, 0x55 wakes it. SAMConfiguration
    // must follow without a gap: after a cold start the module otherwise never
    // answers (measured with a 5 ms gap, firmware 1.6).
    static const uint8_t wake[16] = {0x55, 0x55};
    static const uint8_t sam[] = {0x01, 0x14, 0x01};      // normal mode, no SAM
    static const uint8_t retries[] = {0x05, 0xFF, 0x01, 0x00}; // one attempt per poll, required for ECP
    uint8_t resp[16];
    size_t len = 0;

    uart_write_bytes(s_port, wake, sizeof(wake));
    esp_err_t err = pn532_command(CMD_SAM_CONFIG, sam, sizeof(sam), resp, sizeof(resp), &len, 200);
    if (err != ESP_OK) {
        return err;
    }
    err = pn532_command(CMD_GET_FIRMWARE, NULL, 0, resp, sizeof(resp), &len, 200);
    if (err != ESP_OK) {
        return err;
    }
    if (len < 4) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    fw->ic = resp[0];
    fw->version = resp[1];
    fw->revision = resp[2];
    return pn532_command(CMD_RF_CONFIG, retries, sizeof(retries), resp, sizeof(resp), &len, 200);
}

esp_err_t pn532_poll_type_a(pn532_tag_t *tag)
{
    static const uint8_t args[] = {0x01, 0x00}; // one tag, 106 kbit/s type A
    uint8_t r[PN532_MAX_DATA];
    size_t len = 0;
    const esp_err_t err = pn532_command(CMD_LIST_TARGET, args, sizeof(args), r, sizeof(r), &len, 1000);
    if (err != ESP_OK) {
        return err;
    }
    if (len < 1) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    if (r[0] == 0) {
        return ESP_ERR_NOT_FOUND;
    }
    // count, number, ATQA (2), SAK, UID length, UID, optional ATS
    if (len < 6 || r[5] > sizeof(tag->uid) || len < 6u + r[5]) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    memcpy(tag->atqa, &r[2], 2);
    tag->sak = r[4];
    tag->uid_len = r[5];
    memcpy(tag->uid, &r[6], tag->uid_len);
    return ESP_OK;
}

esp_err_t pn532_release(void)
{
    static const uint8_t all[] = {0x00};
    uint8_t r[4];
    size_t len = 0;
    return pn532_command(CMD_RELEASE, all, sizeof(all), r, sizeof(r), &len, 200);
}

esp_err_t pn532_read_register(uint16_t reg, uint8_t *value)
{
    const uint8_t addr[] = {(uint8_t)(reg >> 8), (uint8_t)reg};
    uint8_t r[4];
    size_t n = 0;
    const esp_err_t err = pn532_command(CMD_READ_REGISTER, addr, sizeof(addr), r, sizeof(r), &n, 100);
    if (err == ESP_OK && n < 1) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    *value = r[0];
    return err;
}

esp_err_t pn532_broadcast(const uint8_t *frame, size_t len, uint8_t *status)
{
    // Polling ends with a 7-bit frame. CIU_BitFraming (0x633D) = 0 switches
    // back to whole bytes.
    static const uint8_t whole_bytes[] = {0x63, 0x3D, 0x00};
    uint8_t r[PN532_MAX_DATA];
    size_t n = 0;
    esp_err_t err = pn532_command(CMD_WRITE_REGISTER, whole_bytes, sizeof(whole_bytes), r, sizeof(r), &n, 100);
    if (err != ESP_OK) {
        return err;
    }
    err = pn532_command(CMD_COMM_THRU, frame, len, r, sizeof(r), &n, 300);
    if (err == ESP_OK && n < 1) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    *status = r[0] & 0x3F;
    return err;
}

typedef struct {
    esp_err_t err;
} apdu_ctx_t;

static bool exchange_step(void *ctx, const uint8_t *out, size_t out_len, uint8_t *in, size_t in_size, size_t *in_len)
{
    apdu_ctx_t *c = ctx;
    c->err = pn532_command(CMD_DATA_EXCHANGE, out, out_len, in, in_size, in_len, 3000);
    return c->err == ESP_OK;
}

esp_err_t pn532_apdu(const uint8_t *apdu, size_t len, uint8_t *resp, size_t resp_size, size_t *resp_len)
{
    apdu_ctx_t ctx = {ESP_OK};
    uint8_t status = 0;
    switch (pn532_chain_exchange(exchange_step, &ctx, apdu, len, resp, resp_size, resp_len, &status)) {
    case PN532_CHAIN_OK: return ESP_OK;
    case PN532_CHAIN_MODULE: return ctx.err;
    case PN532_CHAIN_TOO_BIG: return ESP_ERR_INVALID_SIZE;
    case PN532_CHAIN_RADIO: ESP_LOGW(TAG, "Radio error 0x%02X", status); return ESP_FAIL;
    default: return ESP_ERR_INVALID_RESPONSE;
    }
}

static esp_err_t rf_config(const uint8_t *item, size_t len)
{
    uint8_t r[4];
    size_t n = 0;
    return pn532_command(CMD_RF_CONFIG, item, len, r, sizeof(r), &n, 200);
}

esp_err_t pn532_set_patient(bool patient)
{
    // Timeout: 0x0C = 205 ms, 0x08 = 12.8 ms
    const uint8_t timing[] = {0x02, 0x00, 0x0B, patient ? 0x0C : 0x08};
    const uint8_t retries[] = {0x04, patient ? 3 : 0};
    const esp_err_t err = rf_config(timing, sizeof(timing));
    return err == ESP_OK ? rf_config(retries, sizeof(retries)) : err;
}

esp_err_t pn532_field(bool on)
{
    const uint8_t item[] = {0x01, on ? 0x01 : 0x00};
    return rf_config(item, sizeof(item));
}

esp_err_t pn532_power_down(void)
{
    const uint8_t wake_on[] = {0x10}; // only the serial port wakes it
    uint8_t r[4];
    size_t n = 0;
    const esp_err_t err = pn532_command(CMD_POWER_DOWN, wake_on, sizeof(wake_on), r, sizeof(r), &n, 200);
    if (err != ESP_OK) {
        return err;
    }
    return n >= 1 && (r[0] & 0x3F) == 0 ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}
