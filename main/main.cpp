// Door lock in Apple Home over Matter. A key from Apple Wallet, verified over NFC
// with Aliro, makes the Nuki Smart Lock open the door over Bluetooth.
#include <driver/gpio.h>
#include <esp_app_desc.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <nvs_flash.h>

#include <atomic>

#include <esp_matter.h>

#include <app/clusters/door-lock-server/door-lock-server.h>
#include <app/server/Server.h>

#include "aliro_delegate.h"
#include "aliro_nfc.h"
#include "app.h"
#include "device_info.h"
#include "door_lock_capabilities.h"
#include "door_lock_storage.h"
#include "nuki_ble.h"
#include "remote_log.h"
#include "settings.h"
#include "setup_code.h"
#include "standby.h"
#include "time_sync.h"
#include "updater.h"

using namespace esp_matter;
using namespace chip;
using namespace chip::app::Clusters;
using namespace chip::app::Clusters::DoorLock;

static const char *TAG = "bridge";
static constexpr uint32_t RELOCK_SECONDS = 5;
static constexpr int64_t STATUS_EVERY_US = 24 * 3600 * 1000000LL;
static constexpr int64_t QUIET_US = 60 * 1000000LL; // no phone for this long: a restart disturbs nobody
static gpio_num_t s_led; // on at low level
static uint16_t s_lock_endpoint;
static std::atomic<int64_t> s_last_phone_us;
static std::atomic<bool> s_open;

esp_err_t app_driver_set_lock_state(BoltLockManager::State state, BoltLockManager::OperationSource source)
{
    const bool open = state == BoltLockManager::State::kUnlockingInitiated ||
                      state == BoltLockManager::State::kUnlockingCompleted;
    if (open != s_open.exchange(open)) {
        ESP_LOGI(TAG, "%s", open ? "OPEN" : "CLOSED");
    }
    // Only a verified key at the reader opens the real door. The button in the Home
    // app, Siri and automations merely switch the LED.
    if (state == BoltLockManager::State::kUnlockingInitiated && source == OperationSourceEnum::kAliro) {
        const esp_err_t err = nuki_open();
        if (err != ESP_OK) {
            REPORT_W(TAG, "Nuki does not open: %s", esp_err_to_name(err));
        }
    }
    return gpio_set_level(s_led, !open);
}

void app_phone_detected()
{
    s_last_phone_us = esp_timer_get_time();
    nuki_prepare(); // connects while the key is being verified
}

static void blink(int times, int on_ms, int off_ms)
{
    while (times--) {
        gpio_set_level(s_led, 0);
        vTaskDelay(pdMS_TO_TICKS(on_ms));
        gpio_set_level(s_led, 1);
        vTaskDelay(pdMS_TO_TICKS(off_ms));
    }
    gpio_set_level(s_led, !s_open);
}

// There is no computer at the door, so the LED shows what the Nuki is doing.
static void on_nuki(nuki_event_t event, const nuki_state_t *)
{
    switch (event) {
    case NUKI_EVENT_SEEN: blink(1, 40, 0); break;
    case NUKI_EVENT_PAIRED: blink(20, 60, 60); break;
    case NUKI_EVENT_STATE: blink(2, 200, 200); break;
    case NUKI_EVENT_OPENED: break; // the door shows it
    case NUKI_EVENT_PAIR_FAILED:
    case NUKI_EVENT_OPEN_FAILED: blink(3, 700, 300); break;
    }
}

// Only once there is a home, so that the scan does not disturb the setup
static void start_nuki()
{
    const nuki_config_t config = {
        .name = "Aliro Bridge",
        .action = Settings::Get().pull_latch ? NUKI_ACTION_UNLATCH : NUKI_ACTION_UNLOCK,
        .min_rssi = Settings::Get().nuki_min_rssi,
        .on_event = on_nuki,
    };
    const esp_err_t err = nuki_start(&config);
    if (err != ESP_OK) {
        REPORT_E(TAG, "Nuki does not start: %s", esp_err_to_name(err));
    }
}

// After removing the lock in the Home app, an entry of the iPhone keychain often
// stays behind. That is not a home any more.
static constexpr uint16_t VENDOR_APPLE_KEYCHAIN = 0x1384;

static bool has_home()
{
    for (const auto &fabric : Server::GetInstance().GetFabricTable()) {
        if (to_underlying(fabric.GetVendorId()) != VENDOR_APPLE_KEYCHAIN) {
            return true;
        }
    }
    return false;
}

// An update stays only if the bridge can still reach the network, for the next update,
// and the NFC module, for opening the door.
static bool is_healthy()
{
    esp_netif_ip_info_t ip = {};
    esp_netif_t *wifi = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    return wifi && esp_netif_get_ip_info(wifi, &ip) == ESP_OK && ip.ip.addr != 0 && aliro_nfc_ready();
}

static bool is_idle()
{
    return !s_open && esp_timer_get_time() - s_last_phone_us > QUIET_US;
}

