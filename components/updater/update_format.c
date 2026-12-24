#include "update_format.h"

#include <string.h>

// Keeps a signature from being valid for anything but an update. Same text in tools/release.py
static const char CONTEXT[] = "nuki-aliro-bridge update 1";

static bool parse(const char *s, uint32_t v[3])
{
    for (int i = 0; i < 3; i++) {
        if (*s < '0' || *s > '9') {
            return false;
        }
        v[i] = 0;
        for (int digits = 0; *s >= '0' && *s <= '9'; s++) {
            if (++digits > 6) {
                return false;
            }
            v[i] = v[i] * 10 + (uint32_t)(*s - '0');
        }
        if (*s != (i < 2 ? '.' : '\0')) {
            return false;
        }
        s++;
    }
    return true;
}

bool update_is_newer(const char *offered, const char *current)
{
    uint32_t a[3], b[3];
    if (!parse(offered, a) || !parse(current, b)) {
        return false;
    }
    for (int i = 0; i < 3; i++) {
        if (a[i] != b[i]) {
            return a[i] > b[i];
        }
    }
    return false;
}

bool update_verify(const uint8_t signature[UPDATE_SIGNATURE_SIZE], const uint8_t image_sha256[32], const char *key_hex)
{
    uint8_t key[crypto_sign_PUBLICKEYBYTES], message[sizeof(CONTEXT) - 1 + 32];
    size_t len = 0;
    if (sodium_hex2bin(key, sizeof(key), key_hex, strlen(key_hex), NULL, &len, NULL) != 0 || len != sizeof(key)) {
        return false;
    }
    memcpy(message, CONTEXT, sizeof(CONTEXT) - 1);
    memcpy(message + sizeof(CONTEXT) - 1, image_sha256, 32);
    return crypto_sign_verify_detached(signature, message, sizeof(message), key) == 0;
}
