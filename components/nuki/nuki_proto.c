#include "nuki_proto.h"

#include <sodium.h>
#include <string.h>

#define HEADER (NUKI_BOX_NONCE + 4 + 2) // nonce, authorization ID, length
#define MAC    crypto_secretbox_MACBYTES

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
    put16(p, (uint16_t)v);
    put16(p + 2, (uint16_t)(v >> 16));
}

static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t get32(const uint8_t *p) { return get16(p) | (uint32_t)get16(p + 2) << 16; }

static uint16_t crc16(const uint8_t *data, size_t len) // CRC-CCITT, start 0xFFFF
{
    uint16_t crc = 0xFFFF;
    while (len--) {
        crc = (uint16_t)(crc ^ (uint16_t)(*data++ << 8));
        for (int i = 0; i < 8; i++) {
            crc = (uint16_t)(crc & 0x8000 ? (crc << 1) ^ 0x1021 : crc << 1);
        }
    }
    return crc;
}

size_t nuki_plain_build(uint16_t cmd, const void *payload, size_t len, uint8_t *out, size_t out_size)
{
    if (len > NUKI_MAX_PAYLOAD || out_size < len + 4) {
        return 0;
    }
    put16(out, cmd);
    memcpy(out + 2, payload, len);
    put16(out + 2 + len, crc16(out, len + 2));
    return len + 4;
}

bool nuki_plain_parse(const uint8_t *in, size_t len, nuki_msg_t *msg)
{
    if (len < 4 || len - 4 > sizeof(msg->data) || crc16(in, len - 2) != get16(in + len - 2)) {
        return false;
    }
    msg->cmd = get16(in);
    msg->len = len - 4;
    memcpy(msg->data, in + 2, msg->len);
    return true;
}

size_t nuki_sealed_build(const nuki_access_t *access, const uint8_t nonce[NUKI_BOX_NONCE], uint16_t cmd,
                         const void *payload, size_t len, uint8_t *out, size_t out_size)
{
    uint8_t plain[4 + 2 + NUKI_MAX_PAYLOAD + 2];
    const size_t n = 4 + 2 + len + 2;
    if (len > NUKI_MAX_PAYLOAD || out_size < HEADER + MAC + n) {
        return 0;
    }
    put32(plain, access->auth_id);
    put16(plain + 4, cmd);
    memcpy(plain + 6, payload, len);
    put16(plain + 6 + len, crc16(plain, 6 + len));

    memcpy(out, nonce, NUKI_BOX_NONCE);
    put32(out + NUKI_BOX_NONCE, access->auth_id);
    put16(out + NUKI_BOX_NONCE + 4, (uint16_t)(n + MAC));
    crypto_secretbox_easy(out + HEADER, plain, n, nonce, access->key);
    sodium_memzero(plain, sizeof(plain));
    return HEADER + MAC + n;
}

bool nuki_sealed_parse(const nuki_access_t *access, const uint8_t *in, size_t len, nuki_msg_t *msg)
{
    uint8_t plain[4 + 2 + NUKI_MAX_PAYLOAD + 2];
    if (len < HEADER + MAC + 8 || len - HEADER - MAC > sizeof(plain) || get16(in + NUKI_BOX_NONCE + 4) != len - HEADER) {
        return false;
    }
    const size_t n = len - HEADER - MAC;
    if (crypto_secretbox_open_easy(plain, in + HEADER, len - HEADER, in, access->key) != 0) {
        return false;
    }
    const bool ok = get32(plain) == access->auth_id && crc16(plain, n - 2) == get16(plain + n - 2);
    if (ok) {
        msg->cmd = get16(plain + 4);
        msg->len = n - 8;
        memcpy(msg->data, plain + 6, msg->len);
    }
    sodium_memzero(plain, sizeof(plain));
    return ok;
}

// Total length of the message being received. 0: not known yet, SIZE_MAX: invalid.
static size_t plain_length(const uint8_t *in, size_t have)
{
    if (have < 2) {
        return 0;
    }
    switch (get16(in)) {
    case NUKI_CMD_PUBLIC_KEY:
    case NUKI_CMD_CHALLENGE: return 4 + 32;
    case NUKI_CMD_AUTH_ID: return 4 + 32 + 4 + 16 + 32;
    case NUKI_CMD_STATUS: return 4 + 1;
    case NUKI_CMD_ERROR: return 4 + 3;
    default: return SIZE_MAX;
    }
}

static size_t sealed_length(const uint8_t *in, size_t have)
{
    if (have < HEADER) {
        return 0;
    }
    const size_t len = HEADER + get16(in + NUKI_BOX_NONCE + 4);
    return len > NUKI_MAX_MSG ? SIZE_MAX : len;
}

