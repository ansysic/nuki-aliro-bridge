// The decisions of the standby component, without hardware so that they can be tested.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define STANDBY_LOST_S  60  // shorter gaps are ignored
#define STANDBY_BACK_S 180  // by then the syslog server has probably started, too

typedef struct {
    uint32_t gone_s;  // without power, survives restarts and standby
    uint32_t back_s;  // power there again for this long
    bool armed;       // power seen since power-on. Without Wi-Fi and USB host from the
                      // beginning there is no way to notice a failure
    bool told;        // loss or missing signal reported
    bool asleep;
    uint32_t sleeps;  // times it went to sleep since the loss, for the report
} standby_state_t;

typedef enum { STANDBY_NONE, STANDBY_NO_SIGNAL, STANDBY_LOST, STANDBY_BACK, STANDBY_SLEEP } standby_event_t;

// Call every passed_s seconds. After STANDBY_BACK, gone_s and sleeps are still set for the
// report, standby_reset() clears them.
standby_event_t standby_tick(standby_state_t *s, bool power, uint32_t passed_s, uint32_t limit_s, bool idle);
void standby_reset(standby_state_t *s);
