#include "nuki_ble.h"

#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <host/ble_hs.h>
#include <nvs.h>
#include <remote_log.h>
#include <sodium.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "nuki";

#define CONNECT_MS 10000
#define STEP_MS    5000
#define NOTE_SIZE  200

// Whoever holds up the phone is standing at the door now. If opening does not work
// within this time, give up instead of opening an unattended door later.
#define OPEN_WITHIN_MS 6000
#define OPEN_CONNECT_MS 3000 // per connection attempt
#define OPEN_MOTION_MS 25000 // how long to wait for the motor to finish
#define PREPARE_MS      4000 // how long to wait for the order after a phone was detected
#define ERROR_BAD_NONCE 0x22

// a92eXXXX-5501-11e4-916c-0800200c9a66
#define NUKI_UUID(lo, hi) \
    BLE_UUID128_INIT(0x66, 0x9a, 0x0c, 0x20, 0x00, 0x08, 0x6c, 0x91, 0xe4, 0x11, 0x01, 0x55, lo, hi, 0x2e, 0xa9)
static const ble_uuid128_t PAIR_SERVICE = NUKI_UUID(0x00, 0xe1);
static const ble_uuid128_t PAIR_DATA = NUKI_UUID(0x01, 0xe1);
static const ble_uuid128_t LOCK_SERVICE = NUKI_UUID(0x00, 0xe2);
static const ble_uuid128_t LOCK_USER_DATA = NUKI_UUID(0x02, 0xe2);

// Stored permanently. Contains the secret key, never print it.
typedef struct {
    uint32_t lock_id; // as shown in the Nuki app, 0: unknown
    ble_addr_t addr;
    nuki_access_t access;
} saved_t;

typedef struct {
    ble_addr_t addr;
    int8_t rssi;
    nuki_advert_t advert;
} sighting_t;

typedef struct {
    size_t len; // 0: connection lost or message unusable
    uint8_t data[NUKI_MAX_MSG];
} raw_t;

static struct {
    nuki_config_t cfg;
    saved_t saved;
    volatile bool paired;
    TaskHandle_t task;
    atomic_uint_least32_t order_ms; // time of the order to open, 0: none

    QueueHandle_t sightings; // sighting_t
    QueueHandle_t messages;  // raw_t
    SemaphoreHandle_t step;  // a Bluetooth step has finished
    SemaphoreHandle_t closed;

    // The Bluetooth host reports results from its own task. The ID keeps a late
    // result from being counted towards the next step.
    volatile uint32_t step_id;
    volatile int step_status;
    const char *problem; // last failed step, for the note
    int problem_code;

    // Connection
    volatile uint16_t conn;
    uint16_t service_start, service_end, value, value_end, cccd;
    uint16_t lock_value, lock_cccd; // remembered lock characteristic, 0: search for it
    uint32_t connect_ms, channel_ms; // durations of the last connection setup
    const ble_uuid_t *wanted;
    volatile bool sealed;
    nuki_rx_t rx;
} s;

// ---- Storage ----

