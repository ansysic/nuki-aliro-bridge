#include "pn532_frame.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct { const uint8_t *p; size_t n, i; } src_t;
static bool rd(void *c, uint8_t *b) { src_t *s = c; if (s->i >= s->n) return false; *b = s->p[s->i++]; return true; }

static uint8_t cmd, data[PN532_MAX_RESPONSE];
static size_t len;
static src_t src;
static pn532_frame_type_t next(void) { return pn532_frame_read(rd, &src, &cmd, data, sizeof(data), &len); }
#define LOAD(...) static const uint8_t b[] = {__VA_ARGS__}; src = (src_t){b, sizeof(b), 0}

int main(void)
{
    uint8_t out[262];
    { // GetFirmwareVersion, example from the PN532 manual
        const uint8_t want[] = {0, 0, 0xFF, 2, 0xFE, 0xD4, 2, 0x2A, 0};
        assert(pn532_frame_build(2, NULL, 0, out, sizeof(out)) == sizeof(want) && !memcmp(out, want, sizeof(want)));
    }
    { // SAMConfiguration
        const uint8_t arg[] = {1, 0x14, 1}, want[] = {0, 0, 0xFF, 5, 0xFB, 0xD4, 0x14, 1, 0x14, 1, 2, 0};
        assert(pn532_frame_build(0x14, arg, 3, out, sizeof(out)) == sizeof(want) && !memcmp(out, want, sizeof(want)));
    }
    { // noise, ACK, then a response with firmware 1.6
        LOAD(0x55, 0xFF, 0, 0, 0xFF, 0, 0xFF, 0, 0, 0, 0xFF, 6, 0xFA, 0xD5, 3, 0x32, 1, 6, 7, 0xE8, 0);
        assert(next() == PN532_FRAME_ACK);
        assert(next() == PN532_FRAME_DATA && cmd == 3 && len == 4 && data[0] == 0x32 && data[1] == 1 && data[2] == 6);
        assert(next() == PN532_FRAME_TIMEOUT);
    }
    { LOAD(0, 0, 0xFF, 6, 0xFA, 0xD5, 3, 0x32, 1, 6, 7, 0xE9, 0); assert(next() == PN532_FRAME_INVALID); }
    { LOAD(0, 0, 0xFF, 6, 0xFB, 0xD5, 3); assert(next() == PN532_FRAME_INVALID); }
    { LOAD(0, 0, 0xFF, 1, 0xFF, 0x7F, 0x81, 0); assert(next() == PN532_FRAME_ERROR); }
    { LOAD(0, 0, 0xFF, 0xFF, 0, 0); assert(next() == PN532_FRAME_NACK); }
    { LOAD(0, 0, 0xFF, 6, 0xFA, 0xD5, 3); assert(next() == PN532_FRAME_TIMEOUT); }
    { // largest payload, one more byte is rejected
        uint8_t big[254] = {0};
        assert(pn532_frame_build(0x42, big, 253, out, sizeof(out)) == 262);
        assert(pn532_frame_build(0x42, big, 254, out, sizeof(out)) == 0);
    }
    { // extended frame: status plus 258 bytes, like a full iPhone response
        uint8_t f[300] = {0, 0, 0xFF, 0xFF, 0xFF, 0x01, 0x05, 0xFA, 0xD5, 0x41, 0x00};
        uint8_t sum = (uint8_t)(0xD5 + 0x41);
        for (int i = 0; i < 258; i++) { f[11 + i] = (uint8_t)i; sum = (uint8_t)(sum + i); }
        f[269] = (uint8_t)(0x100 - sum);
        src = (src_t){f, 271, 0};
        assert(next() == PN532_FRAME_DATA && cmd == 0x41 && len == 259 && data[1] == 0 && data[258] == 1);
        f[7] = 0xFB; // bad length checksum
        src = (src_t){f, 271, 0};
        assert(next() == PN532_FRAME_INVALID);
    }
    { LOAD(0, 0, 0xFF, 0xFF, 0xFF, 0x7F, 0xFF, 0x82); assert(next() == PN532_FRAME_INVALID); }
    puts("All frame tests passed");
}
