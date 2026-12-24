#include "pn532_chain.h"

#include "pn532_frame.h"
#include <string.h>

#define TARGET     0x01 // first selected device
#define MORE       0x40 // in the target byte and the status: more data follows
#define ERROR_MASK 0x3F

pn532_chain_result_t pn532_chain_exchange(pn532_step_fn step, void *ctx, const uint8_t *apdu, size_t len,
                                          uint8_t *resp, size_t resp_size, size_t *resp_len, uint8_t *status)
{
    uint8_t out[1 + PN532_CHUNK], in[PN532_MAX_RESPONSE];
    size_t sent = 0, got = 0, n = 0;
    *resp_len = 0;
    *status = 0;

    bool more_to_send;
    do {
        const size_t part = len - sent > PN532_CHUNK ? PN532_CHUNK : len - sent;
        more_to_send = sent + part < len;
        out[0] = more_to_send ? TARGET | MORE : TARGET;
        memcpy(out + 1, apdu + sent, part);
        if (!step(ctx, out, part + 1, in, sizeof(in), &n)) {
            return PN532_CHAIN_MODULE;
        }
        if (n < 1) {
            return PN532_CHAIN_INVALID;
        }
        *status = in[0];
        if (in[0] & ERROR_MASK) {
            return PN532_CHAIN_RADIO;
        }
        sent += part;
    } while (more_to_send);

    for (;;) {
        if (n - 1 > resp_size - got) {
            return PN532_CHAIN_TOO_BIG;
        }
        memcpy(resp + got, in + 1, n - 1);
        got += n - 1;
        if (!(in[0] & MORE)) {
            *resp_len = got;
            return PN532_CHAIN_OK;
        }
        if (n == 1) {
            return PN532_CHAIN_INVALID; // "more" without data would loop forever
        }
        out[0] = TARGET;
        if (!step(ctx, out, 1, in, sizeof(in), &n)) {
            return PN532_CHAIN_MODULE;
        }
        if (n < 1) {
            return PN532_CHAIN_INVALID;
        }
        *status = in[0];
        if (in[0] & ERROR_MASK) {
            return PN532_CHAIN_RADIO;
        }
    }
}
