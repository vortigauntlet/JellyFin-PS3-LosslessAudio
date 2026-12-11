// Tunarr direct play, console side.  See api_tunarr.h.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ppu-types.h>

#include "api_tunarr.h"
#include "tunarr.h"
#include "jellyfin_api.h"
#include "http.h"
#include "jf_paths.h"
#include "plog.h"
#include "timing.h"

// A lineup is about 130 bytes a channel: 48 KB holds over 300.  A longer one
// is read as far as it goes (tunarr_lineup_find).  Allocated per request and
// freed after, so it costs nothing while a channel plays.
#define LINEUP_CAP      (48 * 1024)
// After Tunarr has not answered, channels go through Jellyfin without asking
// it for this long.
#define DOWN_RETRY_US   (180ULL * 1000000ULL)
#define FAILED_MAX      32

static int  s_enabled = -1;
static u64  s_down_until_us = 0;
static char s_failed[FAILED_MAX][40];
static int  s_failed_n = 0;

bool tunarr_direct_enabled(void) {
    if (s_enabled < 0) {
        s_enabled = 1;
        FILE *f = fopen(jf_data_path("jellyfin_livetv_tunarr.txt"), "r");
        if (f) {
            int value = 1;
            if (fscanf(f, "%d", &value) == 1) s_enabled = value != 0;
            fclose(f);
        }
    }
    return s_enabled != 0;
}

void tunarr_direct_toggle(void) {
    s_enabled = tunarr_direct_enabled() ? 0 : 1;
    // Turned back on: ask Tunarr again now, and give every channel another go.
    s_down_until_us = 0;
    s_failed_n = 0;
    FILE *f = fopen(jf_data_path("jellyfin_livetv_tunarr.txt"), "w");
    if (f) { fprintf(f, "%d\n", s_enabled); fclose(f); }
}

static bool failed_before(const char *id) {
    for (int i = 0; i < s_failed_n; i++)
        if (strcmp(s_failed[i], id) == 0) return true;
    return false;
}

void tunarr_direct_failed(const char *channel_id) {
    if (!channel_id || !channel_id[0] || failed_before(channel_id)) return;
    const int slot = s_failed_n < FAILED_MAX ? s_failed_n++ : FAILED_MAX - 1;
    snprintf(s_failed[slot], sizeof s_failed[slot], "%s", channel_id);
    char b[96];
    snprintf(b, sizeof b, "tunarr: channel %.40s goes through Jellyfin from now on", channel_id);
    plog(b);
}

// The address from jellyfin_tunarr.txt, else the server's host on port 8000.
static bool tunarr_base(char *out, int cap) {
    FILE *f = fopen(jf_data_path("jellyfin_tunarr.txt"), "r");
    if (f) {
        char line[160] = "";
        const bool got = fgets(line, sizeof line, f) != NULL;
        fclose(f);
        if (got && tunarr_base_normalise(line, out, cap) > 0) return true;
    }
    return tunarr_base_from_server(g_server, out, cap) > 0;
}

bool tunarr_direct_url(const char *channel_id, const char *number, const char *name,
                       char *url, int cap) {
    if (url && cap > 0) url[0] = '\0';
    if (!url || cap <= 0 || !tunarr_direct_enabled()) return false;
    if (channel_id && failed_before(channel_id)) return false;
    const u64 now = timing_get_us();
    if (s_down_until_us && now < s_down_until_us) return false;

    char base[96], lineup_url[128];
    if (!tunarr_base(base, sizeof base)) return false;
    snprintf(lineup_url, sizeof lineup_url, "%s/lineup.json", base);

    char *buf = (char *)malloc(LINEUP_CAP);
    if (!buf) { plog("tunarr: no memory for the lineup -- through Jellyfin"); return false; }
    const u64 t0 = timing_get_us();
    // No token: this is not the Jellyfin server, and its 401 must not sign us out.
    const int st = http_probe_get(lineup_url, NULL, buf, LINEUP_CAP);
    const unsigned ms = (unsigned)((timing_get_us() - t0) / 1000ULL);
    char b[224];
    if (st != 200) {
        s_down_until_us = timing_get_us() + DOWN_RETRY_US;
        snprintf(b, sizeof b, "tunarr: %.100s answered %d in %u ms -- channels go through Jellyfin",
                 lineup_url, st, ms);
        plog(b);
        free(buf);
        return false;
    }
    s_down_until_us = 0;
    const int len = (int)strlen(buf);
    const bool found = tunarr_lineup_find(buf, len, number, name, url, cap);
    snprintf(b, sizeof b, "tunarr: lineup %d channels in %u ms; '%.12s %.48s' %s",
             tunarr_lineup_count(buf, len), ms, number ? number : "", name ? name : "",
             found ? "found" : "not in it -- through Jellyfin");
    plog(b);
    free(buf);
    return found;
}
