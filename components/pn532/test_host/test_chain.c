#include "pn532_chain.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

// Plays the PN532 and the device: collects the parts and returns "answer" in pieces.
typedef struct {
    uint8_t received[1000];
    size_t received_len, steps, answer_len, answer_pos, answer_part;
    int fail_at;          // step with a module error, from 1, 0 = never
    int radio_at;         // step with a radio error, from 1, 0 = never
    bool empty_more;
    uint8_t answer[1000];
} fake_t;

static bool step(void *ctx, const uint8_t *out, size_t n, uint8_t *in, size_t in_size, size_t *in_len)
{
    fake_t *f = ctx;
    const int now = (int)++f->steps;
    assert(n >= 1 && n <= 253 && (out[0] & 0x3F) == 1);
    if (now == f->fail_at) return false;
    if (now == f->radio_at) { in[0] = 0x01; *in_len = 1; return true; }
    memcpy(f->received + f->received_len, out + 1, n - 1);
    f->received_len += n - 1;
    if (out[0] & 0x40) { in[0] = 0; *in_len = 1; return true; }
    if (f->empty_more) { in[0] = 0x40; *in_len = 1; return true; }
    size_t part = f->answer_len - f->answer_pos;
    if (part > f->answer_part) part = f->answer_part;
    assert(part + 1 <= in_size);
    memcpy(in + 1, f->answer + f->answer_pos, part);
    f->answer_pos += part;
    in[0] = f->answer_pos < f->answer_len ? 0x40 : 0;
    *in_len = part + 1;
    return true;
}

static uint8_t apdu[1000], resp[1000], status;
static size_t len;

static pn532_chain_result_t run(fake_t *f, size_t apdu_len, size_t answer_len, size_t cap)
{
    f->answer_len = answer_len;
    if (!f->answer_part) f->answer_part = 262;
    for (size_t i = 0; i < sizeof(f->answer); i++) f->answer[i] = (uint8_t)(i * 7);
    return pn532_chain_exchange(step, f, apdu, apdu_len, resp, cap, &len, &status);
}
#define FAKE(...) fake_t f = {__VA_ARGS__}

int main(void)
{
    for (size_t i = 0; i < sizeof(apdu); i++) apdu[i] = (uint8_t)(i * 13 + 1);

    static const size_t sizes[] = {1, 239, 240, 241, 480, 481, 700};
    static const size_t answers[] = {2, 258, 262, 263, 900};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(*sizes); i++) {
        for (size_t j = 0; j < sizeof(answers) / sizeof(*answers); j++) {
            FAKE(.steps = 0);
            assert(run(&f, sizes[i], answers[j], sizeof(resp)) == PN532_CHAIN_OK);
            assert(f.received_len == sizes[i] && !memcmp(f.received, apdu, sizes[i]));
            assert(len == answers[j] && !memcmp(resp, f.answer, len));
            assert(f.steps == (sizes[i] + 239) / 240 + (answers[j] + 261) / 262 - 1);
        }
    }
    { FAKE(.steps = 0); assert(run(&f, 5, 300, 300) == PN532_CHAIN_OK && len == 300); }
    { FAKE(.steps = 0); assert(run(&f, 5, 300, 299) == PN532_CHAIN_TOO_BIG && len == 0); }
    { FAKE(.steps = 0); assert(run(&f, 5, 10, 9) == PN532_CHAIN_TOO_BIG && len == 0); }
    { FAKE(.radio_at = 1); assert(run(&f, 5, 10, 99) == PN532_CHAIN_RADIO && status == 1 && len == 0); }
    { FAKE(.radio_at = 2); assert(run(&f, 5, 600, 999) == PN532_CHAIN_RADIO && len == 0); }
    { FAKE(.fail_at = 2); assert(run(&f, 300, 10, 99) == PN532_CHAIN_MODULE && len == 0); }
    { FAKE(.empty_more = true); assert(run(&f, 5, 10, 99) == PN532_CHAIN_INVALID); }
    puts("All chaining tests passed");
}
