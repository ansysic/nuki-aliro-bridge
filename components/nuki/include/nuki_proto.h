// Nuki Bluetooth messages: framing, encryption and pairing.
// No radio access, testable on the host. Based on the Nuki Smart Lock API 2.1.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NUKI_MAX_MSG     200
#define NUKI_MAX_PAYLOAD 120
#define NUKI_NONCE       32 // random number from the lock, prevents replay
#define NUKI_BOX_NONCE   24 // random number per encrypted message

enum {
    NUKI_CMD_REQUEST = 0x0001,
    NUKI_CMD_PUBLIC_KEY = 0x0003,
    NUKI_CMD_CHALLENGE = 0x0004,
    NUKI_CMD_AUTHENTICATOR = 0x0005,
    NUKI_CMD_AUTH_DATA = 0x0006,
    NUKI_CMD_AUTH_ID = 0x0007,
    NUKI_CMD_STATES = 0x000C,
    NUKI_CMD_LOCK_ACTION = 0x000D,
    NUKI_CMD_STATUS = 0x000E,
    NUKI_CMD_ERROR = 0x0012,
    NUKI_CMD_AUTH_CONFIRM = 0x001E,
};

typedef struct {
    uint16_t cmd;
    size_t len;
    uint8_t data[NUKI_MAX_PAYLOAD];
} nuki_msg_t;

// Access to the lock, created by pairing. Secret.
typedef struct {
    uint8_t key[32];
    uint32_t auth_id;
    uint32_t app_id;
} nuki_access_t;

// All *_build functions return the length, 0 if the buffer is too small.
size_t nuki_plain_build(uint16_t cmd, const void *payload, size_t len, uint8_t *out, size_t out_size);
bool nuki_plain_parse(const uint8_t *in, size_t len, nuki_msg_t *msg);

size_t nuki_sealed_build(const nuki_access_t *access, const uint8_t nonce[NUKI_BOX_NONCE], uint16_t cmd,
                         const void *payload, size_t len, uint8_t *out, size_t out_size);
bool nuki_sealed_parse(const nuki_access_t *access, const uint8_t *in, size_t len, nuki_msg_t *msg);

// Messages arrive in pieces and are put together here.
typedef struct {
    size_t have;
    uint8_t data[NUKI_MAX_MSG];
} nuki_rx_t;

typedef enum { NUKI_RX_MORE, NUKI_RX_COMPLETE, NUKI_RX_INVALID } nuki_rx_result_t;
// Set have to 0 after COMPLETE or INVALID.
nuki_rx_result_t nuki_rx_add(nuki_rx_t *rx, const uint8_t *chunk, size_t len, bool sealed);

typedef struct {
    uint8_t mode; // 1 = pairing mode, 2 = normal operation
    uint8_t lock; // see nuki_lock_name()
    bool battery_critical;
} nuki_state_t;

bool nuki_state_parse(const nuki_msg_t *msg, nuki_state_t *state);
const char *nuki_lock_name(uint8_t lock);

// Advertisement of a lock, received without a connection.
typedef struct {
    bool nuki;    // sent by a Nuki Smart Lock
    bool pairing; // pairing mode is active
    bool has_id;
    uint32_t id; // device ID as shown in the Nuki app
} nuki_advert_t;

nuki_advert_t nuki_advert_parse(const uint8_t *data, size_t len);

typedef enum {
    NUKI_ACTION_UNLOCK = 1,
    NUKI_ACTION_UNLATCH = 3, // unlock and pull the latch, the door can be pushed open
} nuki_action_t;

// Payload of a lock action command.
size_t nuki_action_payload(nuki_action_t action, uint32_t app_id, const uint8_t nonce[NUKI_NONCE], uint8_t *out, size_t out_size);

typedef enum { NUKI_PAIR_WAIT, NUKI_PAIR_SEND, NUKI_PAIR_DONE, NUKI_PAIR_FAILED } nuki_pair_result_t;

typedef struct {
    int step;
    uint8_t error; // error code from the lock, 0 if unknown
    uint8_t private_key[32], public_key[32], lock_key[32], own_nonce[NUKI_NONCE];
    char name[32];
    nuki_access_t access; // valid after NUKI_PAIR_DONE
} nuki_pair_t;

// Starts pairing, out receives the first message.
// private_key and own_nonce must be true random numbers.
bool nuki_pair_begin(nuki_pair_t *p, const uint8_t private_key[32], const uint8_t own_nonce[NUKI_NONCE],
                     uint32_t app_id, const char *name, uint8_t *out, size_t out_size, size_t *out_len);
// Handles a message from the lock. On NUKI_PAIR_SEND, send out.
nuki_pair_result_t nuki_pair_handle(nuki_pair_t *p, const nuki_msg_t *msg, uint8_t *out, size_t out_size, size_t *out_len);
