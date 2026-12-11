#pragma once

#include <ppu-types.h>
#include <sys/thread.h>

#include "jellyfin_api.h"
#include "player_hud.h"
#include "stream_local.h"
#include "dl_library.h"
#include "local_probe.h"
#include "local_sidecar.h"

// A subtitle track that is a file beside the video, not a track of it (PlayerLocal.sidecar).
#define LOCAL_SIDECAR_BASE 0x10000
static inline bool local_is_sidecar(int index) { return index >= LOCAL_SIDECAR_BASE; }

// -------------------------------------------------------
// Thread context structs (core/player.cpp spawns, threads/player_threads.cpp runs)
// -------------------------------------------------------

struct DecodeCtx {
    volatile bool *playing;
    int           *frame_count;  // read-only for heartbeat (benign race)
    int            sock;
    volatile bool *dec_run;      // seek-only stop flag; cleared to pause just this thread
    volatile bool *ended;        // live: set when the stream ends, and playback
                                 // goes on; NULL = the end stops playback once
                                 // what is buffered has played
    volatile bool *paused;       // the drain at the end waits while paused
};

struct AudioCtx {
    volatile bool *playing;
    volatile bool *paused;
    volatile bool *hold;     // the first picture is not up yet: the sound waits for it
};

struct UploadCtx {
    volatile bool *playing;
    u32 fw, fh;
};

void decode_thread_fn(void *arg);
void audio_thread_fn(void *arg);
void upload_thread_fn(void *arg);

// Playback-state reporter — posts position to Jellyfin every ~10 s so the
// server's Continue Watching list tracks PS3 playback.
//
// It is detached and a report can block for up to ~24 s, so it may outlive
// show_player().  It therefore reads only g_prog -- static storage the
// display loop keeps current -- never the PlayerState on show_player's stack.
// arg = the g_prog.gen it was started for; a new playback bumps gen and an
// old thread still finishing a report then exits instead of reporting on.
struct ProgressShared {
    volatile u32  gen;
    volatile bool playing;
    volatile bool paused;
    volatile bool pos_valid;    // false mid-seek: the position is unstable
    volatile u64  base_us;      // PlayerState.play_base_us
    char          item[64];
    char          sess[64];
    char          live_id[128]; // Live TV: the opened stream, "" otherwise (98 chars)
    // Live TV: what is on now and next, fetched by the reporter so the display
    // never waits on the network.  It fills these only while guide_ready is
    // false and sets it last; the display loop reads them and clears it.
    volatile bool live;
    volatile bool guide_ready;
    char          guide_channel[40];
    char          guide_now[128];
    u64           guide_now_start, guide_now_end;
    char          guide_next[96];
};
extern ProgressShared g_prog;
void progress_thread_fn(void *arg);

// -------------------------------------------------------
// Per-session player state, shared between the core/ files.
// One instance lives in show_player() for the playback session.
// -------------------------------------------------------

// Which popup menu the HUD is showing — decides what a
// HUD_ACTION_MENU_SELECT applies to.
enum { PLAYER_MENU_NONE, PLAYER_MENU_AUDIO, PLAYER_MENU_SUBS, PLAYER_MENU_CHAPTERS,
       PLAYER_MENU_OPTIONS };

// R2/L2 tap/hold seek input state (core/player_seek.cpp).
enum { SEEK_IDLE, SEEK_PRESS, SEEK_SCRUB };
struct PlayerSeekInput {
    int  state;             // SEEK_IDLE / SEEK_PRESS / SEEK_SCRUB
    int  dir;               // +1 = fwd, -1 = back
    u64  press_us;          // when the current press began
    u64  active_us;         // last frame the trigger read as down
    u64  scrub_step_us;     // last scrub accumulation time
    s32  pending_secs;      // queued offset, seconds
    u64  tap_gate_us;       // tap batch deadline (0 => none)
    bool commit_now;        // release -> commit the reopen now
    bool scrub_resume;      // was playing when this scrub began
    bool resume_after_seek; // unpause once the seek lands
    bool pad;               // the d-pad on the scrub bar is driving this, not R2 / L2
    s64  scrub_ms;          // the held scrub's offset from where it began
    u64  scrub_t0_us;       // when it began or last changed direction
    u64  scrub_last_us;     // when it last moved
};

