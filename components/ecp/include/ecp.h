// Apple ECP: a short NFC broadcast that tells an iPhone what kind of reader this is.
// Format: https://github.com/kormax/apple-enhanced-contactless-polling
#pragma once
#include <stddef.h>
#include <stdint.h>

#define ECP_READER_ID_LEN 8
#define ECP_MAX_FRAME     18

typedef enum {
    ECP_IGNORE,   // iPhone should not react
    ECP_PAYMENT,  // like a payment terminal, brings up the Wallet
    ECP_NAMEDROP, // triggers the NameDrop animation, for testing only
    ECP_ALIRO,    // door lock, Aliro over Matter
    ECP_HOME_KEY, // door lock, Apple Home Key over HomeKit
} ecp_type_t;

// ISO 14443-3 CRC_A, sent low byte first.
uint16_t ecp_crc_a(const uint8_t *data, size_t len);

// Builds the frame including its CRC. Only the door lock types need reader_id.
size_t ecp_build(ecp_type_t type, const uint8_t reader_id[ECP_READER_ID_LEN], uint8_t out[ECP_MAX_FRAME]);
