# Tunarr channels, played directly

[Tunarr](https://github.com/chrisbenincasa/tunarr) makes TV channels out of a
media library and shows itself to Jellyfin as an HDHomeRun tuner. Through
Jellyfin alone, a Tunarr channel reaches the PS3 encoded twice: Tunarr encodes
it, then the server's Live TV transcode encodes it again for the console, and
every channel change waits for Jellyfin to open a new live stream.

Tunarr's own stream is already MPEG-TS. With its transcode set to something the
PS3 decodes, the app opens that stream itself and keeps Jellyfin for the channel
list, the guide and favourites. The picture is encoded once instead of twice,
channels change quicker and the server's computer does half the work.

## What to set up

1. **Tunarr on the Jellyfin server's computer, on port 8000** (its default).
   Anywhere else works too: see [Another address](#another-address).
2. **Tunarr added to Jellyfin as a tuner**, as Tunarr's own guide says: an
   HDHomeRun tuner at `http://<pc>:8000`, and an XMLTV guide at
   `http://<pc>:8000/api/xmltv.xml`. The app finds each channel by the number and
   name Jellyfin shows for it.
3. **A transcode the PS3 can decode** (Tunarr → Settings → FFmpeg → Transcode
   Configs, and each channel's transcode config):
   - Video format **H.264**, 8-bit. Not HEVC, not 10-bit.
   - Audio format **AAC** or **AC-3**. Not copy (the original track could be
     anything), not E-AC-3, Opus or MP3.
   - 1920×1080 or 1280×720. On Wi-Fi, 720p at about 4 Mbps is the safe choice;
     wired, 1080p at 8–10 Mbps is fine.

   Tunarr's default transcode config (H.264 1080p, AAC stereo) already works.
   Hardware encoding (AMF, VAAPI, NVENC, QSV) is fine: it is still H.264.

Settings → Live TV → **Tunarr Channels** is on by default. Off sends every
channel through Jellyfin as before.

## What happens

When a channel opens (from the list, from On Now, or by channel up/down), the app
asks Tunarr for `GET /lineup.json`, finds the channel and opens its
`/stream/channels/<id>.ts` URL with no server session. Matching (see
`source/api/tunarr.h`):

- number and name agree: that channel;
- the number agrees and one name contains the other: that channel, if it is the
  only one;
- only the name agrees: that channel, if no other has that name.

Anything else plays through Jellyfin. So do:

- every channel, for three minutes after Tunarr has not answered;
- a channel whose Tunarr stream would not open, or stopped twice (a format the
  console cannot decode never starts), for the rest of the run;
- a lineup URL the console cannot open (https, or a host name rather than an IP
  address).

A Tunarr channel gets no Jellyfin play session, so the server's dashboard does
not show it as playing. Tunarr's own dashboard does. The Live TV Quality setting
does not apply to it: Tunarr's transcode config decides the quality.

## Another address

To use a Tunarr that is not on the server's computer at port 8000, put its
address in `/dev_hdd0/tmp/jellyfin_tunarr.txt` (over FTP, next to the app's
other `jellyfin_*.txt` files), one line:

```
192.168.0.7:8000
```

It must be an IP address: the player opens streams by address only.

## Checking it

`player_log.txt` says what each channel did:

| Line | Meaning |
|---|---|
| `tunarr: lineup 12 channels in 40 ms; '5 Cartoons' found` | Tunarr has it; it plays directly |
| `live: through Tunarr` | The stream URL that follows is Tunarr's |
| `tunarr: ... not in it -- through Jellyfin` | No match; Jellyfin plays it |
| `tunarr: http://...:8000/lineup.json answered -1 ...` | Tunarr is not there; Jellyfin for three minutes |
| `tunarr: stream refused (...) -- through Jellyfin` | Tunarr would not stream it |
| `tunarr: the stream stopped twice -- through Jellyfin` | Usually a format the PS3 cannot decode |

## Not tested yet

This was written without a console or a Tunarr server to hand. The matching and
address rules have a host test (`tests/test_tunarr.cpp`, against a lineup in
Tunarr's format taken from its source), and the changed PS3 files compile against
the PSL1GHT headers, but it has not been built with the pinned toolchain or run
on a PS3. The first things to check on hardware: a channel opens and plays, channel
up/down stays on Tunarr, sound is right with both AAC and AC-3, and a Tunarr
programme boundary does not stall the picture.
