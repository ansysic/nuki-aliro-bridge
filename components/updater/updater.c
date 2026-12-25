#include "updater.h"

#include <esp_app_desc.h>
#include <esp_app_format.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <esp_ota_ops.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>
#include <remote_log.h>
#include <stdlib.h>
#include <string.h>

#include "update_format.h"

#define FIRST_CHECK_US  (2 * 60 * 1000000LL) // after the start, once everything else is up
#define HEALTHY_WITHIN_S 180
#define STACK_SIZE      10240
#define CHUNK           2048
#define MAX_REDIRECTS   5

static const char *TAG = "updater";
static updater_config_t s_cfg;
static esp_timer_handle_t s_timer;
static esp_timer_handle_t s_deadline; // only while a new version is on trial

typedef struct {
    esp_image_header_t image;
    esp_image_segment_header_t segment;
    esp_app_desc_t app;
} head_t;

// ---- A version that was installed but did not stay is not tried again ----

static bool was_tried(const char *version)
{
    char tried[sizeof(((esp_app_desc_t *)0)->version)] = "";
    size_t len = sizeof(tried);
    nvs_handle_t h;
    if (nvs_open("updater", NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    const bool found = nvs_get_str(h, "tried", tried, &len) == ESP_OK;
    nvs_close(h);
    return found && strcmp(tried, version) == 0;
}

static esp_err_t remember_tried(const char *version)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open("updater", NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_str(h, "tried", version);
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    return err;
}

// ---- Download ----

static bool read_exact(esp_http_client_handle_t http, void *out, int len)
{
    for (int have = 0; have < len;) {
        const int n = esp_http_client_read(http, (char *)out + have, len - have);
        if (n <= 0) {
            return false;
        }
        have += n;
    }
    return true;
}

// Opens the URL and follows redirects. Returns the size of the file, 0 on failure.
static int64_t open_url(esp_http_client_handle_t http)
{
    for (int i = 0; i <= MAX_REDIRECTS; i++) {
        const esp_err_t err = esp_http_client_open(http, 0);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Server not reachable: %s", esp_err_to_name(err));
            return 0;
        }
        const int64_t size = esp_http_client_fetch_headers(http);
        const int status = esp_http_client_get_status_code(http);
        if (status == 200) {
            return size > 0 ? size : 0;
        }
        if (status < 300 || status >= 400 || esp_http_client_set_redirection(http) != ESP_OK) {
            ESP_LOGW(TAG, "No update file, status %d", status);
            return 0;
        }
        esp_http_client_close(http);
    }
    return 0;
}

// Writes the image to the partition. Nothing is started before the signature has been verified.
static bool install(esp_http_client_handle_t http, const uint8_t *signature, const head_t *head, int64_t image_size,
                    const esp_partition_t *partition)
{
    uint8_t digest[crypto_hash_sha256_BYTES];
    crypto_hash_sha256_state hash;
    esp_ota_handle_t ota;
    char *chunk = malloc(CHUNK);
    if (!chunk) {
        return false;
    }
    esp_err_t err = esp_ota_begin(partition, OTA_WITH_SEQUENTIAL_WRITES, &ota);
    if (err != ESP_OK) {
        REPORT_E(TAG, "Cannot write the update: %s", esp_err_to_name(err));
        free(chunk);
        return false;
    }
    crypto_hash_sha256_init(&hash);
    crypto_hash_sha256_update(&hash, (const uint8_t *)head, sizeof(*head));
    err = esp_ota_write(ota, head, sizeof(*head));
    for (int64_t left = image_size - (int64_t)sizeof(*head); err == ESP_OK && left > 0;) {
        const int part = left < CHUNK ? (int)left : CHUNK;
        if (!read_exact(http, chunk, part)) {
            err = ESP_ERR_INVALID_SIZE;
            break;
        }
        crypto_hash_sha256_update(&hash, (const uint8_t *)chunk, part);
        err = esp_ota_write(ota, chunk, part);
        left -= part;
    }
    free(chunk);
    if (err != ESP_OK) {
        REPORT_W(TAG, "Download failed: %s", esp_err_to_name(err));
        esp_ota_abort(ota);
        return false;
    }
    crypto_hash_sha256_final(&hash, digest);
    if (!update_verify(signature, digest, s_cfg.key_hex)) {
        REPORT_E(TAG, "Signature is wrong, update rejected");
        esp_ota_abort(ota);
        return false;
    }
    err = esp_ota_end(ota);
    // First remember, then switch: otherwise a power cut in between could make a broken
    // version come back every day.
    if (err == ESP_OK) {
        err = remember_tried(head->app.version);
    }
    if (err == ESP_OK) {
        err = esp_ota_set_boot_partition(partition);
    }
    if (err != ESP_OK) {
        REPORT_E(TAG, "Update rejected: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

static bool check(void)
{
    const esp_app_desc_t *current = esp_app_get_description();
    const esp_partition_t *partition = esp_ota_get_next_update_partition(NULL);
    const esp_http_client_config_t cfg = {
        .url = s_cfg.url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 15000,
        .buffer_size = 2048,
        .buffer_size_tx = 4096, // GitHub redirects to very long addresses
    };
    esp_http_client_handle_t http = partition ? esp_http_client_init(&cfg) : NULL;
    if (!http) {
        return false;
    }
    bool installed = false;
    uint8_t signature[UPDATE_SIGNATURE_SIZE];
    head_t head;
    const int64_t size = open_url(http);
    const int64_t image_size = size - UPDATE_SIGNATURE_SIZE;
    if (size == 0) {
        // already logged
    } else if (image_size <= (int64_t)sizeof(head) || image_size > partition->size ||
               !read_exact(http, signature, sizeof(signature)) || !read_exact(http, &head, sizeof(head)) ||
               head.app.magic_word != ESP_APP_DESC_MAGIC_WORD ||
               strncmp(head.app.project_name, current->project_name, sizeof(head.app.project_name)) != 0) {
        ESP_LOGW(TAG, "Not an update file for this device");
    } else {
        head.app.version[sizeof(head.app.version) - 1] = '\0';
        const char *version = head.app.version;
        if (!update_is_newer(version, current->version)) {
            ESP_LOGI(TAG, "Up to date (%s, latest is %s)", current->version, version);
        } else if (was_tried(version)) {
            REPORT_W(TAG, "Version %s did not work here, waiting for the next one", version);
        } else {
            REPORT_I(TAG, "Downloading version %s", version);
            installed = install(http, signature, &head, image_size, partition);
        }
    }
    esp_http_client_cleanup(http);
    ESP_LOGI(TAG, "Memory: minimum %u KB free, stack reserve %u bytes",
             (unsigned)esp_get_minimum_free_heap_size() / 1024, (unsigned)uxTaskGetStackHighWaterMark(NULL));
    return installed;
}

// Runs once per check, so the large stack is only needed for a few seconds a day
static void check_task(void *arg)
{
    if (check()) {
        ESP_LOGI(TAG, "Installed, restarting as soon as nobody is at the door");
        while (!s_cfg.idle()) {
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
        esp_restart();
    }
    esp_timer_start_once(s_timer, s_cfg.interval_minutes * 60 * 1000000LL);
    vTaskDelete(NULL);
}

static void on_timer(void *arg)
{
    if (xTaskCreate(check_task, "updater", STACK_SIZE, NULL, 3, NULL) != pdPASS) {
        ESP_LOGW(TAG, "Not enough memory to look for updates");
        esp_timer_start_once(s_timer, s_cfg.interval_minutes * 60 * 1000000LL);
    }
}

// ---- After an update ----

// The bootloader starts a new version only once. Without a confirmation, any restart
// brings back the old one, so all it takes here is a restart that cannot get stuck.
static void on_deadline(void *arg)
{
    esp_system_abort("New version does not work, going back");
}

esp_err_t updater_guard(void)
{
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) != ESP_OK ||
        state != ESP_OTA_IMG_PENDING_VERIFY) {
        return ESP_OK;
    }
    ESP_LOGI(TAG, "New version, checking whether it works");
    const esp_timer_create_args_t timer = {.callback = on_deadline, .name = "deadline"};
    const esp_err_t err = esp_timer_create(&timer, &s_deadline);
    return err == ESP_OK ? esp_timer_start_once(s_deadline, HEALTHY_WITHIN_S * 1000000LL) : err;
}

static void confirm_task(void *arg)
{
    while (!s_cfg.healthy()) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    const esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
    if (err == ESP_OK) {
        esp_timer_stop(s_deadline);
        REPORT_I(TAG, "New version works");
    } else {
        REPORT_E(TAG, "New version cannot be confirmed: %s", esp_err_to_name(err));
    }
    vTaskDelete(NULL);
}

esp_err_t updater_start(const updater_config_t *config)
{
    if (sodium_init() < 0) {
        return ESP_FAIL;
    }
    s_cfg = *config;
    // Without this task the deadline brings back the old version
    if (s_deadline && xTaskCreate(confirm_task, "confirm", 4096, NULL, 3, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    if (!s_cfg.enabled) {
        return ESP_OK;
    }
    const esp_timer_create_args_t timer = {.callback = on_timer, .name = "updater"};
    const esp_err_t err = esp_timer_create(&timer, &s_timer);
    return err == ESP_OK ? esp_timer_start_once(s_timer, FIRST_CHECK_US) : err;
}