// A local file instead of a server stream: a downloaded media.ts (Stage 4), or
// a video file from a drive or the Media browser.  Filled by
// show_player_offline / show_player_file (core/player_local.cpp); NULL on the
// online path, which then runs exactly as it always did.
struct PlayerLocal {
    char             path[256];
    char             label[64];     // HUD/version label ("Offline")
    StreamLocalIndex idx;           // transport streams: measured from the file at open
    DlLocalPlan      plan;          // frame ceiling, runtime, download gate
    // A file probed by show_player_file.  A download leaves these zero: a transport stream
    // by construction, whose one audio track is the one that was downloaded.
    LocalContainer   container;     // LM_NONE and LM_TS read alike
    int              video_id;      // Matroska: the video track number
    bool             have_tracks;
    JFTracks         tracks;        // the audio the player can decode, and a Matroska file's subtitles it can draw;
                                    //   index = track number / PID
    int              start_audio;   // position in tracks.audio the session starts on
    LocalSubKind     sub_kind[JF_MAX_STREAMS];   // LS_SRT / LS_ASS / LS_PGS of each of tracks.subs
    int              start_sub;     // position in tracks.subs the session starts on (a forced one in the audio's language), -1 = off
    // SubRip files beside the video (local_sidecar.h): tracks.subs entries whose index is
    // LOCAL_SIDECAR_BASE + k read sidecar[k] whole, with no reopen.
    char             sidecar[SIDECAR_MAX][256];
    int              n_sidecar;
    // Direct play: the file is on the server, read over HTTP (net/http_file.h).  The
    // session is still the server's, so it reports progress as any stream does.
    bool             net;
    char             session_id[64];
    char             source_id[96];
};

// Direct play of an online item (player_local.cpp).  False, with nothing started,
// when it is off or the file cannot be played this way: the server stream is next.
bool player_direct_try(const JFItem *item, u32 resume_secs, const char *media_source_id);

struct PlayerState {
    const PlayerLocal *local;    // NULL = online
    // A Live TV channel: no length, no seeking, a fresh stream on every
    // reopen.  `item` is the channel and changes when the channel does.
    bool     live;
    volatile bool stream_ended;  // live: the decode thread reached the end
    bool     open_cancelled;     // the last reopen ended because the user pressed O
    bool     live_no_copy;       // live: the server refused a copy; re-encode this session
    // Live TV through Tunarr (api_tunarr.h): the channel's own stream, opened
    // without Jellyfin; "" when Jellyfin serves it.  live_number is the
    // channel's number for matching it, and tunarr_strikes the times that
    // stream stopped on its own (two and the channel goes through Jellyfin).
    char     live_number[16];
    char     tunarr_url[256];
    int      tunarr_strikes;
    const JFItem *item;
    u32      req_w, req_h;       // transcode size (H.264 level 3.1 cap)
    char     session_id[64];     // Jellyfin PlaySessionId (re-minted per seek)
    unsigned total_secs;         // item runtime (0 = unknown)

    // Selectable audio/subtitle tracks (HUD AUDIO + CC popup menus).
    // cur_* are positions in the tracks arrays; -1 = server default / off.
    JFTracks tracks;
    bool     have_tracks;
    int      cur_audio;
    int      cur_sub;
    // True when cur_sub names a TEXT track this app draws itself rather than
    // one the server has to burn in.  Decided from the stream's Codec at
    // selection time; see build_stream_url() for why it changes the URL.
    bool     sub_is_text;
    // Same idea for a PGS bitmap track drawn on-device (subtitles_pgs.h) --
    // a separate flag rather than folding into sub_is_text because the
    // fetch/decode/draw paths are entirely different, but build_stream_url()
    // treats both identically: either one means "do not ask for burn-in".
    bool     sub_is_pgs;
    int      menu_kind;          // PLAYER_MENU_*

    // The version chosen before playback.  Only the active source is retained;
    // the full list belongs to the info screen and never enters the player.
    JFMediaSource source;

    int      sock;
    volatile bool playing;
    volatile bool paused;
    volatile bool dec_run;       // decode-thread stop flag (toggled on seek)
    int      frame_count;