static bool load(void)
{
    nvs_handle_t h;
    size_t len = sizeof(s.saved);
    if (nvs_open("nuki", NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    static const char *const NOTES[] = {"note", "open"};
    for (int i = 0; i < 2; i++) {
        char text[NOTE_SIZE];
        size_t text_len = sizeof(text);
        if (nvs_get_str(h, NOTES[i], text, &text_len) == ESP_OK) {
            ESP_LOGI(TAG, "%s: %s", i ? "Last opening" : "Last note", text);
        }
    }
    const esp_err_t err = nvs_get_blob(h, "access", &s.saved, &len);
    nvs_close(h);
    return err == ESP_OK && len == sizeof(s.saved);
}

static esp_err_t save(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open("nuki", NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_blob(h, "access", &s.saved, sizeof(s.saved));
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    return err;
}

// Remembers the last result across a restart. There is no computer at the door, this
// way the result can be read later at the desk.
static void note_as(const char *key, const char *format, va_list args)
{
    char text[NOTE_SIZE];
    vsnprintf(text, sizeof(text), format, args);
    REPORT_I(TAG, "%s", text);

    nvs_handle_t h;
    if (nvs_open("nuki", NVS_READWRITE, &h) == ESP_OK) {
        if (nvs_set_str(h, key, text) == ESP_OK) {
            nvs_commit(h);
        }
        nvs_close(h);
    }
}

static void note(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    note_as("note", format, args);
    va_end(args);
}

// Kept separately, otherwise the next start would overwrite the result
static void note_open(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    note_as("open", format, args);
    va_end(args);
}

// ---- Callbacks, run in the task of the Bluetooth host ----

static void step_done(void *arg, int status)
{
    if ((uint32_t)(uintptr_t)arg == s.step_id) {
        s.step_status = status;
        xSemaphoreGive(s.step);
    }
}

static void received(struct os_mbuf *om)
{
    static raw_t raw;
    uint8_t chunk[NUKI_MAX_MSG];
    uint16_t len = 0;
    nuki_rx_result_t r = NUKI_RX_INVALID;
    if (ble_hs_mbuf_to_flat(om, chunk, sizeof(chunk), &len) == 0) {
        r = nuki_rx_add(&s.rx, chunk, len, s.sealed);
    }
    if (r == NUKI_RX_MORE) {
        return;
    }
    raw.len = r == NUKI_RX_COMPLETE ? s.rx.have : 0;
    memcpy(raw.data, s.rx.data, raw.len);
    s.rx.have = 0;
    xQueueSend(s.messages, &raw, 0);
}

static int on_gap(struct ble_gap_event *e, void *arg)
{
    switch (e->type) {
    case BLE_GAP_EVENT_DISC: {
        const sighting_t seen = {
            .addr = e->disc.addr,
            .rssi = e->disc.rssi,
            .advert = nuki_advert_parse(e->disc.data, e->disc.length_data),
        };
        if (seen.advert.nuki) {
            xQueueSend(s.sightings, &seen, 0);
        }
        break;
    }
    case BLE_GAP_EVENT_CONNECT:
        if (e->connect.status == 0) {
            if ((uint32_t)(uintptr_t)arg != s.step_id) { // too late
                ble_gap_terminate(e->connect.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
                break;
            }
            s.conn = e->connect.conn_handle;
        }
        step_done(arg, e->connect.status);
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        if (e->disconnect.conn.conn_handle == s.conn) {
            static const raw_t gone;
            ESP_LOGD(TAG, "Disconnected: %d", e->disconnect.reason);
            s.conn = BLE_HS_CONN_HANDLE_NONE;
            xQueueSend(s.messages, &gone, 0);
            xSemaphoreGive(s.closed);
        }
        break;
    case BLE_GAP_EVENT_NOTIFY_RX:
        if (e->notify_rx.conn_handle == s.conn && e->notify_rx.attr_handle == s.value) {
            received(e->notify_rx.om);
        }
        break;
    default:
        break;
    }
    return 0;
}

static int on_mtu(uint16_t conn, const struct ble_gatt_error *err, uint16_t mtu, void *arg)
{
    step_done(arg, err->status);
    return 0;
}

static int on_service(uint16_t conn, const struct ble_gatt_error *err, const struct ble_gatt_svc *svc, void *arg)
{
    if (err->status == 0) {
        s.service_start = svc->start_handle;
        s.service_end = svc->end_handle;
    } else {
        step_done(arg, err->status == BLE_HS_EDONE && s.service_end == 0 ? BLE_HS_ENOENT : err->status);
    }
    return 0;
}

static int on_characteristic(uint16_t conn, const struct ble_gatt_error *err, const struct ble_gatt_chr *chr, void *arg)
{
    if (err->status == 0) {
        if (ble_uuid_cmp(&chr->uuid.u, s.wanted) == 0) {
            s.value = chr->val_handle;
            s.value_end = s.service_end;
        } else if (s.value && chr->def_handle > s.value && chr->def_handle <= s.value_end) {
            s.value_end = chr->def_handle - 1;
        }
    } else {
        step_done(arg, err->status == BLE_HS_EDONE && s.value == 0 ? BLE_HS_ENOENT : err->status);
    }
    return 0;
}

static int on_descriptor(uint16_t conn, const struct ble_gatt_error *err, uint16_t chr, const struct ble_gatt_dsc *dsc, void *arg)
{
    if (err->status == 0) {
        if (ble_uuid_u16(&dsc->uuid.u) == BLE_GATT_DSC_CLT_CFG_UUID16) {
            s.cccd = dsc->handle;
        }
    } else {
        step_done(arg, err->status == BLE_HS_EDONE && s.cccd == 0 ? BLE_HS_ENOENT : err->status);
    }
    return 0;
}

static int on_written(uint16_t conn, const struct ble_gatt_error *err, struct ble_gatt_attr *attr, void *arg)
{
    step_done(arg, err->status);
    return 0;
}

// ---- Connection, runs in our own task ----

static void *begin_step(void)
{
    s.step_id++;
    xSemaphoreTake(s.step, 0);
    return (void *)(uintptr_t)s.step_id;
}

// rc is the result of the call that started the step.
static bool finish_step(const char *what, int rc, uint32_t timeout_ms)
{
    if (rc == 0) {
        rc = xSemaphoreTake(s.step, pdMS_TO_TICKS(timeout_ms)) ? s.step_status : BLE_HS_ETIMEOUT;
    }
    s.step_id++; // from now on late results do not count
    if (rc != 0 && rc != BLE_HS_EDONE) {
        ESP_LOGW(TAG, "%s failed: %d", what, rc);
        s.problem = what;
        s.problem_code = rc;
        return false;
    }
    return true;
}

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void hang_up(void)
{
    const uint16_t conn = s.conn;
    if (conn != BLE_HS_CONN_HANDLE_NONE) {
        ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
        xSemaphoreTake(s.closed, pdMS_TO_TICKS(STEP_MS));
    }
}

static bool write(uint16_t handle, const uint8_t *data, size_t len)
{
    const uint16_t conn = s.conn;
    void *arg = begin_step();
    int rc;
    if (len + 3 <= ble_att_mtu(conn)) {
        rc = ble_gattc_write_flat(conn, handle, data, len, on_written, arg);
    } else {
        struct os_mbuf *om = ble_hs_mbuf_from_flat(data, len);
        rc = om ? ble_gattc_write_long(conn, handle, 0, om, on_written, arg) : BLE_HS_ENOMEM;
    }
    return finish_step("Write", rc, STEP_MS);
}

static bool dial(const ble_addr_t *addr, const ble_uuid_t *service, const ble_uuid_t *characteristic, bool sealed,
                 uint32_t connect_ms)
{
    s.problem = "none";
    s.problem_code = 0;
    s.service_start = s.service_end = s.value = s.value_end = s.cccd = 0;
    s.wanted = characteristic;
    s.sealed = sealed;
    s.rx.have = 0;
    xQueueReset(s.messages);
    xSemaphoreTake(s.closed, 0);

    // 15 ms instead of 30 to 50 ms between packets, otherwise the NimBLE defaults
    static const struct ble_gap_conn_params FAST = {
        .scan_itvl = 0x10,
        .scan_window = 0x10,
        .itvl_min = 12,
        .itvl_max = 12,
        .latency = 0,
        .supervision_timeout = 0x100,
    };
    const uint32_t start = now_ms();
    void *arg = begin_step();
    if (!finish_step("Connect", ble_gap_connect(BLE_OWN_ADDR_PUBLIC, addr, connect_ms, &FAST, on_gap, arg),
                     connect_ms + 2000)) {
        ble_gap_conn_cancel();
        return false;
    }
    const uint16_t conn = s.conn;
    const uint32_t connected = now_ms();
    s.connect_ms = connected - start;
    arg = begin_step();
    const int rc = ble_gattc_exchange_mtu(conn, on_mtu, arg);
    if (rc != BLE_HS_EALREADY) { // the lock was faster
        finish_step("MTU exchange", rc, STEP_MS); // works without it if need be
    }

    static const uint8_t INDICATE[] = {0x02, 0x00};
    if (sealed && s.lock_value) {
        s.value = s.lock_value;
        s.cccd = s.lock_cccd;
        const bool ok = write(s.cccd, INDICATE, sizeof(INDICATE));
        if (!ok) {
            s.lock_value = 0;
        }
        s.channel_ms = now_ms() - connected;
        return ok;
    }

    arg = begin_step();
    if (!finish_step("Service discovery", ble_gattc_disc_svc_by_uuid(conn, service, on_service, arg), STEP_MS)) {
        return false;
    }
    arg = begin_step();
    if (!finish_step("Characteristic discovery",
                     ble_gattc_disc_all_chrs(conn, s.service_start, s.service_end, on_characteristic, arg), STEP_MS)) {
        return false;
    }
    arg = begin_step();
    if (!finish_step("Descriptor discovery", ble_gattc_disc_all_dscs(conn, s.value, s.value_end, on_descriptor, arg),
                     STEP_MS)) {
        return false;
    }
    if (!write(s.cccd, INDICATE, sizeof(INDICATE))) {
        return false;
    }
    if (sealed) {
        s.lock_value = s.value;
        s.lock_cccd = s.cccd;
    }
    s.channel_ms = now_ms() - connected;
    return true;
}

static bool receive(nuki_msg_t *msg)
{
    static raw_t raw;
    if (!xQueueReceive(s.messages, &raw, pdMS_TO_TICKS(STEP_MS))) {
        s.problem = "No answer";
        return false;
    }
    const bool ok = raw.len && (s.sealed ? nuki_sealed_parse(&s.saved.access, raw.data, raw.len, msg)
                                         : nuki_plain_parse(raw.data, raw.len, msg));
    if (!ok) {
        s.problem = raw.len ? "Unreadable answer" : "Connection lost";
    }
    return ok;
}

// ---- Procedures ----

static bool pair(const sighting_t *lock, uint32_t lock_id)
{
    static nuki_pair_t p;
    uint8_t secret[32], nonce[NUKI_NONCE], out[NUKI_MAX_MSG];
    size_t len = 0;
    nuki_msg_t msg;
    nuki_pair_result_t r = NUKI_PAIR_FAILED;

    ESP_LOGI(TAG, "Lock is in pairing mode (%d dBm), pairing", lock->rssi);
    esp_fill_random(secret, sizeof(secret));
    esp_fill_random(nonce, sizeof(nonce));
    if (nuki_pair_begin(&p, secret, nonce, esp_random(), s.cfg.name, out, sizeof(out), &len) &&
        dial(&lock->addr, &PAIR_SERVICE.u, &PAIR_DATA.u, false, CONNECT_MS)) {
        do {
            r = NUKI_PAIR_FAILED;
            if (write(s.value, out, len) && receive(&msg)) {
                r = nuki_pair_handle(&p, &msg, out, sizeof(out), &len);
            }
        } while (r == NUKI_PAIR_SEND);
    }
    const int step = p.step;
    hang_up();

    if (r == NUKI_PAIR_DONE) {
        s.saved = (saved_t){.lock_id = lock_id, .addr = lock->addr, .access = p.access};
        const esp_err_t err = save();
        if (err == ESP_OK) {
            note("Paired with Nuki %08lX (%d dBm)", (unsigned long)lock_id, lock->rssi);
        } else {
            note("Paired, but not saved: %s", esp_err_to_name(err));
            r = NUKI_PAIR_FAILED;
        }
    } else {
        note("Pairing failed at step %d, Nuki error 0x%02X, %s (%d), %d dBm", step, p.error, s.problem, s.problem_code,
             lock->rssi);
    }
    sodium_memzero(&p, sizeof(p));
    sodium_memzero(secret, sizeof(secret));
    return r == NUKI_PAIR_DONE;
}

static bool send_sealed(uint16_t cmd, const uint8_t *payload, size_t payload_len)
{
    uint8_t nonce[NUKI_BOX_NONCE], out[NUKI_MAX_MSG];
    esp_fill_random(nonce, sizeof(nonce));
    const size_t len = nuki_sealed_build(&s.saved.access, nonce, cmd, payload, payload_len, out, sizeof(out));
    return len && write(s.value, out, len);
}

static bool request(uint8_t wanted, nuki_msg_t *msg)
{
    const uint8_t payload[] = {wanted, 0x00};
    return send_sealed(NUKI_CMD_REQUEST, payload, sizeof(payload)) && receive(msg);
}

static bool read_state(nuki_state_t *state)
{
    nuki_msg_t msg;
    bool ok = false;
    int8_t rssi = 0;
    const int64_t start = esp_timer_get_time();
    int64_t connected = start;

    if (dial(&s.saved.addr, &LOCK_SERVICE.u, &LOCK_USER_DATA.u, true, CONNECT_MS)) {
        connected = esp_timer_get_time();
        ble_gap_conn_rssi(s.conn, &rssi);
        if (request(NUKI_CMD_STATES, &msg)) {
            ok = nuki_state_parse(&msg, state);
            if (!ok) {
                s.problem = "Unexpected answer";
                s.problem_code = msg.cmd == NUKI_CMD_ERROR && msg.len ? msg.data[0] : msg.cmd;
            }
        }
    }
    const int64_t end = esp_timer_get_time();
    hang_up();
    if (ok) {
        note("Lock: %s, battery %s, %d dBm, connected after %d ms, answer after %d ms", nuki_lock_name(state->lock),
             state->battery_critical ? "LOW" : "ok", rssi, (int)((connected - start) / 1000),
             (int)((end - connected) / 1000));
    }
    return ok;
}

typedef enum { MOTION_OK, MOTION_FAILED, MOTION_STALE_NONCE } motion_t;

// Waits after the command until the lock is done or reports an error.
static motion_t wait_for_motion(uint32_t order_ms, const char *timing)
{
    const uint32_t start = now_ms();
    int accepted_ms = -1;
    while (now_ms() - start < OPEN_MOTION_MS) {
        nuki_msg_t msg;
        nuki_state_t state;
        if (!receive(&msg)) {
            if (s.conn != BLE_HS_CONN_HANDLE_NONE && accepted_ms >= 0) {
                continue; // motor still running, nothing arrives in between
            }
            break;
        }
        if (msg.cmd == NUKI_CMD_ERROR) {
            const uint8_t code = msg.len ? msg.data[0] : 0;
            if (code == ERROR_BAD_NONCE && accepted_ms < 0) {
                return MOTION_STALE_NONCE;
            }
            note_open("Nuki reports error 0x%02X, %s", code, timing);
            return MOTION_FAILED;
        }
        if (nuki_state_parse(&msg, &state)) {
            ESP_LOGI(TAG, "Lock: %s", nuki_lock_name(state.lock));
        } else if (msg.cmd == NUKI_CMD_STATUS && msg.len == 1) {
            if (msg.data[0] == 0x01 && accepted_ms < 0) {
                accepted_ms = (int)(now_ms() - order_ms);
                ESP_LOGI(TAG, "Command accepted");
            } else if (msg.data[0] == 0x00) {
                note_open("Opened, accepted %d ms, done %d ms, %s", accepted_ms, (int)(now_ms() - order_ms),
                          timing);
                return MOTION_OK;
            }
        }
    }
    note_open("Command sent, %s, outcome unknown: %s, %s", accepted_ms >= 0 ? "accepted" : "not confirmed",
              s.problem, timing);
    return accepted_ms >= 0 ? MOTION_OK : MOTION_FAILED;
}

// Gets the nonce with which the lock accepts exactly one command.
static bool get_challenge(uint8_t out[NUKI_NONCE])
{
    nuki_msg_t msg;
    if (!request(NUKI_CMD_CHALLENGE, &msg)) {
        return false;
    }
    if (msg.cmd != NUKI_CMD_CHALLENGE || msg.len != NUKI_NONCE) {
        s.problem = "Unexpected answer";
        s.problem_code = msg.cmd == NUKI_CMD_ERROR && msg.len ? msg.data[0] : msg.cmd;
        return false;
    }
    memcpy(out, msg.data, NUKI_NONCE);
    return true;
}

// A phone is at the reader: connect, but wait with the command until the credential
// has been verified. Without an order the connection is dropped and the lock does not
// move. A command that may have arrived is never repeated, the door could open twice.
static void handle_tap(void)
{
    const uint32_t start = now_ms();
    uint8_t challenge[NUKI_NONCE];
    uint32_t ready_ms = 0, challenge_ms = 0;
    bool ready = false, ok = false;
    int tries = 0;
    s.problem = "none";
    s.problem_code = 0;

    for (;;) {
        const uint32_t order_ms = s.order_ms;
        if (!order_ms && now_ms() - start >= PREPARE_MS) {
            hang_up();
            return; // an order arriving just now wakes the task again
        }
        if (order_ms && now_ms() - order_ms >= OPEN_WITHIN_MS) {
            note_open("Not opened: timed out after %d attempts, last problem: %s (%d)", tries, s.problem,
                      s.problem_code);
            break;
        }
        if (ready && s.conn == BLE_HS_CONN_HANDLE_NONE) {
            ready = false;
        }
        if (!ready) {
            tries++;
            if (dial(&s.saved.addr, &LOCK_SERVICE.u, &LOCK_USER_DATA.u, true, OPEN_CONNECT_MS)) {
                const uint32_t asked = now_ms();
                ready = get_challenge(challenge);
                ready_ms = now_ms();
                challenge_ms = ready_ms - asked;
                if (!ready) {
                    s.lock_value = 0; // handles may be outdated, search again
                }
            }
            if (!ready) {
                hang_up();
                vTaskDelay(pdMS_TO_TICKS(50));
            }
            continue;
        }
        if (!order_ms) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
            continue;
        }

        int8_t rssi = 0;
        if (ble_gap_conn_rssi(s.conn, &rssi) != 0 || rssi < s.cfg.min_rssi) {
            note_open("Not opened: too far from the lock (%d dBm, needs %d)", rssi, s.cfg.min_rssi);
            break;
        }
        char timing[NOTE_SIZE];
        snprintf(timing, sizeof(timing), "%d dBm, verified after %d, ready after %d (connect %d, setup %d, challenge %d), attempt %d",
                 rssi, (int)(order_ms - start), (int)(ready_ms - start), (int)s.connect_ms, (int)s.channel_ms,
                 (int)challenge_ms, tries);
        uint8_t payload[6 + NUKI_NONCE];
        const size_t len = nuki_action_payload(s.cfg.action, s.saved.access.app_id, challenge, payload, sizeof(payload));
        send_sealed(NUKI_CMD_LOCK_ACTION, payload, len); // even on an error the command may have arrived
        const motion_t result = wait_for_motion(order_ms, timing);
        if (result == MOTION_STALE_NONCE) { // definitely not executed
            ESP_LOGW(TAG, "Nonce expired, trying again");
            s.problem = "Nonce expired";
            hang_up();
            ready = false;
            continue;
        }
        ok = result == MOTION_OK;
        break;
    }
    hang_up();
    // Orders during the motion are dropped. In this sequence an order arriving right now
    // cannot stay behind unnoticed.
    xTaskNotifyStateClear(NULL);
    ulTaskNotifyValueClear(NULL, UINT32_MAX);
    s.order_ms = 0;
    s.cfg.on_event(ok ? NUKI_EVENT_OPENED : NUKI_EVENT_OPEN_FAILED, NULL);
    ESP_LOGI(TAG, "Stack reserve %u bytes", (unsigned)uxTaskGetStackHighWaterMark(NULL));
}

static void start_scan(void)
{
    // listen 30 out of 100 ms, the rest is left for Wi-Fi
    const struct ble_gap_disc_params params = {.itvl = 160, .window = 48};
    if (!ble_gap_disc_active()) {
        const int rc = ble_gap_disc(BLE_OWN_ADDR_PUBLIC, BLE_HS_FOREVER, &params, on_gap, NULL);
        if (rc != 0) {
            ESP_LOGW(TAG, "Scan does not start: %d", rc);
        }
    }
}

// Searches until a nearby lock enters pairing mode and has been paired.
static void wait_for_pairing(void)
{
    ble_addr_t known = {0}; // the lock whose ID was seen last
    uint32_t known_id = 0;
    int64_t last_event = 0;

    ESP_LOGI(TAG, "Not paired. Hold the button on the Nuki for 5 to 10 seconds until its ring lights up");
    for (;;) {
        sighting_t seen;
        start_scan();
        if (!xQueueReceive(s.sightings, &seen, pdMS_TO_TICKS(5000)) || seen.rssi < s.cfg.min_rssi) {
            continue;
        }
        if (seen.advert.has_id) {
            known = seen.addr;
            known_id = seen.advert.id;
        }
        if (seen.advert.pairing) {
            ble_gap_disc_cancel();
            const bool ok = pair(&seen, known_id && ble_addr_cmp(&seen.addr, &known) == 0 ? known_id : 0);
            s.cfg.on_event(ok ? NUKI_EVENT_PAIRED : NUKI_EVENT_PAIR_FAILED, NULL);
            if (ok) {
                return;
            }
            xQueueReset(s.sightings);
        } else if (esp_timer_get_time() - last_event > 1000000) {
            last_event = esp_timer_get_time();
            ESP_LOGI(TAG, "Nuki %08lX in range, %d dBm", (unsigned long)known_id, seen.rssi);
            s.cfg.on_event(NUKI_EVENT_SEEN, NULL);
        }
    }
}

static void task(void *arg)
{
    while (!ble_hs_synced()) {
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    if (!s.paired) {
        wait_for_pairing();
        s.paired = true;
    }
    // Read the state once per start, an order to open always comes first
    bool known = false;
    TickType_t wait = 0;
    for (int tries = 1;;) {
        if (ulTaskNotifyTake(pdTRUE, wait)) {
            handle_tap();
            continue;
        }
        if (known) {
            continue;
        }
        nuki_state_t state;
        if (read_state(&state)) {
            known = true;
            wait = portMAX_DELAY;
            s.cfg.on_event(NUKI_EVENT_STATE, &state);
            continue;
        }
        if (tries == 1) {
            note("State not readable: %s (%d)", s.problem, s.problem_code);
        } else {
            ESP_LOGW(TAG, "State not readable: %s (%d), attempt %d", s.problem, s.problem_code, tries);
        }
        wait = pdMS_TO_TICKS(tries < 4 ? 5000 : 300000);
        tries++;
    }
}

esp_err_t nuki_open(void)
{
    if (!s.task || !s.paired) {
        return ESP_ERR_INVALID_STATE;
    }
    const uint32_t now = now_ms();
    s.order_ms = now ? now : 1;
    xTaskNotifyGive(s.task);
    return ESP_OK;
}

void nuki_prepare(void)
{
    if (s.task && s.paired) {
        xTaskNotifyGive(s.task);
    }
}

esp_err_t nuki_start(const nuki_config_t *config)
{
    if (s.task) {
        return ESP_OK;
    }
    if (sodium_init() < 0) {
        return ESP_FAIL;
    }
    s.cfg = *config;
    s.conn = BLE_HS_CONN_HANDLE_NONE;
    s.paired = load();
    if (s.paired) {
        ESP_LOGI(TAG, "Paired with Nuki %08lX", (unsigned long)s.saved.lock_id);
    }
    // Kept if something fails, so that another call does not allocate them again
    s.sightings = s.sightings ? s.sightings : xQueueCreate(8, sizeof(sighting_t));
    s.messages = s.messages ? s.messages : xQueueCreate(3, sizeof(raw_t));
    s.step = s.step ? s.step : xSemaphoreCreateBinary();
    s.closed = s.closed ? s.closed : xSemaphoreCreateBinary();
    if (!s.sightings || !s.messages || !s.step || !s.closed ||
        xTaskCreate(task, "nuki", 7168, NULL, 4, &s.task) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
