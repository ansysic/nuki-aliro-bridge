// Small PN532 driver for UART (HSU, 115200 baud).
#pragma once
#include "driver/uart.h"
#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t ic; // 0x32 for the PN532
    uint8_t version;
    uint8_t revision;
} pn532_firmware_t;

typedef struct {
    uint8_t uid[10];
    uint8_t uid_len;
    uint8_t atqa[2];
    uint8_t sak;
} pn532_tag_t;

esp_err_t pn532_uart_init(uart_port_t port, int tx_gpio, int rx_gpio);

// Wakes the module, configures it and reads its firmware version.
esp_err_t pn532_begin(pn532_firmware_t *fw);

// Sends a command and waits for ACK and response.
esp_err_t pn532_command(uint8_t cmd, const uint8_t *data, size_t len, uint8_t *resp,
                        size_t resp_size, size_t *resp_len, uint32_t timeout_ms);

// ESP_OK: tag found and selected. ESP_ERR_NOT_FOUND: none there. Anything else: module error.
// Call pn532_release() after a hit.
esp_err_t pn532_poll_type_a(pn532_tag_t *tag);
esp_err_t pn532_release(void);

// Sends a complete frame including CRC without expecting an answer (for ECP).
// Only call this right after a pn532_poll_type_a() without a hit.
// *status: 0x01 means sent, no answer. That is the normal case.
esp_err_t pn532_broadcast(const uint8_t *frame, size_t len, uint8_t *status);

esp_err_t pn532_read_register(uint16_t reg, uint8_t *value);

// true before talking to a selected device: longer timeouts and retries.
// false for polling and ECP, where usually nobody answers.
esp_err_t pn532_set_patient(bool patient);

// Exchanges an APDU of any length with the selected device.
// ESP_FAIL: radio error or device gone.
esp_err_t pn532_apdu(const uint8_t *apdu, size_t len, uint8_t *resp, size_t resp_size, size_t *resp_len);

// Switches the RF field. Polling turns it on by itself.
esp_err_t pn532_field(bool on);

// Puts the module to sleep until pn532_begin(). Any other traffic on the line wakes it, too.
esp_err_t pn532_power_down(void);

#ifdef __cplusplus
}
#endif
