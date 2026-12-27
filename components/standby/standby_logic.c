#include "standby_logic.h"

void standby_reset(standby_state_t *s)
{
    *s = (standby_state_t){.armed = s->armed};
}

standby_event_t standby_tick(standby_state_t *s, bool power, uint32_t passed_s, uint32_t limit_s, bool idle)
{
    if (power) {
        s->armed = true;
        if (s->gone_s == 0) {
            s->told = false;
            return STANDBY_NONE;
        }
        s->back_s += passed_s;
        if (s->back_s < STANDBY_BACK_S) {
            return STANDBY_NONE;
        }
        if (s->gone_s >= STANDBY_LOST_S) {
            return STANDBY_BACK;
        }
        standby_reset(s);
        return STANDBY_NONE;
    }
    s->back_s = 0;
    s->gone_s += passed_s;
    if (!s->told && s->gone_s >= STANDBY_LOST_S) {
        s->told = true;
        return s->armed ? STANDBY_LOST : STANDBY_NO_SIGNAL;
    }
    return s->armed && limit_s && s->gone_s >= limit_s && idle ? STANDBY_SLEEP : STANDBY_NONE;
}
