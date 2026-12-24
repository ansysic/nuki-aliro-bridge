#include "ecp.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    // Reference values from ISO 14443-3, annex B
    assert(ecp_crc_a((const uint8_t[]){0x00, 0x00}, 2) == 0x1EA0);
    assert(ecp_crc_a((const uint8_t[]){0x12, 0x34}, 2) == 0xCF26);

    const uint8_t id[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    const uint8_t head[16] = {0x6A, 2, 0xCB, 2, 6, 0x20, 0x42, 0x20, 1, 2, 3, 4, 5, 6, 7, 8};
    uint8_t f[ECP_MAX_FRAME];
    assert(ecp_build(ECP_ALIRO, id, f) == 18 && !memcmp(f, head, 16));
    assert(ecp_crc_a(f, 18) == 0); // the CRC over data plus its CRC is 0
    assert(ecp_build(ECP_HOME_KEY, id, f) == 18 && f[5] == 2 && f[6] == 0x11 && f[7] == 0 && ecp_crc_a(f, 18) == 0);
    assert(ecp_build(ECP_IGNORE, NULL, f) == 7 && f[2] == 0xCF && ecp_crc_a(f, 7) == 0);
    assert(ecp_build(ECP_PAYMENT, NULL, f) == 7 && f[1] == 1 && f[2] == 0 && ecp_crc_a(f, 7) == 0);
    assert(ecp_build(ECP_NAMEDROP, NULL, f) == 16 && f[3] == 5 && ecp_crc_a(f, 16) == 0);
    { // captured from a real reader (Transport for London), CRC included
        const uint8_t tfl[] = {0x6A, 2, 0xC8, 1, 0, 3, 0, 2, 0x79, 0, 0, 0, 0, 0xC2, 0xD8};
        assert(ecp_crc_a(tfl, sizeof(tfl)) == 0);
    }
    puts("All ECP tests passed");
}
