// Tunarr direct play, the pure parts.  See tunarr.h.  No PS3 dependencies.

#include "tunarr.h"
#include "json_lite.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---------------------------------------------------------------------------
//  Addresses
// ---------------------------------------------------------------------------

// The host part of "scheme://host:port/path" (or "host:port/path"): where it
// starts and how long it is.  IPv6 literals are not handled (the player's
// socket is IPv4 only).
static bool split_host(const char *addr, const char **host, int *host_len, int *port) {
    const char *p = addr;
    while (*p == ' ' || *p == '\t') p++;
    if (strncmp(p, "http://", 7) == 0) p += 7;
    else if (strncmp(p, "https://", 8) == 0) p += 8;
    const char *h = p;
    while (*p && *p != ':' && *p != '/' && *p != ' ' && *p != '\r' && *p != '\n') p++;
    if (p == h) return false;
    *host = h;
    *host_len = (int)(p - h);
    *port = 0;
    if (*p == ':') {
        long v = strtol(p + 1, NULL, 10);
        if (v > 0 && v < 65536) *port = (int)v;
    }
    return true;
}

static int make_base(const char *host, int host_len, int port, char *out, int cap) {
    if (!out || cap <= 0) return 0;
    const int n = snprintf(out, (size_t)cap, "http://%.*s:%d", host_len, host, port);
    if (n <= 0 || n >= cap) { out[0] = '\0'; return 0; }
    return n;
}

int tunarr_base_from_server(const char *server, char *out, int cap) {
    if (out && cap > 0) out[0] = '\0';
    if (!server) return 0;
    const char *h; int hl, port;
    if (!split_host(server, &h, &hl, &port)) return 0;
    return make_base(h, hl, TUNARR_DEFAULT_PORT, out, cap);
}

int tunarr_base_normalise(const char *addr, char *out, int cap) {
    if (out && cap > 0) out[0] = '\0';
    if (!addr) return 0;
    const char *h; int hl, port;
    if (!split_host(addr, &h, &hl, &port)) return 0;
    return make_base(h, hl, port ? port : TUNARR_DEFAULT_PORT, out, cap);
}

static bool dotted_quad(const char *h, int len) {
    int parts = 0, digits = 0, value = 0;
    for (int i = 0; i < len; i++) {
        const char c = h[i];
        if (c >= '0' && c <= '9') {
            value = value * 10 + (c - '0');
            if (++digits > 3 || value > 255) return false;
        } else if (c == '.') {
            if (!digits) return false;
            parts++; digits = 0; value = 0;
        } else return false;
    }
    return digits > 0 && parts == 3;
}

bool tunarr_url_playable(const char *url) {
    if (!url || strncmp(url, "http://", 7) != 0) return false;
    const char *h; int hl, port;
    if (!split_host(url, &h, &hl, &port) || !dotted_quad(h, hl)) return false;
    // Tunarr's "no channels yet" placeholder points at its setup page.
    const char *path = strchr(url + 7, '/');
    if (!path) return false;
    const int plen = (int)strlen(path);
    return !(plen >= 6 && strcmp(path + plen - 6, "/setup") == 0);
}

// ---------------------------------------------------------------------------
//  Names and numbers
// ---------------------------------------------------------------------------

// Letters and digits, ASCII lowered; bytes above 0x7f (UTF-8) kept as they are.
static void name_key(const char *s, char *out, int cap) {
    int n = 0;
    if (s)
        for (; *s && n + 1 < cap; s++) {
            const unsigned char c = (unsigned char)*s;
            if (c >= 'A' && c <= 'Z')                         out[n++] = (char)(c - 'A' + 'a');
            else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c >= 0x80)
                                                              out[n++] = (char)c;
        }
    out[n] = '\0';
}

bool tunarr_names_match(const char *a, const char *b) {
    char ka[128], kb[128];
    name_key(a, ka, sizeof ka);
    name_key(b, kb, sizeof kb);
    return ka[0] && strcmp(ka, kb) == 0;
}

// One name's key inside the other's ("BBC One" in "BBC One HD").  Three
// characters at least, or "1" would be inside every channel with a 1 in it.
static bool names_overlap(const char *a, const char *b) {
    char ka[128], kb[128];
    name_key(a, ka, sizeof ka);
    name_key(b, kb, sizeof kb);
    const size_t la = strlen(ka), lb = strlen(kb);
    if (la < 3 || lb < 3) return false;
    return la <= lb ? strstr(kb, ka) != NULL : strstr(ka, kb) != NULL;
}

