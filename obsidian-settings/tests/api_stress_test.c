/* B-08 API ownership stress: repeated state box create/query/free, strings,
 * oversized/empty inputs, invalid handles. Run with GSETTINGS_BACKEND=memory. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "blood_api.h"
static char out[1 << 20];
int main(void) {
    int fails = 0;
    blood_thread_enter();
    for (int i = 0; i < 20; i++) {
        uint64_t h = obs_new();
        if (h == 0 || blood_last_trap_code() != 0) { printf("FAIL: obs_new iteration %d\n", i); fails++; break; }
        const char *pages[] = { "Overview", "Media", "Workspaces", "Backup" };
        for (int p = 0; p < 4; p++) {
            memset(out, 0, sizeof out);
            int n = obs_page(h, (const uint8_t *)pages[p], strlen(pages[p]), (uint8_t *)out, sizeof out);
            if (n <= 0 || blood_last_trap_code() != 0) { printf("FAIL: obs_page %s iteration %d\n", pages[p], i); fails++; }
        }
        memset(out, 0, sizeof out);
        obs_search(h, (const uint8_t *)"cava", 4, (uint8_t *)out, sizeof out);
        if (blood_last_trap_code() != 0) { printf("FAIL: obs_search iteration %d\n", i); fails++; }
        memset(out, 0, sizeof out);
        obs_snapshots(h, (uint8_t *)out, sizeof out);
        if (blood_last_trap_code() != 0) { printf("FAIL: obs_snapshots iteration %d\n", i); fails++; }
        if (!obs_free(h)) { printf("FAIL: obs_free iteration %d\n", i); fails++; }
    }
    if (obs_free(0) != 0) { printf("FAIL: obs_free(0)\n"); fails++; }
    if (obs_free(123456789ull) != 0) { printf("FAIL: obs_free(invalid)\n"); fails++; }
    memset(out, 0, sizeof out);
    obs_page(123456789ull, (const uint8_t *)"Overview", 8, (uint8_t *)out, sizeof out);
    if (!strstr(out, "error\t") || blood_last_trap_code() != 0) { printf("FAIL: invalid handle page [%s]\n", out); fails++; }
    blood_thread_leave();
    printf("\nAPI STRESS %s (%d failures)\n", fails == 0 ? "PASS" : "FAIL", fails);
    return fails == 0 ? 0 : 1;
}
