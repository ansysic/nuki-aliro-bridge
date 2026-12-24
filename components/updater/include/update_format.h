// Update file: 64 bytes Ed25519 signature, followed by the firmware image.
// No hardware access, testable on the host.
#pragma once
#include <sodium.h>
#include <stdbool.h>
#include <stdint.h>

#define UPDATE_SIGNATURE_SIZE crypto_sign_BYTES

// true if offered is a higher version than current. Both must have the form 1.2.3.
bool update_is_newer(const char *offered, const char *current);

// Checks the signature for the SHA-256 of the image. key_hex: public key, 64 hex digits.
bool update_verify(const uint8_t signature[UPDATE_SIGNATURE_SIZE], const uint8_t image_sha256[32], const char *key_hex);
