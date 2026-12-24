// PN532 frame format. No hardware access, testable on the host.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PN532_MAX_DATA     253 // largest payload to the module, without direction byte and command code
#define PN532_MAX_RESPONSE 263 // largest payload from the module (extended frame)

typedef enum {
    PN532_FRAME_DATA,    // valid response
    PN532_FRAME_ACK,
    PN532_FRAME_NACK,
    PN532_FRAME_ERROR,   // module rejected the command
    PN532_FRAME_TIMEOUT,
    PN532_FRAME_INVALID, // bad checksum or structure
} pn532_frame_type_t;

// Reads exactly one byte. false means timeout.
typedef bool (*pn532_read_byte_fn)(void *ctx, uint8_t *byte);

// Returns the frame length, 0 if the buffer is too small or there is too much data.
size_t pn532_frame_build(uint8_t cmd, const uint8_t *data, size_t len, uint8_t *out, size_t out_size);

// For PN532_FRAME_DATA: *cmd is the response code, data/len the payload.
pn532_frame_type_t pn532_frame_read(pn532_read_byte_fn read, void *ctx, uint8_t *cmd,
                                    uint8_t *data, size_t data_size, size_t *len);
