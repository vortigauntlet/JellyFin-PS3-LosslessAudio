// Host test for Tunarr direct play (source/api/tunarr.cpp): the address rules,
// the lineup reader and the channel matching.
//
// fixtures/tunarr_lineup.json is written by hand in the shape Tunarr's
// /lineup.json answers (server/src/api/hdhrApi.ts): GuideNumber as a string,
// GuideName, URL.  It holds no real address.  It covers escapes and braces in
// names, two channels with one name, an https and a host-name URL (which the
// player cannot open) and a channel Jellyfin may show with a different name.
//
//   make -f Makefile.host test_tunarr && ./test_tunarr
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tunarr.h"

static int s_checks = 0, s_failed = 0;
#define CHECK(cond) do { s_checks++; if (!(cond)) { s_failed++; \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static char *slurp(const char *path, int *len) {
    FILE *f = fopen(path, "rb");
    if (!f) { printf("cannot open %s\n", path); exit(2); }
    fseek(f, 0, SEEK_END);
    *len = (int)ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = (char *)malloc((size_t)*len + 1);
    if (fread(b, 1, (size_t)*len, f) != (size_t)*len) exit(2);
    b[*len] = '\0';
    fclose(f);
    return b;
}

static bool ends_with(const char *s, const char *tail) {
    const size_t a = strlen(s), b = strlen(tail);
    return a >= b && strcmp(s + a - b, tail) == 0;
}

static void test_addresses(void) {
    char b[64];
    CHECK(tunarr_base_from_server("http://192.168.0.20:8096", b, sizeof b) > 0);
    CHECK(strcmp(b, "http://192.168.0.20:8000") == 0);
    CHECK(tunarr_base_from_server("http://192.168.0.20:8096/jellyfin", b, sizeof b) > 0);
    CHECK(strcmp(b, "http://192.168.0.20:8000") == 0);
    CHECK(tunarr_base_from_server("https://192.168.0.20", b, sizeof b) > 0);
    CHECK(strcmp(b, "http://192.168.0.20:8000") == 0);
    CHECK(tunarr_base_from_server("192.168.0.20", b, sizeof b) > 0);
    CHECK(strcmp(b, "http://192.168.0.20:8000") == 0);
    CHECK(tunarr_base_from_server("", b, sizeof b) == 0 && b[0] == '\0');
    CHECK(tunarr_base_from_server("http://", b, sizeof b) == 0);
    CHECK(tunarr_base_from_server(NULL, b, sizeof b) == 0);
    // Too small a buffer writes nothing rather than half an address.
    char tiny[12];
    CHECK(tunarr_base_from_server("http://192.168.0.20:8096", tiny, sizeof tiny) == 0 && tiny[0] == '\0');

    CHECK(tunarr_base_normalise("192.168.0.7", b, sizeof b) > 0);
    CHECK(strcmp(b, "http://192.168.0.7:8000") == 0);
    CHECK(tunarr_base_normalise("192.168.0.7:8001", b, sizeof b) > 0);
    CHECK(strcmp(b, "http://192.168.0.7:8001") == 0);
    CHECK(tunarr_base_normalise("  http://192.168.0.7:8000/\r\n", b, sizeof b) > 0);
    CHECK(strcmp(b, "http://192.168.0.7:8000") == 0);
    CHECK(tunarr_base_normalise("192.168.0.7:99999", b, sizeof b) > 0);   // a bad port is the default
    CHECK(strcmp(b, "http://192.168.0.7:8000") == 0);
    CHECK(tunarr_base_normalise("\n", b, sizeof b) == 0);

    CHECK(tunarr_url_playable("http://192.168.0.20:8000/stream/channels/x.ts"));
    CHECK(tunarr_url_playable("http://10.0.0.1/stream/channels/x.ts"));
    CHECK(!tunarr_url_playable("https://192.168.0.20:8000/stream/channels/x.ts"));
    CHECK(!tunarr_url_playable("http://tunarr.lan:8000/stream/channels/x.ts"));
    CHECK(!tunarr_url_playable("http://192.168.0.256:8000/x.ts"));
    CHECK(!tunarr_url_playable("http://192.168.0:8000/x.ts"));
    CHECK(!tunarr_url_playable("http://192.168.0.20:8000"));               // no path
    CHECK(!tunarr_url_playable("http://192.168.0.20:8000/setup"));         // the placeholder
    CHECK(!tunarr_url_playable(""));
    CHECK(!tunarr_url_playable(NULL));
}