nuki_rx_result_t nuki_rx_add(nuki_rx_t *rx, const uint8_t *chunk, size_t len, bool sealed)
{
    if (len > sizeof(rx->data) - rx->have) {
        return NUKI_RX_INVALID;
    }
    memcpy(rx->data + rx->have, chunk, len);
    rx->have += len;
    const size_t want = sealed ? sealed_length(rx->data, rx->have) : plain_length(rx->data, rx->have);
    if (want == 0 || rx->have < want) {
        return want == SIZE_MAX ? NUKI_RX_INVALID : NUKI_RX_MORE;
    }
    return rx->have == want ? NUKI_RX_COMPLETE : NUKI_RX_INVALID;
}

bool nuki_state_parse(const nuki_msg_t *msg, nuki_state_t *state)
{
    // mode, lock, trigger, time (7), time zone (2), battery, more
    if (msg->cmd != NUKI_CMD_STATES || msg->len < 13) {
        return false;
    }
    state->mode = msg->data[0];
    state->lock = msg->data[1];
    state->battery_critical = msg->data[12] & 1;
    return true;
}

const char *nuki_lock_name(uint8_t lock)
{
    switch (lock) {
    case 0x00: return "uncalibrated";
    case 0x01: return "locked";
    case 0x02: return "unlocking";
    case 0x03: return "unlocked";
    case 0x04: return "locking";
    case 0x05: return "unlatched";
    case 0x06: return "unlocked (lock 'n' go)";
    case 0x07: return "unlatching";
    case 0xFE: return "motor blocked";
    default: return "unknown";
    }
}

static bool parse_hex_id(const uint8_t *s, uint32_t *id)
{
    *id = 0;
    for (int i = 0; i < 8; i++) {
        const uint8_t c = s[i];
        uint8_t v;
        if (c >= '0' && c <= '9') {
            v = c - '0';
        } else if ((c | 0x20) >= 'a' && (c | 0x20) <= 'f') {
            v = (uint8_t)((c | 0x20) - 'a' + 10);
        } else {
            return false;
        }
        *id = *id << 4 | v;
    }
    return true;
}

nuki_advert_t nuki_advert_parse(const uint8_t *data, size_t len)
{
    // a92eXX00-5501-11e4-916c-0800200c9a66, XX: e1 pairing, e2 lock
    static const uint8_t TAIL[] = {0x55, 0x01, 0x11, 0xe4, 0x91, 0x6c, 0x08, 0x00, 0x20, 0x0c, 0x9a, 0x66};
    nuki_advert_t a = {0};

    while (len >= 2 && data[0] >= 1 && data[0] < len) {
        const uint8_t type = data[1], *v = data + 2;
        const size_t n = data[0] - 1u;
        if (type == 0xFF && n == 25 && v[0] == 0x4C && v[1] == 0x00 && v[2] == 0x02 && v[3] == 0x15 &&
            v[4] == 0xa9 && v[5] == 0x2e && v[6] == 0xe2 && v[7] == 0x00 && !memcmp(v + 8, TAIL, 12)) {
            a.nuki = a.has_id = true;
            a.id = (uint32_t)v[20] << 24 | (uint32_t)v[21] << 16 | (uint32_t)v[22] << 8 | v[23];
        } else if (type == 0x21 && n >= 16) { // service data, UUID reversed
            bool match = v[15] == 0xa9 && v[14] == 0x2e && v[13] == 0xe1 && v[12] == 0x00;
            for (int i = 0; i < 12; i++) {
                match = match && v[11 - i] == TAIL[i];
            }
            if (match) {
                a.nuki = a.pairing = true;
            }
        } else if ((type == 0x08 || type == 0x09) && n >= 13 && !memcmp(v, "Nuki_", 5) && parse_hex_id(v + 5, &a.id)) {
            a.nuki = a.has_id = true;
        }
        len -= data[0] + 1u;
        data += data[0] + 1u;
    }
    return a;
}

size_t nuki_action_payload(nuki_action_t action, uint32_t app_id, const uint8_t nonce[NUKI_NONCE], uint8_t *out, size_t out_size)
{
    if (out_size < 6 + NUKI_NONCE) {
        return 0;
    }
    out[0] = (uint8_t)action;
    put32(out + 1, app_id);
    out[5] = 0; // no flags
    memcpy(out + 6, nonce, NUKI_NONCE);
    return 6 + NUKI_NONCE;
}

enum { WAIT_KEY, WAIT_CHALLENGE, WAIT_CHALLENGE2, WAIT_AUTH_ID, WAIT_COMPLETE, FINISHED };

bool nuki_pair_begin(nuki_pair_t *p, const uint8_t private_key[32], const uint8_t own_nonce[NUKI_NONCE],
                     uint32_t app_id, const char *name, uint8_t *out, size_t out_size, size_t *out_len)
{
    memset(p, 0, sizeof(*p));
    memcpy(p->private_key, private_key, 32);
    memcpy(p->own_nonce, own_nonce, NUKI_NONCE);
    memcpy(p->name, name, strnlen(name, sizeof(p->name)));
    p->access.app_id = app_id;
    if (crypto_scalarmult_curve25519_base(p->public_key, private_key) != 0) {
        return false;
    }
    uint8_t want[2];
    put16(want, NUKI_CMD_PUBLIC_KEY);
    *out_len = nuki_plain_build(NUKI_CMD_REQUEST, want, sizeof(want), out, out_size);
    p->step = WAIT_KEY;
    return *out_len != 0;
}