    // Absolute media time (us) corresponding to the current stream's PTS 0.
    // Jellyfin restarts the transcode PTS at 0 on the initial open and on every
    // seek, so the audio clock alone is stream-relative. Absolute position is
    // play_base_us + audio_get_clock_us(); the base advances on each seek.
    u64      play_base_us;
    int      seek_dbg_frames;    // >0: log HUD elapsed for this many frames
    // When a seek lands while the video is PAUSED, the normal display gate
    // (which requires !paused) won't swap in the new frame, so the screen would
    // stay frozen on the pre-seek image.  This one-shot forces a single flip
    // after a paused seek so the user sees the target position.
    bool     show_seek_frame;
    u64      det_timeout_start;  // fps-detection timeout for Bresenham fallback

    DecodeCtx        dec_ctx;
    sys_ppu_thread_t dec_tid;

    PlayerSeekInput seek;

    // What L1 / R1 (and Options' Next / Previous Episode) can go to, and the
    // names Options shows for them ("" when the chain gave none).
    bool     has_next, has_prev;
    char     next_name[96], prev_name[96];
};

// The server can list this item's chapters: anything it serves, direct play
// included.  Not a live channel, nor a file on a drive.
static inline bool player_has_chapters(const PlayerState *ps) {
    return ps->item && !ps->live && (!ps->local || ps->local->net);
}

// The player body; show_player() is the online entry (local == NULL).
void show_player_run(const JFItem *item, u32 resume_secs,
                     const char *media_source_id, const PlayerLocal *local);

// core/player_local.cpp -- (re)open ps->local's file at the entry nearest
// target_us, setting ps->sock and ps->play_base_us (where it really landed).
bool player_local_open(PlayerState *ps, u64 target_us);
// Loads the sidecar subtitle file of tracks.subs[sub] (local_is_sidecar(index)) as the cues.  False, with the
// subtitles off, when it cannot be read.
bool player_local_load_sidecar(PlayerState *ps, int sub);

// -------------------------------------------------------
// core/player_session.cpp — session helpers
// -------------------------------------------------------

// Wait-for-O error screen.
void show_error(const char *line1, const char *line2);

// plog() truncates every line at 127 chars; log long URLs in ~100-char chunks.
void plog_url(const char *tag, const char *url);

// Jellyfin MediaStream index of the current audio/subtitle selection (-1 = none).
int  player_audio_stream_idx(const PlayerState *ps);
int  player_sub_stream_idx(const PlayerState *ps);
const JFMediaSource *player_current_source(const PlayerState *ps);

// Build the transcode stream URL — used for the initial open and every seek.
// start_ticks is in Jellyfin's 100-ns units (seconds * 10,000,000).
void build_stream_url(char *url, int url_sz, const PlayerState *ps,
                      u64 start_ticks);

// Feed TS packets until the jitter buffer holds JBUF_PREFILL frames.
// fatal_on_eof: a network error stops playback (initial open) instead of
// just ending the prefill (seek re-prime).  guard_max bounds the loop.
void player_prefill(PlayerState *ps, bool fatal_on_eof, int guard_max);

// Live TV: ask Tunarr for this channel's own stream (player_seek.cpp).  True
// with ps->tunarr_url set and ps->source made the Tunarr one (no session, no
// live stream id); false with tunarr_url "" when Jellyfin is to serve it.
// Blocking: one small request to Tunarr.
bool player_tunarr_resolve(PlayerState *ps);

// -------------------------------------------------------
// core/player_menu.cpp — AUDIO / CC track popup handling
// -------------------------------------------------------

// Handle HUD_ACTION_AUDIO_TRACK / SUBTITLE / MENU_SELECT.  Returns the action
// still to perform: HUD_ACTION_SEEK when a track change needs a 0-delta
// reopen, otherwise HUD_ACTION_NONE (or act unchanged if not menu-related).
HudAction player_handle_menu_action(PlayerState *ps, HudAction act);

// START: the Options menu over the player (Chapters, Audio / Subtitles,
// Picture, Playback Statistics, Next / Previous Episode, Skip Intros / Credits;
// Picture and Statistics on a live channel).  START again closes it.  row: the
// row the cursor starts on.
void player_open_options(PlayerState *ps, int row);