static void test_names(void) {
    CHECK(tunarr_names_match("BBC One HD", "bbc one hd"));
    CHECK(tunarr_names_match("BBC-One HD", "BBC One HD"));
    CHECK(tunarr_names_match("Caf\xC3\xA9 Classics", "caf\xC3\xA9 classics"));
    CHECK(!tunarr_names_match("Caf\xC3\xA9 Classics", "Cafe Classics"));
    CHECK(!tunarr_names_match("", ""));
    CHECK(!tunarr_names_match("---", "..."));
    CHECK(!tunarr_names_match("Movies", "Movies 2"));
    CHECK(!tunarr_names_match(NULL, "Movies"));
}

static void test_lineup(const char *json, int len) {
    char url[TUNARR_URL_MAX];
    // Ten channels the console can open: the https one and the host-name one do not count.
    CHECK(tunarr_lineup_count(json, len) == 10);

    // Number and name.
    CHECK(tunarr_lineup_find(json, len, "1", "Saturday Mornings", url, sizeof url));
    CHECK(ends_with(url, "/0b9e2c58-6a3c-4f63-9a8e-2f1d5f4a7c01.ts"));
    CHECK(strncmp(url, "http://192.168.0.20:8000/", 25) == 0);
    // Escaped quotes and braces in the name.
    CHECK(tunarr_lineup_find(json, len, "3", "Late Night \"Horror\" {B-Movies}", url, sizeof url));
    CHECK(ends_with(url, "/2d3e4f5a-6b7c-4d8e-9fa0-b1c2d3e4f5a6.ts"));
    // é against the UTF-8 Jellyfin gives.
    CHECK(tunarr_lineup_find(json, len, "4", "Caf\xC3\xA9 Classics", url, sizeof url));
    CHECK(ends_with(url, "/3e4f5a6b-7c8d-4e9f-a0b1-c2d3e4f5a6b7.ts"));
    // "5" against "5.0", and a name the server shortened.
    CHECK(tunarr_lineup_find(json, len, "5.0", "Cartoons", url, sizeof url));
    CHECK(ends_with(url, "/4f5a6b7c-8d9e-4fa0-b1c2-d3e4f5a6b7c8.ts"));
    // Two channels named Movies: the number decides.
    CHECK(tunarr_lineup_find(json, len, "11", "Movies", url, sizeof url));
    CHECK(ends_with(url, "/6b7c8d9e-0f1a-4b2c-d3e4-f5a6b7c8d9e0.ts"));
    // ...and with no number there is no telling them apart.
    CHECK(!tunarr_lineup_find(json, len, "", "Movies", url, sizeof url));
    CHECK(url[0] == '\0');
    // Renumbered in Jellyfin: the name alone, when only one channel has it.
    CHECK(tunarr_lineup_find(json, len, "120", "Sci-Fi", url, sizeof url));
    CHECK(ends_with(url, "/9e0f1a2b-3c4d-4e5f-a6b7-c8d9e0f1a2b3.ts"));
    CHECK(tunarr_lineup_find(json, len, NULL, "game shows", url, sizeof url));
    CHECK(ends_with(url, "/b02b3c4d-5e6f-4a7b-c8d9-e0f1a2b3c4d5.ts"));
    // The same number on another tuner, another channel: not this one.
    CHECK(!tunarr_lineup_find(json, len, "2", "BBC Two", url, sizeof url));
    // The same number and a shortened name is the same channel.
    CHECK(tunarr_lineup_find(json, len, "21", "Western", url, sizeof url));
    CHECK(ends_with(url, "/af1a2b3c-4d5e-4f6a-b7c8-d9e0f1a2b3c4.ts"));
    // A shared fragment shorter than three characters is not enough.
    CHECK(!tunarr_lineup_find(json, len, "20", "Sc", url, sizeof url));
    // Channels the player cannot open are never picked.
    CHECK(!tunarr_lineup_find(json, len, "12", "Music Videos", url, sizeof url));
    CHECK(!tunarr_lineup_find(json, len, "13", "Documentaries", url, sizeof url));
    // Nothing to go on.
    CHECK(!tunarr_lineup_find(json, len, "", "", url, sizeof url));
    CHECK(!tunarr_lineup_find(json, len, "99", "Nope", url, sizeof url));
    // Too small an output: no match rather than a cut URL.
    char small[40];
    CHECK(!tunarr_lineup_find(json, len, "1", "Saturday Mornings", small, sizeof small));
    CHECK(small[0] == '\0');

    // Cut short (the response cap): what came whole is still there.
    const char *cut = strstr(json, "\"GuideNumber\":\"10\"");
    CHECK(cut != NULL);
    if (cut) {
        const int clen = (int)(cut - json) + 5;
        CHECK(tunarr_lineup_count(json, clen) == 5);
        CHECK(tunarr_lineup_find(json, clen, "5", "Cartoons HD", url, sizeof url));
        CHECK(!tunarr_lineup_find(json, clen, "10", "Movies", url, sizeof url));
    }
    // Every prefix reads without running past it.
    for (int n = 0; n <= len; n++) {
        (void)tunarr_lineup_count(json, n);
        (void)tunarr_lineup_find(json, n, "22", "Game Shows", url, sizeof url);
    }
}

