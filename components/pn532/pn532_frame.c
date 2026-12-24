#include "pn532_frame.h"

#include <string.h>

#define HOST_TO_PN532 0xD4
#define PN532_TO_HOST 0xD5

size_t pn532_frame_build(uint8_t cmd, const uint8_t *data, size_t len, uint8_t *out, size_t out_size)
{
    if (len > PN532_MAX_DATA || out_size < len + 9) {
        return 0;
    }
    const uint8_t frame_len = (uint8_t)(len + 2);
    size_t n = 0;
    out[n++] = 0x00;
    out[n++] = 0x00;
    out[n++] = 0xFF;
    out[n++] = frame_len;
    out[n++] = (uint8_t)(0x100 - frame_len);
    out[n++] = HOST_TO_PN532;
    out[n++] = cmd;
    uint8_t sum = (uint8_t)(HOST_TO_PN532 + cmd);
    for (size_t i = 0; i < len; i++) {
        out[n++] = data[i];
        sum = (uint8_t)(sum + data[i]);
    }
    out[n++] = (uint8_t)(0x100 - sum);
    out[n++] = 0x00;
    return n;
}

pn532_frame_type_t pn532_frame_read(pn532_read_byte_fn read, void *ctx, uint8_t *cmd,
                                    uint8_t *data, size_t data_size, size_t *len)
{
    // Find the start code 00 FF, skip everything before it
    uint8_t prev = 0xFF, b;
    for (;;) {
        if (!read(ctx, &b)) {
            return PN532_FRAME_TIMEOUT;
        }
        if (prev == 0x00 && b == 0xFF) {
            break;
        }
        prev = b;
    }

    uint8_t first, second;
    if (!read(ctx, &first) || !read(ctx, &second)) {
        return PN532_FRAME_TIMEOUT;
    }
    if (first == 0x00 && second == 0xFF) {
        return PN532_FRAME_ACK;
    }
    if (first == 0xFF && second == 0x00) {
        return PN532_FRAME_NACK;
    }
    size_t flen = first;
    if (first == 0xFF && second == 0xFF) {
        // Extended frame: two length bytes, for 256 bytes of content and more
        uint8_t high, low, lcs;
        if (!read(ctx, &high) || !read(ctx, &low) || !read(ctx, &lcs)) {
            return PN532_FRAME_TIMEOUT;
        }
        if ((uint8_t)(high + low + lcs) != 0) {
            return PN532_FRAME_INVALID;
        }
        flen = ((size_t)high << 8) | low;
    } else if ((uint8_t)(first + second) != 0) {
        return PN532_FRAME_INVALID;
    }
    uint8_t body[PN532_MAX_RESPONSE + 2];
    if (flen == 0 || flen > sizeof(body)) {
        return PN532_FRAME_INVALID;
    }

    uint8_t sum = 0;
    for (size_t i = 0; i < flen; i++) {
        if (!read(ctx, &body[i])) {
            return PN532_FRAME_TIMEOUT;
        }
        sum = (uint8_t)(sum + body[i]);
    }
    uint8_t dcs;
    if (!read(ctx, &dcs)) {
        return PN532_FRAME_TIMEOUT;
    }
    if ((uint8_t)(sum + dcs) != 0) {
        return PN532_FRAME_INVALID;
    }
    if (flen == 1 && body[0] == 0x7F) {
        return PN532_FRAME_ERROR;
    }
    if (flen < 2 || body[0] != PN532_TO_HOST || flen - 2 > data_size) {
        return PN532_FRAME_INVALID;
    }
    *cmd = body[1];
    *len = flen - 2;
    memcpy(data, body + 2, *len);
    return PN532_FRAME_DATA;
}
