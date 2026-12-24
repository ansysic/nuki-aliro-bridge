// Expected values are the examples from "Nuki Smart Lock API 2.1", chapter 9.
#include "nuki_proto.h"
#undef NDEBUG
#include <assert.h>
#include <sodium.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t bytes[300];
static size_t hex(const char *s)
{
    size_t n;
    assert(sodium_hex2bin(bytes, sizeof(bytes), s, strlen(s), " ", &n, NULL) == 0);
    return n;
}
static bool is(const uint8_t *got, size_t len, const char *want) { return hex(want) == len && !memcmp(got, bytes, len); }

#define KEY "217FCB0F18CAF284E9BDEA0B94B83B8D10867ED706BFDEDBD2381F4CB3B8F730"

static nuki_pair_t pair;
static uint8_t out[NUKI_MAX_MSG];
static size_t out_len;

static nuki_pair_result_t receive(const char *s)
{
    nuki_msg_t m;
    const size_t n = hex(s);
    nuki_rx_t rx = {0};
    for (size_t i = 0; i < n; i += 20) { // in pieces of 20 bytes, like over the air
        const size_t part = n - i < 20 ? n - i : 20;
        assert(nuki_rx_add(&rx, bytes + i, part, false) == (i + part == n ? NUKI_RX_COMPLETE : NUKI_RX_MORE));
    }
    assert(!memcmp(rx.data, bytes, n));
    assert(nuki_plain_parse(bytes, n, &m));
    return nuki_pair_handle(&pair, &m, out, sizeof(out), &out_len);
}

static void begin(void)
{
    uint8_t secret[32], nonce[32];
    hex("8CAA54672307BFFDF5EA183FC607158D2011D008ECA6A1088614FF0853A5AA07");
    memcpy(secret, bytes, 32);
    hex("52AFE0A664B4E9B56DC6BD4CB718A6C9FED6BE17A7411072AA0D315378140577");
    memcpy(nonce, bytes, 32);
    assert(nuki_pair_begin(&pair, secret, nonce, 0, "Marc (Test)", out, sizeof(out), &out_len));
    assert(is(out, out_len, "0100030027A7"));
}

static void to_auth_id(void)
{
    begin();
    assert(receive("03002FE57DA347CD62431528DAAC5FBB290730FFF684AFC4CFC2ED90995F58CB3B749DB9") == NUKI_PAIR_SEND);
    assert(is(out, out_len, "0300F88127CCF48023B5CBE9101D24BAA8A368DA94E8C2E3CDE2DED29CE96AB50C159241"));
    assert(is(pair.access.key, 32, KEY));
    assert(receive("04006CD4163D159050C798553EAA57E278A579AFFCBC56F09FC57FE879E51C42DF17C3DF") == NUKI_PAIR_SEND);
    assert(is(out, out_len, "0500B09A0D3979A029E5FD027B519EAA200BC14AD3E163D3BE4563843E021073BCB1C357"));
    assert(receive("0400E0742CFEA39CB46109385BF91286A3C02F40EE86B0B62FC34033094DE41E2C0D7FE1") == NUKI_PAIR_SEND);
    assert(is(out, out_len, "0600CF1B9E7801E3196E6594E76D57908EE500AAD5C33F4B6E0BBEA0DDEF82967BFC00000000004D6172632028546573742900000000000000000000000000000000000000000052AFE0A664B4E9B56DC6BD4CB718A6C9FED6BE17A7411072AA0D31537814057769F2"));
}

// Authorization ID: leftover HTML damages part of the HMAC in the PDF, so compute it
// here and compare it with the parts that are readable.
static nuki_msg_t auth_id_message(void)
{
    nuki_msg_t m = {.cmd = NUKI_CMD_AUTH_ID, .len = 84};
    uint8_t r[84];
    hex("0200000083B33643C6D97EF77ED51C02A277CBF7EA479915982F13C61D997A56678AD77791BFA7E95229A3DD34F87132BF3E3C97");
    memcpy(r, bytes, 52);
    memcpy(m.data + 32, bytes, 52);
    memcpy(r + 52, pair.own_nonce, 32);
    crypto_auth_hmacsha256(m.data, r, 84, pair.access.key);
    assert(is(m.data, 24, "3A270A2E453443C3790E657CEBE634B03F0102F45681B406"));
    assert(is(m.data + 27, 5, "46E6E15EDF"));
    return m;
}

