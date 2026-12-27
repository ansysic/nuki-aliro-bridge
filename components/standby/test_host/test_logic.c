#include <assert.h>
#include <stdio.h>

#include "standby_logic.h"

#define LIMIT (12 * 3600)

// Runs for the given time, returns the last event that was not STANDBY_NONE
static standby_event_t run(standby_state_t *s, bool power, uint32_t seconds, bool idle)
{
    standby_event_t last = STANDBY_NONE;
    for (uint32_t t = 0; t < seconds; t += 10) {
        const standby_event_t e = standby_tick(s, power, 10, LIMIT, idle);
        if (e != STANDBY_NONE) last = e;
        if (e == STANDBY_SLEEP) break;
        if (e == STANDBY_BACK) standby_reset(s);
    }
    return last;
}

int main(void)
{
    standby_state_t s = {0};
    // Never any signal: never standby
    assert(run(&s, false, 60, true) == STANDBY_NO_SIGNAL);
    assert(run(&s, false, 100 * 3600, true) == STANDBY_NONE);

    // Power failure, standby after exactly 12 hours
    s = (standby_state_t){0};
    assert(run(&s, true, 3600, true) == STANDBY_NONE && s.armed);
    assert(run(&s, false, 50, true) == STANDBY_NONE);
    assert(run(&s, false, 10, true) == STANDBY_LOST);
    assert(run(&s, false, LIMIT - 70, true) == STANDBY_NONE);
    // but not while somebody is at the door
    assert(run(&s, false, 60, false) == STANDBY_NONE);
    assert(run(&s, false, 10, true) == STANDBY_SLEEP);

    // Back, reported once and only when stable
    s.sleeps = 3;
    assert(run(&s, true, 170, true) == STANDBY_NONE && s.gone_s >= LIMIT && s.sleeps == 3);
    assert(run(&s, true, 10, true) == STANDBY_BACK && s.gone_s == 0 && !s.sleeps && s.armed);
    assert(run(&s, true, 3600, true) == STANDBY_NONE);
    // The next failure starts from zero
    assert(run(&s, false, LIMIT - 10, true) == STANDBY_LOST);
    assert(run(&s, false, 10, true) == STANDBY_SLEEP);

    // A short gap is not reported, power for a moment does not start the time again
    s = (standby_state_t){.armed = true};
    assert(run(&s, false, 30, true) == STANDBY_NONE);
    assert(run(&s, true, 300, true) == STANDBY_NONE && s.gone_s == 0);
    assert(run(&s, false, 7200, true) == STANDBY_LOST);
    assert(run(&s, true, 60, true) == STANDBY_NONE);
    assert(run(&s, false, 10, true) == STANDBY_NONE && s.gone_s == 7210);

    // 0 hours: off
    s = (standby_state_t){.armed = true, .told = true, .gone_s = 999999};
    assert(standby_tick(&s, false, 10, 0, true) == STANDBY_NONE);
    puts("standby ok");
    return 0;
}
