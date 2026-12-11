#pragma once
#include <stdbool.h>

// -------------------------------------------------------------------------
//  Tunarr direct play: the pure parts
// -------------------------------------------------------------------------
//  Tunarr (https://github.com/chrisbenincasa/tunarr) turns a library into TV
//  channels and shows itself to Jellyfin as an HDHomeRun tuner.  Played
//  through Jellyfin, a Tunarr channel is encoded twice (Tunarr, then the
//  server's transcode for the console) and every channel change waits for the
//  server to open a new live stream.  Tunarr's own stream is already MPEG-TS,
//  and with its transcode set to H.264 and AAC or AC-3 the console decodes it
//  as it is, so the player asks Tunarr for it directly and keeps Jellyfin for
//  the channel list and the guide.
//
//  Tunarr's HDHomeRun lineup (GET /lineup.json) is an array of
//      {"GuideNumber": "5", "GuideName": "Cartoons", "URL": "http://host:8000/stream/channels/<uuid>.ts"}
//  and Jellyfin numbers and names the channels of an HDHomeRun tuner from the
//  same GuideNumber and GuideName.  With no channels Tunarr answers one
//  placeholder whose URL is /setup.
//
//  No PS3 headers: tests/test_tunarr.cpp compiles this file as the console
//  does.  The fetching, the setting and the fallbacks are api_tunarr.cpp.

#define TUNARR_DEFAULT_PORT 8000
#define TUNARR_URL_MAX      256

// The Tunarr address to try for a Jellyfin server: the same host on port 8000
// ("http://192.168.0.5:8096/jellyfin" -> "http://192.168.0.5:8000").  An
// https server still gets http: Tunarr serves plain HTTP on its own port.
// Returns the length written, or 0 when the server address has no host.
int tunarr_base_from_server(const char *server, char *out, int cap);

// An address written by hand (Settings file), made into a base URL:
// "192.168.0.7", "192.168.0.7:8001", "http://192.168.0.7:8000/" all work; a
// missing port is 8000 and a path is dropped.  Returns the length, or 0.
int tunarr_base_normalise(const char *addr, char *out, int cap);

// The stream the player can open itself: http:// to a dotted-quad IPv4
// address (the player's socket takes no host names and no TLS).
bool tunarr_url_playable(const char *url);

// Two channel names are the same channel: compared on letters and digits
// only, ASCII case ignored ("BBC One HD" = "bbc one hd" = "BBC-One HD").
bool tunarr_names_match(const char *a, const char *b);

// The lineup entry for a Jellyfin channel, by its number and name.
//   - number and name both agree: that one;
//   - the number agrees and one name contains the other (a server can add
//     " HD"): that one, when it is the only such entry;
//   - only the name agrees: that one, when it is the only such entry.
// Anything else, or an entry the player cannot open, is no match: the
// channel then plays through Jellyfin as before.  A reply cut short is read
// as far as it goes.  On a match the stream URL goes to `url` (cap bytes).
bool tunarr_lineup_find(const char *json, int len, const char *number, const char *name,
                        char *url, int cap);

// How many entries the lineup has that the player could open (for the log).
int tunarr_lineup_count(const char *json, int len);
