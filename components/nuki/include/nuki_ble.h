// Bluetooth connection to a Nuki Smart Lock: find, pair, read the state, open.
// Uses the Bluetooth host that Matter starts.
#pragma once
#include <esp_err.h>
#include <stdint.h>

#include "nuki_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    NUKI_EVENT_SEEN,        // not paired yet, lock in range (at most once per second)
    NUKI_EVENT_PAIRED,      // pairing succeeded
    NUKI_EVENT_PAIR_FAILED, // attempt failed, the search goes on
    NUKI_EVENT_STATE,       // state was read
    NUKI_EVENT_OPENED,      // door opened
    NUKI_EVENT_OPEN_FAILED, // opening failed or was refused
} nuki_event_t;

// Runs in the task of this component and may block briefly. state is only set for NUKI_EVENT_STATE.
typedef void (*nuki_event_fn)(nuki_event_t event, const nuki_state_t *state);

typedef struct {
    const char *name;     // shown in the Nuki app, at most 32 characters, must stay valid
    nuki_action_t action; // what nuki_open() does
    int8_t min_rssi;      // a lock weaker than this (dBm) is neither paired nor opened
    nuki_event_fn on_event;
} nuki_config_t;

// Starts in the background. Without a pairing it waits until a nearby lock enters
// pairing mode. Afterwards it reads the state once per start. Further calls have no effect.
esp_err_t nuki_start(const nuki_config_t *config);

// Opens the door. Returns immediately, the result arrives as an event. The order
// expires if it does not succeed within a few seconds.
// ESP_ERR_INVALID_STATE: not paired yet.
esp_err_t nuki_open(void);

// A phone is at the reader but its credential is not verified yet: already sets up the
// connection. Moves nothing. Disconnects again if no nuki_open() follows.
void nuki_prepare(void);

#ifdef __cplusplus
}
#endif