int main(void)
{
    assert(sodium_init() >= 0);
    nuki_msg_t m;

    { // complete pairing
        to_auth_id();
        m = auth_id_message();
        assert(nuki_pair_handle(&pair, &m, out, sizeof(out), &out_len) == NUKI_PAIR_SEND);
        assert(is(out, out_len, "1E003A41B91A66FBC4D22EFEFBB7272140829695A3917433D5BEB981B76166D13F8A02000000CDF5"));
        assert(receive("0E00009DD7") == NUKI_PAIR_DONE);
        assert(pair.access.auth_id == 2 && is(pair.access.key, 32, KEY) && sodium_is_zero(pair.private_key, 32));
    }
    { // forged HMAC
        to_auth_id();
        m = auth_id_message();
        m.data[0] ^= 1;
        assert(nuki_pair_handle(&pair, &m, out, sizeof(out), &out_len) == NUKI_PAIR_FAILED);
        assert(out_len == 0 && sodium_is_zero(pair.access.key, 32) && sodium_is_zero(pair.private_key, 32));
    }
    { // lock is not in pairing mode
        begin();
        m = (nuki_msg_t){.cmd = NUKI_CMD_ERROR, .len = 3, .data = {0x10, 0x01, 0x00}};
        assert(nuki_pair_handle(&pair, &m, out, sizeof(out), &out_len) == NUKI_PAIR_FAILED && pair.error == 0x10);
    }
    { // wrong order and unusable key
        begin();
        assert(receive("0E00009DD7") == NUKI_PAIR_FAILED);
        begin();
        m = (nuki_msg_t){.cmd = NUKI_CMD_PUBLIC_KEY, .len = 32};
        assert(nuki_pair_handle(&pair, &m, out, sizeof(out), &out_len) == NUKI_PAIR_FAILED);
    }

    nuki_access_t access = {.auth_id = 2};
    hex(KEY);
    memcpy(access.key, bytes, 32);
    uint8_t nonce[24];
    const uint8_t states[] = {0x0C, 0x00};
    { // request the state
        hex("37917F1AF31EC5940705F34D1E5550607D5B2F9FE7D496B6");
        memcpy(nonce, bytes, 24);
        const size_t n = nuki_sealed_build(&access, nonce, NUKI_CMD_REQUEST, states, 2, out, sizeof(out));
        assert(is(out, n, "37917F1AF31EC5940705F34D1E5550607D5B2F9FE7D496B6020000001A00670D124926004366532E8D927A33FE84E782A9594D39157D065E"));
    }
    { // response with the state, first in pieces
        const size_t n = hex("90B0757CFED0243017EAF5E089F8583B9839D61B050924D2020000002700B13938B67121B6D528E7DE206B0D7C5A94587A471B33EBFB012CED8F1261135566ED756E3910B5");
        nuki_rx_t rx = {0};
        assert(nuki_rx_add(&rx, bytes, 20, true) == NUKI_RX_MORE && nuki_rx_add(&rx, bytes + 20, 20, true) == NUKI_RX_MORE);
        assert(nuki_rx_add(&rx, bytes + 40, n - 40, true) == NUKI_RX_COMPLETE && rx.have == n);
        assert(nuki_rx_add(&rx, bytes, 1, true) == NUKI_RX_INVALID);
        assert(nuki_sealed_parse(&access, bytes, n, &m) && m.cmd == NUKI_CMD_STATES);
        assert(is(m.data, m.len, "020100E0070307080F1E3C0000200A"));
        nuki_state_t st;
        assert(nuki_state_parse(&m, &st) && st.mode == 2 && st.lock == 1 && !st.battery_critical);
        assert(!strcmp(nuki_lock_name(st.lock), "locked"));
        m.len = 12;
        assert(!nuki_state_parse(&m, &st));
        hex("90B0757CFED0243017EAF5E089F8583B9839D61B050924D2020000002700B13938B67121B6D528E7DE206B0D7C5A94587A471B33EBFB012CED8F1261135566ED756E3910B5");
        assert(!nuki_sealed_parse(&access, bytes, n - 1, &m));
        for (size_t i = 0; i < n; i++) { // every changed byte is detected, except in the plaintext authorization ID
            bytes[i] ^= 0x01;
            assert(nuki_sealed_parse(&access, bytes, n, &m) == (i >= 24 && i < 28));
            bytes[i] ^= 0x01;
        }
        access.key[5] ^= 1;
        assert(!nuki_sealed_parse(&access, bytes, n, &m));
        access.key[5] ^= 1;
        bytes[28] = 0xFF;
        rx.have = 0;
        assert(nuki_rx_add(&rx, bytes, 40, true) == NUKI_RX_INVALID);
        rx.have = 0;
        assert(nuki_rx_add(&rx, (const uint8_t *)"\xEE\xEE", 2, false) == NUKI_RX_INVALID);
    }
    { // lock actions
        uint8_t challenge[32], payload[64];
        hex("57D95521BEA186B5A9244F025737924C5B7E33592D0614D5F6EF2E2F142C6D4B");
        memcpy(challenge, bytes, 32);
        hex("19467990B69FFBE3D484A5882C995449E3EBC878712152E7");
        memcpy(nonce, bytes, 24);
        const size_t len = nuki_action_payload(1, 0, challenge, payload, sizeof(payload));
        const size_t n = nuki_sealed_build(&access, nonce, NUKI_CMD_LOCK_ACTION, payload, len, out, sizeof(out));
        assert(is(out, n, "19467990B69FFBE3D484A5882C995449E3EBC878712152E7020000003E00B30D19E0C0A12F4D8C887864877B8853437825D587F85BB6C21BF674E204A685AC5E40E8A5FDB85349F520069496F092FAB63736928C0933DB34CFA21809"));
        assert(nuki_action_payload(1, 0, challenge, payload, 37) == 0);
        // unlatch: action, app ID, no flags, nonce
        assert(nuki_action_payload(3, 0x11223344, challenge, payload, 38) == 38);
        assert(!memcmp(payload, "\x03\x44\x33\x22\x11\x00", 6) && !memcmp(payload + 6, challenge, 32));
    }
    { // advertisements
        size_t n = hex("020106 1AFF4C000215A92EE200550111E4916C0800200C9A661A2B3C4DC5");
        nuki_advert_t a = nuki_advert_parse(bytes, n);
        assert(a.nuki && a.has_id && a.id == 0x1A2B3C4D && !a.pairing);
        for (size_t i = 0; i < n; i++) { // truncated
            uint8_t *cut = malloc(i ? i : 1);
            memcpy(cut, bytes, i);
            assert(!nuki_advert_parse(cut, i).nuki);
            free(cut);
        }
        bytes[9] = 0; // foreign iBeacon
        assert(!nuki_advert_parse(bytes, n).nuki);

        n = hex("020106 1521669A0C2000086C91E411015500E12EA9 1A2B3C4D");
        a = nuki_advert_parse(bytes, n);
        assert(a.nuki && a.pairing && !a.has_id);
        n = hex("0E094E756B695F3141324233433444"); // Nuki_1A2B3C4D
        a = nuki_advert_parse(bytes, n);
        assert(a.nuki && a.has_id && a.id == 0x1A2B3C4D && !a.pairing);
        n = hex("0E094E756B695F3141324233435858"); // not an ID
        assert(!nuki_advert_parse(bytes, n).nuki);
        n = hex("00000000");
        assert(!nuki_advert_parse(bytes, n).nuki);
    }
    { // buffer limits
        uint8_t big[NUKI_MAX_PAYLOAD + 1] = {0};
        assert(nuki_plain_build(1, big, NUKI_MAX_PAYLOAD, out, sizeof(out)) == NUKI_MAX_PAYLOAD + 4);
        assert(nuki_plain_build(1, big, NUKI_MAX_PAYLOAD + 1, out, sizeof(out)) == 0);
        assert(nuki_plain_build(1, big, 10, out, 13) == 0);
        assert(nuki_sealed_build(&access, nonce, 1, big, 10, out, 63) == 0);
        assert(!nuki_plain_parse(out, 3, &m));
    }
    puts("All Nuki tests passed");
}
