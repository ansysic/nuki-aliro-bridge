#include "setup_code.h"

#include <bootloader_random.h>
#include <esp_log.h>
#include <esp_random.h>
#include <nvs.h>
#include <qrcode.h>
#include <stdio.h>
#include <string.h>

#include <crypto/CHIPCryptoPAL.h>
#include <esp_matter_providers.h>
#include <platform/CommissionableDataProvider.h>
#include <setup_payload/OnboardingCodesUtil.h>
#include <setup_payload/QRCodeSetupPayloadGenerator.h>
#include <setup_payload/SetupPayload.h>

using namespace chip;

namespace {

const char *TAG = "setup_code";
constexpr uint32_t kIterations = 1000;
constexpr uint32_t kMaxPasscode = 99999998;

// Stored in flash, do not change the layout
struct Record {
    uint32_t passcode;
    uint16_t discriminator;
    uint8_t salt[32];
    uint8_t verifier[Crypto::kSpake2p_VerifierSerialized_Length];
};

CHIP_ERROR CopyOut(const uint8_t *data, size_t len, MutableByteSpan &out)
{
    return CopySpanToMutableSpan(ByteSpan(data, len), out);
}

class Provider final : public DeviceLayer::CommissionableDataProvider {
public:
    Record record = {};

    CHIP_ERROR GetSetupDiscriminator(uint16_t &value) override
    {
        value = record.discriminator;
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR SetSetupDiscriminator(uint16_t) override { return CHIP_ERROR_NOT_IMPLEMENTED; }
    CHIP_ERROR GetSpake2pIterationCount(uint32_t &value) override
    {
        value = kIterations;
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR GetSpake2pSalt(MutableByteSpan &out) override
    {
        return CopyOut(record.salt, sizeof(record.salt), out);
    }
    CHIP_ERROR GetSpake2pVerifier(MutableByteSpan &out, size_t &len) override
    {
        len = sizeof(record.verifier);
        return CopyOut(record.verifier, sizeof(record.verifier), out);
    }
    CHIP_ERROR GetSetupPasscode(uint32_t &value) override
    {
        value = record.passcode;
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR SetSetupPasscode(uint32_t) override { return CHIP_ERROR_NOT_IMPLEMENTED; }
};

Provider s_provider;

bool Create(Record &r)
{
    // Without a running radio esp_random() needs another source of entropy
    bootloader_random_enable();
    do {
        r.passcode = esp_random() & 0x7FFFFFF; // 27 bits, just above the largest passcode
    } while (r.passcode > kMaxPasscode || !SetupPayload::IsValidSetupPIN(r.passcode));
    r.discriminator = esp_random() & 0xFFF;
    esp_fill_random(r.salt, sizeof(r.salt));
    bootloader_random_disable();

    Crypto::Spake2pVerifier verifier;
    MutableByteSpan out(r.verifier);
    return verifier.Generate(kIterations, ByteSpan(r.salt), r.passcode) == CHIP_NO_ERROR &&
           verifier.Serialize(out) == CHIP_NO_ERROR && out.size() == sizeof(r.verifier);
}

} // namespace

esp_err_t SetupCode::Init()
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("setup", NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    Record &r = s_provider.record;
    size_t len = sizeof(r);
    err = nvs_get_blob(nvs, "code", &r, &len);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        err = Create(r) ? nvs_set_blob(nvs, "code", &r, sizeof(r)) : ESP_FAIL;
        if (err == ESP_OK) {
            err = nvs_commit(nvs);
        }
        ESP_LOGI(TAG, "Created a new setup code: %s", esp_err_to_name(err));
    } else if (err == ESP_OK && len != sizeof(r)) {
        err = ESP_ERR_INVALID_SIZE;
    }
    nvs_close(nvs);
    if (err == ESP_OK) {
        esp_matter::set_custom_commissionable_data_provider(&s_provider);
    }
    return err;
}

void SetupCode::Print()
{
    char qr[QRCodeBasicSetupPayloadGenerator::kMaxQRCodeBase38RepresentationLength + 1] = {};
    char manual[kManualSetupLongCodeCharLength + 1] = {};
    MutableCharSpan qr_span(qr), manual_span(manual);
    const RendezvousInformationFlags flags(RendezvousInformationFlag::kBLE);
    if (GetQRCode(qr_span, flags) != CHIP_NO_ERROR || GetManualPairingCode(manual_span, flags) != CHIP_NO_ERROR) {
        ESP_LOGE(TAG, "Setup code not available");
        return;
    }
    esp_qrcode_config_t config = ESP_QRCODE_CONFIG_DEFAULT();
    esp_qrcode_generate(&config, qr);
    // 1234-567-8901, the way Apple Home shows it
    printf("Apple Home setup code: %.4s-%.3s-%.4s\n\n", manual, manual + 4, manual + 7);
}