// Remembered audio/subtitle track choice, for the rest of this app run (not
// persisted to disk -- a binge session is the whole point; surviving a
// relaunch is not). Matched by exact JFTracks label rather than index or
// language, because Jellyfin's DisplayTitle is stable across episodes of the
// same show while stream indices are not, and a fuzzy match risks silently
// landing on the wrong track. Only ever set from a track the user actually
// picked (see player_menu.cpp), so applying it can never surprise the user
// with a track they did not choose themselves at some point this session.
void track_pref_note_audio(const JFStream *s);
void track_pref_note_sub(const JFStream *s);   // NULL = "subtitles off"

// Index into tracks->audio[]/subs[] matching the remembered preference, or
// -1 if there is none yet or nothing in this title matches. The subtitle
// match additionally requires a TEXT codec (jf_sub_is_text) -- a remembered
// preference must never silently trigger the burn-in transcode path.
int  track_pref_find_audio(const JFTracks *tracks);
int  track_pref_find_sub(const JFTracks *tracks);

// -------------------------------------------------------
// core/player_seek.cpp — seek input machine + seek execution
// -------------------------------------------------------

// Queue one HUD-originated tap (X on Rew/FF) into the pending-seek batch.
void player_seek_queue_tap(PlayerState *ps, int delta_secs);

// Run the R2/L2 tap/hold state machine and the commit gate for one frame.
// Returns HUD_ACTION_SEEK when the accumulated seek should fire now.
HudAction player_seek_input_update(PlayerState *ps, HudAction act);

// Execute the pending seek: stop decode thread, flush, stop the server
// transcode, mint a fresh PlaySessionId, reopen at the target, re-prime,
// respawn decode.  Returns false when playback must abort.
bool player_execute_seek(PlayerState *ps);

// -------------------------------------------------------
// core/player_display.cpp — per-vblank display step
// -------------------------------------------------------

// Movian-style duration-consumption gate, frame swap, GPU draw, HUD overlay,
// and the playback diagnostics.  Call once per display-loop iteration.
void player_display_frame(PlayerState *ps);

// -------------------------------------------------------
// threads/player_threads.cpp — decode-thread spawn (initial + post-seek)
// -------------------------------------------------------

bool player_spawn_decode(PlayerState *ps);
// Startup or reconnect: bounded, rate-based live reserve while output is paused.
bool player_live_preroll(PlayerState *ps, bool startup);

// Compressed read-ahead ring (player_threads.cpp).  Allocated per playback
// from whatever memory is free and released on teardown; this is the buffer
// that rides out a server delivering its transcode below real time, so a
// bigger one is strictly better until it starves the rest of the app.
// decode_ring_fill()/cap() are in PACKETS and drive the pre-roll wait.
bool decode_ring_alloc(u32 want_bytes);
void decode_ring_free(void);
int  decode_ring_fill(void);
int  decode_ring_cap(void);
// Programme time received since the stream (re)opened, from its PCR; 0 until one arrives.
unsigned decode_ring_pcr_ms(void);

// -------------------------------------------------------
// GPU blit state (defined in gpu/player_gpu.cpp)
// -------------------------------------------------------

// Planar YUV plane textures: [dbuf][plane 0=Y 1=Cb 2=Cr].
extern volatile u8  * s_yuvA_buf[2][3];  extern u32 s_yuvA_off[2][3];
extern volatile u8  * s_yuvB_buf[2][3];  extern u32 s_yuvB_off[2][3];
extern volatile int   s_vid_disp_idx;
extern volatile bool  s_vid_frame_ready;
extern volatile u32   s_vid_uploaded_seq;
extern volatile bool  s_vid_b_present;

bool vid_gpu_init(u32 fw, u32 fh);   // false: VRAM allocation failed (already released)
void vid_gpu_free(void);
void vid_gpu_draw(bool render_blend, float blend_factor, u32 fw, u32 fh);
// The loading spinner over the video (player.cpp), GPU phase; and the seek
// reopen's stream_open wait callback that draws it (Circle cancels).
void player_spinner_gpu(float t);
bool player_seek_wait(unsigned elapsed_ms);
