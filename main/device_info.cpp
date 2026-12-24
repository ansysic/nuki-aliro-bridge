#include "device_info.h"

#include <esp_mac.h>
#include <stdio.h>
#include <string.h>

#include <esp_matter_providers.h>
#include <platform/ConfigurationManager.h>
#include <platform/ESP32/ConfigurationManagerImpl.h>
#include <platform/internal/GenericDeviceInstanceInfoProvider.h>

#include "settings.h"

using namespace chip;
using namespace chip::DeviceLayer;

namespace {

CHIP_ERROR Copy(const char *text, char *buf, size_t size)
{
    return strlcpy(buf, text, size) < size ? CHIP_NO_ERROR : CHIP_ERROR_BUFFER_TOO_SMALL;
}

using Base = Internal::GenericDeviceInstanceInfoProvider<Internal::ESP32Config>;

class Provider final : public Base {
public:
    Provider() : Base(ConfigurationManagerImpl::GetDefaultInstance()) {}

    CHIP_ERROR GetVendorName(char *buf, size_t size) override { return Copy(Settings::Get().vendor, buf, size); }
    CHIP_ERROR GetProductName(char *buf, size_t size) override { return Copy(Settings::Get().product, buf, size); }

    // Unique per device: NAB and the last three bytes of the MAC address
    CHIP_ERROR GetSerialNumber(char *buf, size_t size) override
    {
        uint8_t mac[6];
        char serial[16];
        if (esp_read_mac(mac, ESP_MAC_WIFI_STA) != ESP_OK) {
            return CHIP_ERROR_INTERNAL;
        }
        snprintf(serial, sizeof(serial), "NAB-%02X%02X%02X", mac[3], mac[4], mac[5]);
        return Copy(serial, buf, size);
    }
};

} // namespace

void DeviceInfo::Init()
{
    static Provider provider;
    esp_matter::set_custom_device_instance_info_provider(&provider);
}
