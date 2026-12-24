// Splits long APDUs for InDataExchange. No hardware access, testable on the host.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PN532_CHUNK 240 // payload per part, always fits a normal frame

typedef enum {
    PN532_CHAIN_OK,
    PN532_CHAIN_MODULE,  // connection to the module failed
    PN532_CHAIN_RADIO,   // radio error, *status holds the code
    PN532_CHAIN_TOO_BIG, // response does not fit the buffer
    PN532_CHAIN_INVALID, // malformed response
} pn532_chain_result_t;

// Runs one InDataExchange. false: the module did not answer properly.
typedef bool (*pn532_step_fn)(void *ctx, const uint8_t *out, size_t out_len,
                              uint8_t *in, size_t in_size, size_t *in_len);

pn532_chain_result_t pn532_chain_exchange(pn532_step_fn step, void *ctx, const uint8_t *apdu, size_t len,
                                          uint8_t *resp, size_t resp_size, size_t *resp_len, uint8_t *status);
