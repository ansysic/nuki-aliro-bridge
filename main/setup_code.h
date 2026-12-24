// Matter setup code: random per device, created on the first start and kept in flash.
#pragma once
#include <esp_err.h>

namespace SetupCode {

/** Load or create the code and hand it to Matter. Call before esp_matter::start() and before Wi-Fi runs. */
esp_err_t Init();

/** Print the QR code and the manual code to the console. */
void Print();

} // namespace SetupCode
