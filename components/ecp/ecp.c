#include "ecp.h"

#include <string.h>

uint16_t ecp_crc_a(const uint8_t *data, size_t len)
{
    uint16_t crc = 0x6363;
    for (size_t i = 0; i < len; i++) {
        uint8_t b = (uint8_t)(data[i] ^ (crc & 0xFF));
        b = (uint8_t)(b ^ (b << 4));
        crc = (uint16_t)((crc >> 8) ^ ((uint16_t)b << 8) ^ ((uint16_t)b << 3) ^ (b >> 4));
    }
    return crc;
}

size_t ecp_build(ecp_type_t type, const uint8_t reader_id[ECP_READER_ID_LEN], uint8_t out[ECP_MAX_FRAME])
{
    static const uint8_t ignore[] = {0x6A, 0x01, 0xCF, 0x00, 0x00};
    static const uint8_t aliro[] = {0x6A, 0x02, 0xCB, 0x02, 0x06, 0x20, 0x42, 0x20};
    static const uint8_t home_key[] = {0x6A, 0x02, 0xCB, 0x02, 0x06, 0x02, 0x11, 0x00};
    static const uint8_t payment[] = {0x6A, 0x01, 0x00, 0x00, 0x00};
    // The last six bytes are a made-up Bluetooth address
    static const uint8_t namedrop[] = {0x6A, 0x02, 0x89, 0x05, 0x00, 0x01, 0x00, 0x01,
                                       0xDE, 0xAD, 0xBE, 0xEF, 0x69, 0x69};
    static const struct {
        const uint8_t *data;
        size_t len;
        int with_id;
    } types[] = {
        [ECP_IGNORE] = {ignore, sizeof(ignore), 0},
        [ECP_PAYMENT] = {payment, sizeof(payment), 0},
        [ECP_NAMEDROP] = {namedrop, sizeof(namedrop), 0},
        [ECP_ALIRO] = {aliro, sizeof(aliro), 1},
        [ECP_HOME_KEY] = {home_key, sizeof(home_key), 1},
    };

    size_t n = types[type].len;
    memcpy(out, types[type].data, n);
    if (types[type].with_id) {
        memcpy(out + n, reader_id, ECP_READER_ID_LEN);
        n += ECP_READER_ID_LEN;
    }
    const uint16_t crc = ecp_crc_a(out, n);
    out[n++] = (uint8_t)(crc & 0xFF);
    out[n++] = (uint8_t)(crc >> 8);
    return n;
}
