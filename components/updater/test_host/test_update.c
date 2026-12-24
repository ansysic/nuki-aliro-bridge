#include "update_format.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    assert(sodium_init() >= 0);
    assert(update_is_newer("0.1.1", "0.1.0") && update_is_newer("0.10.0", "0.9.9") && update_is_newer("1.0.0", "0.99.99"));
    assert(!update_is_newer("0.1.0", "0.1.0") && !update_is_newer("0.1.0", "0.1.1") && !update_is_newer("0.9.9", "0.10.0"));
    static const char *const bad[] = {"", "1", "1.2", "1.2.", "1.2.3.4", "1.2.3-dirty", "v1.2.3", "1..3", "9999999.0.0", "-1.0.0"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
        assert(!update_is_newer(bad[i], "0.0.0") && !update_is_newer("9.9.9", bad[i]));
    }

    // Signed the same way as in tools/release.py with a throwaway key, image is "firmware"
    static const char key[] = "03a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b8";
    uint8_t sig[UPDATE_SIGNATURE_SIZE], digest[32];
    size_t len;
    assert(sodium_hex2bin(sig, sizeof(sig),
                          "ead95855b090492bf009e2e8382ce1bce72aa2dacb22ddb0bf45dd58e640a4ee"
                          "3b9a62bf74aea09d49cdd1f2d8112c5921828e6ce8ebbec2093bc7f489b70d07",
                          128, NULL, &len, NULL) == 0 && len == 64);
    crypto_hash_sha256(digest, (const uint8_t *)"firmware", 8);
    assert(update_verify(sig, digest, key));
    for (int i = 0; i < 64; i++) {
        sig[i] ^= 1;
        assert(!update_verify(sig, digest, key));
        sig[i] ^= 1;
    }
    for (int i = 0; i < 32; i++) {
        digest[i] ^= 1;
        assert(!update_verify(sig, digest, key));
        digest[i] ^= 1;
    }
    assert(!update_verify(sig, digest, ""));
    assert(!update_verify(sig, digest, "00"));
    assert(!update_verify(sig, digest, "0000000000000000000000000000000000000000000000000000000000000000"));
    puts("All update tests passed");
}