static standby_config_t standby_config()
{
    return {
        .hours = Settings::Get().standby_hours,
        .nfc_tx_gpio = Settings::Get().nfc_tx,
        .idle = is_idle,
        .sleep_nfc = aliro_nfc_sleep,
    };
}

static void start_updater()
{
    const updater_config_t config = {
        .enabled = Settings::Get().auto_update,
        .url = CONFIG_BRIDGE_UPDATE_URL,
        .key_hex = CONFIG_BRIDGE_UPDATE_KEY,
        .interval_minutes = CONFIG_BRIDGE_UPDATE_INTERVAL_MINUTES,
        .healthy = is_healthy,
        .idle = is_idle,
    };
    const esp_err_t err = updater_start(&config);
    if (err != ESP_OK) {
        REPORT_E(TAG, "Updater does not start: %s", esp_err_to_name(err));
    }
}

// Without a home, old keys must not open the door any more. Erase everything and
// restart, after that the lock can be added again.
static void reset_without_home()
{
    if (has_home()) {
        return;
    }
    ESP_LOGW(TAG, "No home left, resetting");
    DoorLockStorage::Instance().Unavailable("fabric-removal");
    // Wait a moment so that Apple Home still gets the confirmation
    const CHIP_ERROR err = DeviceLayer::SystemLayer().StartTimer(
        System::Clock::Seconds16(2), [](System::Layer *, void *) { esp_matter::factory_reset(); }, nullptr);
    if (err != CHIP_NO_ERROR) {
        esp_matter::factory_reset();
    }
}

static void report_access_point()
{
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        REPORT_I(TAG, "Wi-Fi connected, access point %02x:%02x:%02x:%02x:%02x:%02x, channel %u, %d dBm", ap.bssid[0],
                 ap.bssid[1], ap.bssid[2], ap.bssid[3], ap.bssid[4], ap.bssid[5], ap.primary, ap.rssi);
    }
}

static void on_event(const DeviceLayer::ChipDeviceEvent *event, intptr_t)
{
    using namespace DeviceLayer::DeviceEventType;
    TimeSync::OnNetworkEvent(event);
    switch (event->Type) {
    case kWiFiConnectivityChange:
        if (event->WiFiConnectivityChange.Result == DeviceLayer::kConnectivity_Established) {
            report_access_point();
        }
        break;
    case kFactoryReset: DoorLockStorage::Instance().Unavailable("factory-reset"); break;
    case kCommissioningWindowOpened:
        // A window opened from an existing home uses its own temporary code
        if (Server::GetInstance().GetFabricTable().FabricCount() == 0) {
            SetupCode::Print();
            ESP_LOGI(TAG, "Ready to be added in Apple Home");
        }
        break;
    case kCommissioningSessionStarted: ESP_LOGI(TAG, "Setup in progress"); break;
    case kCommissioningComplete:
        ESP_LOGI(TAG, "SETUP COMPLETE");
        start_nuki();
        break;
    case kFailSafeTimerExpired: ESP_LOGW(TAG, "Setup aborted (timeout)"); break;
    case kFabricRemoved:
        ESP_LOGI(TAG, "Removed from a home");
        reset_without_home();
        break;
    default: break;
    }
}

static esp_err_t on_identify(identification::callback_type_t, uint16_t, uint8_t, uint8_t, void *)
{
    return ESP_OK;
}

// When Apple Home changes the rules of the lock, verifications in progress are void.
static esp_err_t on_attribute(attribute::callback_type_t type, uint16_t endpoint, uint32_t cluster, uint32_t attr,
                              esp_matter_attr_val_t *value, void *)
{
    namespace A = DoorLock::Attributes;
    if (type != attribute::PRE_UPDATE || endpoint != s_lock_endpoint || cluster != DoorLock::Id ||
        (attr != A::OperatingMode::Id && attr != A::RequirePINforRemoteOperation::Id && attr != A::ActuatorEnabled::Id)) {
        return ESP_OK;
    }
    if (attr == A::OperatingMode::Id) {
        const uint8_t mode = value->val.u8;
        if (mode >= to_underlying(OperatingModeEnum::kPassage) ||
            (mode == to_underlying(OperatingModeEnum::kPrivacy) && !BoltLockManager::Instance().IsLocked())) {
            return ESP_ERR_INVALID_ARG;
        }
    }
    DoorLockStorage &store = DoorLockStorage::Instance();
    return store.Ready() && !store.Invalidate("lock-policy") ? ESP_FAIL : ESP_OK;
}

static const char *reset_reason()
{
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_SW: return "restart by the firmware";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return "watchdog, firmware was stuck";
    case ESP_RST_BROWNOUT: return "supply voltage too low";
    case ESP_RST_USB: return "USB";
    case ESP_RST_DEEPSLEEP: return "end of standby";
    default: return "other";
    }
}

static void report_status(void *)
{
    int rssi = 0; // stays 0 without a connection
    esp_wifi_sta_get_rssi(&rssi);
    REPORT_I(TAG, "Memory: %u KB free, minimum %u KB, Wi-Fi %d dBm, up %u h", (unsigned)esp_get_free_heap_size() / 1024,
             (unsigned)esp_get_minimum_free_heap_size() / 1024, rssi, (unsigned)(esp_timer_get_time() / 3600000000LL));
}