static nuki_pair_result_t send(uint16_t cmd, const uint8_t *data, size_t len, uint8_t *out, size_t out_size, size_t *out_len)
{
    *out_len = nuki_plain_build(cmd, data, len, out, out_size);
    return *out_len ? NUKI_PAIR_SEND : NUKI_PAIR_FAILED;
}

static nuki_pair_result_t handle(nuki_pair_t *p, const nuki_msg_t *m, uint8_t *out, size_t out_size, size_t *out_len)
{
    // Every HMAC covers the data being sent plus the nonce of the other side
    uint8_t buf[32 + 1 + 4 + 32 + 32 + 32];
    uint8_t *const key = p->access.key;

    if (m->cmd == NUKI_CMD_ERROR) {
        p->error = m->len ? m->data[0] : 0;
        return NUKI_PAIR_FAILED;
    }
    switch (p->step) {
    case WAIT_KEY: {
        uint8_t shared[32];
        static const uint8_t zero[16];
        if (m->cmd != NUKI_CMD_PUBLIC_KEY || m->len != 32) {
            return NUKI_PAIR_FAILED;
        }
        memcpy(p->lock_key, m->data, 32);
        if (crypto_scalarmult_curve25519(shared, p->private_key, p->lock_key) != 0) {
            return NUKI_PAIR_FAILED;
        }
        crypto_core_hsalsa20(key, zero, shared, NULL);
        sodium_memzero(shared, sizeof(shared));
        p->step = WAIT_CHALLENGE;
        return send(NUKI_CMD_PUBLIC_KEY, p->public_key, 32, out, out_size, out_len);
    }
    case WAIT_CHALLENGE:
        if (m->cmd != NUKI_CMD_CHALLENGE || m->len != NUKI_NONCE) {
            return NUKI_PAIR_FAILED;
        }
        memcpy(buf + 32, p->public_key, 32);
        memcpy(buf + 64, p->lock_key, 32);
        memcpy(buf + 96, m->data, NUKI_NONCE);
        crypto_auth_hmacsha256(buf, buf + 32, 96, key);
        p->step = WAIT_CHALLENGE2;
        return send(NUKI_CMD_AUTHENTICATOR, buf, 32, out, out_size, out_len);

    case WAIT_CHALLENGE2:
        if (m->cmd != NUKI_CMD_CHALLENGE || m->len != NUKI_NONCE) {
            return NUKI_PAIR_FAILED;
        }
        buf[32] = 0; // type: app
        put32(buf + 33, p->access.app_id);
        memcpy(buf + 37, p->name, 32);
        memcpy(buf + 69, p->own_nonce, NUKI_NONCE);
        memcpy(buf + 101, m->data, NUKI_NONCE);
        crypto_auth_hmacsha256(buf, buf + 32, 101, key);
        p->step = WAIT_AUTH_ID;
        return send(NUKI_CMD_AUTH_DATA, buf, 101, out, out_size, out_len);

    case WAIT_AUTH_ID: {
        // HMAC, authorization ID (4), lock UUID (16), nonce (32)
        uint8_t mac[32];
        if (m->cmd != NUKI_CMD_AUTH_ID || m->len != 84) {
            return NUKI_PAIR_FAILED;
        }
        memcpy(buf, m->data + 32, 52);
        memcpy(buf + 52, p->own_nonce, NUKI_NONCE);
        crypto_auth_hmacsha256(mac, buf, 84, key);
        if (sodium_memcmp(mac, m->data, 32) != 0) {
            return NUKI_PAIR_FAILED;
        }
        p->access.auth_id = get32(m->data + 32);
        memcpy(buf + 32, m->data + 32, 4);
        memcpy(buf + 36, m->data + 52, NUKI_NONCE);
        crypto_auth_hmacsha256(buf, buf + 32, 36, key);
        p->step = WAIT_COMPLETE;
        return send(NUKI_CMD_AUTH_CONFIRM, buf, 36, out, out_size, out_len);
    }
    case WAIT_COMPLETE:
        if (m->cmd != NUKI_CMD_STATUS || m->len != 1 || m->data[0] != 0) {
            return NUKI_PAIR_FAILED;
        }
        p->step = FINISHED;
        return NUKI_PAIR_DONE;
    default:
        return NUKI_PAIR_FAILED;
    }
}

nuki_pair_result_t nuki_pair_handle(nuki_pair_t *p, const nuki_msg_t *msg, uint8_t *out, size_t out_size, size_t *out_len)
{
    *out_len = 0;
    const nuki_pair_result_t r = handle(p, msg, out, out_size, out_len);
    if (r == NUKI_PAIR_DONE || r == NUKI_PAIR_FAILED) {
        sodium_memzero(p->private_key, sizeof(p->private_key));
    }
    if (r == NUKI_PAIR_FAILED) {
        sodium_memzero(&p->access, sizeof(p->access));
        p->step = FINISHED;
    }
    return r;
}
