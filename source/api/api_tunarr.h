#pragma once

// Tunarr direct play, console side.  tunarr.h says why and how a channel is
// matched; this is the setting, the request to Tunarr and the fallbacks.
//
// Where Tunarr is: the address in jellyfin_tunarr.txt when that file exists
// (one line, "192.168.0.7" or "192.168.0.7:8000"), else the Jellyfin server's
// own host on port 8000, Tunarr's default.

// Settings > Live TV > Tunarr Direct.  On by default: with no Tunarr on the
// server's computer the first channel costs one refused connection and every
// channel plays through Jellyfin as before.
bool tunarr_direct_enabled(void);
void tunarr_direct_toggle(void);

// The Tunarr stream for a Jellyfin channel (its id, number and name), or
// false to play it through Jellyfin.  Blocking: one small request to Tunarr,
// which a thread armed with http_cancel_arm() can have cancelled.  After
// Tunarr has not answered it is not asked again for a few minutes.
bool tunarr_direct_url(const char *channel_id, const char *number, const char *name,
                       char *url, int cap);

// That channel's Tunarr stream would not open or play: it goes through
// Jellyfin for the rest of this run.
void tunarr_direct_failed(const char *channel_id);