static void create_lock(node_t *node)
{
    endpoint::door_lock::config_t lock_config;
    lock_config.door_lock.delegate = &AliroDoorLockDelegate::Instance();
    lock_config.door_lock.lock_state = to_underlying(DlLockState::kLocked);
    lock_config.door_lock.actuator_enabled = true;
    lock_config.door_lock.operating_mode = to_underlying(OperatingModeEnum::kNormal);
    lock_config.door_lock.supported_operating_modes = 0x0f; // normal, vacation, privacy, no remote operation
    endpoint_t *ep = endpoint::door_lock::create(node, &lock_config, ENDPOINT_FLAG_NONE, nullptr);
    assert(ep);
    cluster_t *cl = cluster::get(ep, DoorLock::Id);

    // Apple Home uses these to create users and to store their keys
    namespace feature = cluster::door_lock::feature;
    feature::credential_over_the_air_access::config_t ota_config;
    feature::pin_credential::config_t pin_config;
    pin_config.number_pin_users_supported = DoorLockCapabilities::kPinCredentialSlots;
    feature::user::config_t user_config;
    user_config.number_of_total_user_supported = DoorLockCapabilities::kUsers;
    user_config.number_of_credentials_supported_per_user = DoorLockCapabilities::kCredentialsPerUser;
    user_config.credential_rules_supported = 1; // a single credential is enough
    ESP_ERROR_CHECK(feature::credential_over_the_air_access::add(cl, &ota_config));
    ESP_ERROR_CHECK(feature::pin_credential::add(cl, &pin_config));
    ESP_ERROR_CHECK(feature::user::add(cl, &user_config));
    ESP_ERROR_CHECK(feature::aliro_provisioning::add(cl));
    cluster::door_lock::attribute::create_auto_relock_time(cl, RELOCK_SECONDS);
    s_lock_endpoint = endpoint::get_id(ep);
}

extern "C" void app_main()
{
    ESP_ERROR_CHECK(updater_guard());
    // Do not erase automatically on an error: setup and keys are stored here.
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(Settings::Init());
    const standby_config_t standby = standby_config();
    standby_check(&standby); // does not return during standby
    ESP_ERROR_CHECK(SetupCode::Init());
    DeviceInfo::Init();

    s_led = static_cast<gpio_num_t>(Settings::Get().led);
    gpio_reset_pin(s_led);
    gpio_set_level(s_led, 1);
    gpio_set_direction(s_led, GPIO_MODE_OUTPUT);

    node::config_t node_config;
    node_t *node = node::create(&node_config, on_attribute, on_identify);
    assert(node);

    cluster_t *info = cluster::get(endpoint::get_first(node), BasicInformation::Id);
    assert(info);
    // Optional in Matter, the value comes from DeviceInfo
    cluster::basic_information::attribute::create_serial_number(info, nullptr, 0);

    cluster::time_synchronization::config_t time_config;
    time_config.delegate = TimeSync::GetDelegate();
    cluster_t *time = cluster::time_synchronization::create(endpoint::get_first(node), &time_config, CLUSTER_FLAG_SERVER);
    assert(time);
    ESP_ERROR_CHECK(cluster::time_synchronization::feature::time_sync_client::add(time));

    create_lock(node);
    ESP_ERROR_CHECK(esp_matter::start(on_event));
    const esp_err_t log_err = remote_log_start(Settings::Get().syslog_host);
    if (log_err != ESP_OK) {
        ESP_LOGW(TAG, "No syslog: %s", esp_err_to_name(log_err)); // the door works without it
    }
    const esp_err_t standby_err = standby_start(&standby);
    if (standby_err != ESP_OK) {
        REPORT_W(TAG, "Standby does not start: %s", esp_err_to_name(standby_err)); // the door works without it
    }
    REPORT_I(TAG, "Started, version %s, reason: %s", esp_app_get_description()->version, reset_reason());
    {
        esp_matter::lock::ScopedChipStackLock guard(portMAX_DELAY);
        const esp_err_t err = AliroDoorLockDelegate::Instance().Init();
        if (err != ESP_OK) {
            REPORT_E(TAG, "Aliro does not start, NFC stays off: %s", esp_err_to_name(err));
        }
        // Keys without a home: the power failed right after the lock had been removed
        if (Server::GetInstance().GetFabricTable().FabricCount() > 0 ||
            AliroDoorLockDelegate::Instance().IsConfigured()) {
            reset_without_home();
        }
        if (has_home()) {
            start_nuki();
        }
    }
    start_updater();
    ESP_LOGI(TAG, "Running, version %s", esp_app_get_description()->version);
    vTaskDelay(pdMS_TO_TICKS(15000));
    report_status(nullptr);
    const esp_timer_create_args_t status_timer = {.callback = report_status, .name = "status"};
    esp_timer_handle_t timer;
    if (esp_timer_create(&status_timer, &timer) == ESP_OK) {
        esp_timer_start_periodic(timer, STATUS_EVERY_US);
    }
}
