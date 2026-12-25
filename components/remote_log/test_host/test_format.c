#include "remote_log_format.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    char out[128];
    // Local0 (16) * 8 + warning (4), clock not set
    size_t len = remote_log_format(out, sizeof(out), 4, "nuki", 0, "Not opened");
    assert(!strcmp(out, "<132>1 - nuki-aliro-bridge nuki - - - Not opened") && len == strlen(out));

    len = remote_log_format(out, sizeof(out), 6, "bridge", 1767225600007, "Hi");
    assert(!strcmp(out, "<134>1 2026-01-01T00:00:00.007Z nuki-aliro-bridge bridge - - - Hi") && len == strlen(out));

    char small[20];
    memset(small, 'x', sizeof(small));
    assert(remote_log_format(small, sizeof(small), 3, "nfc", 0, "Too long") == sizeof(small) - 1);
    assert(small[sizeof(small) - 1] == '\0');
    puts("All syslog tests passed");
}