// "5", "5.0", " 5 " are one number; "5.1" is another.  Non-numbers compare as
// text.  Empty never matches.
static bool numbers_match(const char *a, const char *b) {
    if (!a || !b) return false;
    while (*a == ' ') a++;
    while (*b == ' ') b++;
    if (!*a || !*b) return false;
    char *ea, *eb;
    const double va = strtod(a, &ea), vb = strtod(b, &eb);
    while (*ea == ' ') ea++;
    while (*eb == ' ') eb++;
    if (ea != a && eb != b && !*ea && !*eb) return va == vb;
    return strcmp(a, b) == 0;
}

// ---------------------------------------------------------------------------
//  The lineup
// ---------------------------------------------------------------------------

typedef struct {
    char number[16];
    char name[96];
    char url[TUNARR_URL_MAX];
} Entry;

// GuideNumber is a string in Tunarr; other HDHomeRun emulators write a bare
// number, so take that too.
static void read_number(const char *v, const char *end, char *out, int cap) {
    out[0] = '\0';
    if (!v) return;
    if (read_json_string(v, end, out, cap)) return;
    v = skip_ws(v, end);
    int n = 0;
    while (v < end && n + 1 < cap && ((*v >= '0' && *v <= '9') || *v == '.' || *v == '-'))
        out[n++] = *v++;
    out[n] = '\0';
}

// Calls `fn` for every complete object of the top-level array, in order.
// Stops when fn returns false.
typedef bool (*entry_fn)(const Entry *e, void *ctx);
static void each_entry(const char *json, int len, entry_fn fn, void *ctx) {
    if (!json || len <= 0) return;
    const char *end = json + len;
    const char *p = skip_ws(json, end);
    if (p >= end || *p != '[') return;
    p++;
    Entry e;
    while (p < end) {
        p = skip_ws(p, end);
        if (p >= end || *p == ']') return;
        if (*p == ',') { p++; continue; }
        if (*p != '{') return;                     // not a lineup
        const char *oe = object_end(p, end);
        if (!oe) return;                           // cut short: read so far
        read_number(find_top_value(p, oe, "GuideNumber"), oe, e.number, sizeof e.number);
        const char *v = find_top_value(p, oe, "GuideName");
        if (!v || !read_json_string(v, oe, e.name, sizeof e.name)) e.name[0] = '\0';
        v = find_top_value(p, oe, "URL");
        if (!v || !read_json_string(v, oe, e.url, sizeof e.url)) e.url[0] = '\0';
        // A URL that did not fit is cut, and a cut URL opens the wrong thing.
        if ((int)strlen(e.url) >= (int)sizeof e.url - 1) e.url[0] = '\0';
        if (!fn(&e, ctx)) return;
        p = oe;
    }
}

static bool count_fn(const Entry *e, void *ctx) {
    if (tunarr_url_playable(e->url)) (*(int *)ctx)++;
    return true;
}

int tunarr_lineup_count(const char *json, int len) {
    int n = 0;
    each_entry(json, len, count_fn, &n);
    return n;
}

typedef struct {
    const char *number, *name;
    int  exact_at, num_n, name_n;     // -1 / counts
    int  at;                          // entry index during the walk
    char exact_url[TUNARR_URL_MAX];
    char num_url[TUNARR_URL_MAX];
    char name_url[TUNARR_URL_MAX];
} Find;

static bool find_fn(const Entry *e, void *ctx) {
    Find *f = (Find *)ctx;
    const int at = f->at++;
    if (!tunarr_url_playable(e->url)) return true;
    const bool num  = numbers_match(f->number, e->number);
    const bool same = tunarr_names_match(f->name, e->name);
    if (num && same) {
        f->exact_at = at;
        snprintf(f->exact_url, sizeof f->exact_url, "%s", e->url);
        return false;                               // nothing beats it
    }
    if (num && names_overlap(f->name, e->name)) {
        if (f->num_n++ == 0) snprintf(f->num_url, sizeof f->num_url, "%s", e->url);
    } else if (same) {
        if (f->name_n++ == 0) snprintf(f->name_url, sizeof f->name_url, "%s", e->url);
    }
    return true;
}

bool tunarr_lineup_find(const char *json, int len, const char *number, const char *name,
                        char *url, int cap) {
    if (url && cap > 0) url[0] = '\0';
    if (!url || cap <= 0) return false;
    Find f;
    memset(&f, 0, sizeof f);
    f.number = number ? number : "";
    f.name   = name ? name : "";
    f.exact_at = -1;
    each_entry(json, len, find_fn, &f);
    const char *pick = NULL;
    if (f.exact_at >= 0)    pick = f.exact_url;
    else if (f.num_n == 1)  pick = f.num_url;
    else if (f.num_n == 0 && f.name_n == 1) pick = f.name_url;
    if (!pick || (int)strlen(pick) >= cap) return false;
    snprintf(url, (size_t)cap, "%s", pick);
    return true;
}
