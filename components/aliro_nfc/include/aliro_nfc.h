// Connects the PN532 to the Aliro library: calls the iPhone with ECP, selects it
// and exchanges messages. Does not verify any credentials itself.
// Call everything except aliro_nfc_set_group() from one task only.
#pragma once
#include "driver/uart.h"
#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Only opens the port. The module is started by the first poll.
esp_err_t aliro_nfc_init(uart_port_t port, int tx_gpio, int rx_gpio);

// Reader identifier from Apple Home (first 8 bytes of the group identifier) or NULL.
// Without an identifier the RF field stays off.
void aliro_nfc_set_group(const uint8_t *id);

// true while the module answers. May be called from any task.
bool aliro_nfc_ready(void);

// Puts the module to sleep until the next restart. Call from any task except the polling
// one, waits up to 5 seconds for it. false: the module did not confirm.
bool aliro_nfc_sleep(void);

// Polls once. true: device selected, aliro_nfc_exchange() is possible.
// Always call aliro_nfc_finish() afterwards.
bool aliro_nfc_poll(void);

// Exchanges one APDU. *resp_len: buffer size on entry, response length on return.
// After an error the conversation is over.
esp_err_t aliro_nfc_exchange(const uint8_t *cmd, size_t cmd_len, uint8_t *resp, size_t *resp_len);

// Ends the conversation. After a success the device has to leave first, after a
// failure a few more attempts follow. true: there will be another attempt.
bool aliro_nfc_finish(bool accepted);

#ifdef __cplusplus
}
#endif