static void test_odd_replies(void) {
    char url[TUNARR_URL_MAX];
    // No channels yet: Tunarr's placeholder.
    const char *empty = "[{\"GuideNumber\":\"1\",\"GuideName\":\"Tunarr\",\"URL\":\"http://192.168.0.20:8000/setup\"}]";
    CHECK(tunarr_lineup_count(empty, (int)strlen(empty)) == 0);
    CHECK(!tunarr_lineup_find(empty, (int)strlen(empty), "1", "Tunarr", url, sizeof url));
    // A bare number, as other HDHomeRun emulators write it.
    const char *bare = "[ {\"GuideNumber\": 7, \"GuideName\": \"News\", \"URL\": \"http://10.0.0.2:5004/auto/v7\"} ]";
    CHECK(tunarr_lineup_find(bare, (int)strlen(bare), "7", "News", url, sizeof url));
    CHECK(strcmp(url, "http://10.0.0.2:5004/auto/v7") == 0);
    // Not a lineup at all.
    const char *html = "<html><body>Not found</body></html>";
    CHECK(tunarr_lineup_count(html, (int)strlen(html)) == 0);
    const char *obj = "{\"GuideNumber\":\"1\",\"GuideName\":\"A\",\"URL\":\"http://10.0.0.2:8000/x.ts\"}";
    CHECK(!tunarr_lineup_find(obj, (int)strlen(obj), "1", "A", url, sizeof url));
    CHECK(tunarr_lineup_count("[]", 2) == 0);
    CHECK(tunarr_lineup_count(NULL, 0) == 0);
    // A URL too long to keep is not kept half.
    char longj[700];
    char path[400];
    memset(path, 'a', sizeof path - 1); path[sizeof path - 1] = '\0';
    snprintf(longj, sizeof longj,
             "[{\"GuideNumber\":\"1\",\"GuideName\":\"Long\",\"URL\":\"http://10.0.0.2:8000/%s.ts\"}]", path);
    CHECK(!tunarr_lineup_find(longj, (int)strlen(longj), "1", "Long", url, sizeof url));
    CHECK(tunarr_lineup_count(longj, (int)strlen(longj)) == 0);
}

int main(void) {
    int len = 0;
    char *json = slurp("fixtures/tunarr_lineup.json", &len);
    test_addresses();
    test_names();
    test_lineup(json, len);
    test_odd_replies();
    free(json);
    printf("test_tunarr: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed ? 1 : 0;
}
