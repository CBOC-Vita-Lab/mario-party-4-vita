/* Mario Party 4 multiplayer: game hooks (design: docs/NET.md).  Session rules:
 *   Party Mode + Mini-Game Mode only, everything unlocked (the session's own GWGameStat is built, never copied from a save), the next console hosts when the
 *   host drops (engine), a dropped player is a CPU after 20 s (engine; tests shorten it), the party goes on.
 *
 * What this file does:
 *   1. PADRead sync       mp5net_game_pad(): once per retrace (the game's one input point, pad.c PadReadVSync) it hands this console's local seats to
 *                         mp5net_tick_begin and returns the four SYNCED channels; a seat that is not a human reads "no controller".
 *   2. begin / end        mp5net_game_ovl_start(): at the start of mentdll / mgmodedll the begin barrier, then on EVERY console on the same logical frame the
 *                         same game state (GWGameStat, GWSystem, GWPlayer, GWPlayerCfg, board statics, generators, session clock); at the mode select everything
 *                         goes back.
 *   3. seats decide       a connected seat is a human, every other seat a CPU, on the boards and at the start of every overlay (seats_apply).
 *   4. memory card        SaveEnableF is 0 on every console during a session: the game asks for no card and writes nothing.  The board data of each turn goes to
 *                         net/party.sav instead (continue the last online party).  The player's own save comes back at the end, with the earnings merged in.
 *   5. idle player        60 s without a press on the own turn: a CPU plays the seat until its player presses something.
 *   6. stall banner       the Mp5netCallbacks (on_stall -> stall_overlay model, Leave, "left" toast).
 *   7. host test entry    MP5_NET_ROLE=host|guest (below), no UI.
 *
 * Host test entry (all optional except ROLE):
 *   MP5_NET_ROLE=host|guest        enables it.  The game boots with its own pad script to the mode select; then the lobby opens (plain UDP link)
 *   MP5_NET_PORT=<udp port>        this console's UDP port (several instances on one machine need different ports; host default 24506)
 *   MP5_NET_HOST=<ip[:port]>       guest: the host's address (default 127.0.0.1:24506)
 *   MP5_NET_SEATS=<1..4>           seats this console brings (default 1)
 *   MP5_NET_CONSOLES=<2..4>        host: start when this many consoles are in the room (default 2)
 *   MP5_NET_MODE=party|minigame    what the host starts (default party)
 *   MP5_NET_SEED=<n> MP5_NET_EPOCH=<unix s>   session seed / epoch (host; default 0x13579bdf and 1767225600)
 *   MP5_NET_NAME=<name> MP5_NET_VERSION=<text> MP5_NET_FP=<fingerprint> MP5_NET_DELAY=<0 auto|1..16> MP5_NET_DROP_MS=<ms> (default 20000)
 *   MP5_NET_SETTLE=<frames>        frames to stay at the mode select before the lobby opens (default 150)
 *   MP5_NET_SESSION_SAVE=<file>    where the session card mirrors its writes (default $MP5_NET_DIR/session.sav, Vita <data root>/net/session.sav)
 *   MP5_NET_EXIT=1                 quit the process when the session ended and the game is back at the mode select
 *   MP5NET_CK_LOG=<file>           (engine) one "frame digest" line per frame: two consoles' files must be identical
 *   MP5_NET_DIGEST_LOG / MP5_NET_STATE_LOG   (M0-1) field-level digest logs for hunting a desync
 *   MP5_NET_DIR=<dir>              this console's net folder (party.sav); MP5_NET_CONTINUE=1 (host): continue the party of party.sav */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <dolphin.h>
#include "game/object.h"
#include "game/objsub.h"
#include "game/gamework_data.h"
#include "game/gamework.h"
#include "game/audio.h"
#include "game/armem.h"
#include "game/card.h"
#include "game/data.h"
#include "game/hu3d.h"
#include "game/pad.h"
#include "game/saveload.h"
#include "game/flag.h"
#include "game/window.h"
#include "game/wipe.h"
#include "game/board/main.h"
#include "datadir_enum.h"
#include "mp5net_game.h"
#include "mp5net_hub.h"
#include "mp5net_digest.h"
#include "mp5net_save.h"
#include "game/process.h"
#include "stall_overlay.h"
#include "port/test_env.h"
#include "port/game_id.h"

extern void mp5net_det_enter(u32 seed, OSTime epoch, int hist_ovl);
extern void mp5net_det_leave(void);
extern int HuMemPortZeroNew;   /* memory.c: 1 = a new heap block is all zero */
extern void mp5net_det_resync(u32 seed);                          /* M5-2: reseed the generators after a turn-boundary resync */
extern u32 mp5net_replay_pad(PADStatus *st, u32 mask);          /* M0-3 (runtime/net_replay.c): record / replay of the pads the game sees */
extern u32 GlobalCounter;
extern s32 SaveEnableF;
extern OMOVL mgSeqOvlPrev;                                      /* src/game/minigame_seq.c */
extern s32 charVoiceGroupStat[8];                               /* src/game/audio.c */
extern void HuSysVWaitSet(s16 vcount);
extern void host_log(const char *fmt, ...);
extern void host_request_quit(void);
extern void hdnet_sleep_us(unsigned us);                        /* vendor/hdnet_tx_udp.cpp (C linkage) */
extern void port_audio_cadence_reset(void);                    /* audio/port_audio.c (M0-7): restart the 200-cycles-per-60-frames phase */
extern void port_audio_set_lockstep(int on);                   /* audio/port_audio.c: per-tick mix for the session */
extern void host_card_session_begin(const char *path);          /* runtime/card_host.c (M0-7) */
extern void host_card_session_end(void);
extern int host_card_session_active(void);
extern int host_pad_state(int chan, u16 *button, s8 *sx, s8 *sy, s8 *cx, s8 *cy);   /* runtime/pad_script.c (the scripted pad of the host build) */
#ifdef TARGET_VITA
extern int mp5_seats_begin_session(unsigned owned_seats, unsigned present_devs);   /* vita/src/pad_seats.c (M1-1) */
extern void mp5_seats_end_session(void);
extern unsigned mp5_padmap_device_mask(void);
#endif

#define NSEAT 4
#define VERSION_DEFAULT "1.0"
#define IS_BOARD(ovl) ((ovl) >= DLL_w01dll && (ovl) <= DLL_w06dll)
#define IS_MINIGAME(ovl) ((ovl) >= DLL_m401dll && (ovl) <= DLL_m463dll)
#define IS_SETUP(ovl) ((ovl) == DLL_mentdll || (ovl) == DLL_mgmodedll)     /* the party / mini-game menus: they keep their own copy of who is human */
#define FLAG_TUTORIAL FLAG_ID_MAKE(1, 11)
#define FLAG_BOARD_STARTED FLAG_ID_MAKE(1, 0)
#define IDLE_WARN 3000                /* frames of the own turn without a press: 50 s, then 10 s of warning */
#define IDLE_TAKE 3600
#define OPT_VER 1
#define OPT_HEAD 12                   /* the host's options after the hub's rule block: ver, custom pack on, has board, 0, mg_custom[2] (little endian) */
#define PARTY_SAV_MAGIC 0x3150344Du   /* "M4P1" */
#define RECORD_N 15                   /* GWGameStat.mg_record */
#define PARTY_DATA_SIZE (SL_BOARD_BLOB_SIZE + 4 * RECORD_N)   /* the board part of the save, then the minigame records (little endian) */
#define GC_UNIX_OFFSET 946684800ull   /* seconds between 1970 and 2000 (OSTime epoch) */

/* ---- state ------------------------------------------------------------------------------------------------------------------------------- */
static struct {
    int armed;              /* MP5G_KIND_*: begin when that overlay starts */
    int active;             /* session between begin and end */
    int lockstep;           /* the engine is running (a lone survivor goes on with lockstep = 0) */
    int frame_open;         /* tick_begin done for the current frame, tick_end not yet */
    int32_t frame;          /* lockstep frame in progress */
    int flush;              /* retraces still to answer with neutral pads before lockstep frame 0 (clears the pad history of the local console) */
    int have_cache;
    u32 cache_retrace;
    PADStatus cache[NSEAT];
    u32 cache_mask;
    int start_wait;         /* a rejoin: neutral pads until the party menu runs, there lockstep frame 0 (retraces waited so far; 0 = no wait) */
    u32 start_seed;         /* ... and the generators, frame counter and session clock start again from this seed */
    int no_digest;          /* lockstep frames in a row without a digest: the check is not running */
    u32 last_digest_frame;  /* digest frame already sent as a checksum */
    int first_seat, nseats;
    int kind;
    u32 end_dll;            /* overlay whose start ends the session */
    char end_text[160];
    /* saved local state, restored at the end */
    GameStat gw_saved;
    SystemState sys_saved;
    PlayerState player_saved[4];
    PlayerConfig cfg_saved[4];
    u8 *savebuf_saved;
    s32 save_enable_saved;
    u64 serial_saved;
    u8 box_saved;
    s16 slot_saved;
    int saved_ok;
    int merge_pending;      /* the party ended: the earnings were merged into GWGameStat, the save still has to be written (from a game process at the mode select) */
    int merge_proc_up;
    int rejoin_continue;    /* M5-4: the party menu is about to run, take its Continue path at once (this console rejoins) */
    int board_reset;        /* the DOL's board statics go back to their boot values when the next overlay starts (no board runs then) */
    int modesel;            /* the mode wheel is up and takes input (modesel.c): the only place a session can start from */
    u8 seat_cpu[NSEAT];     /* the seat has no human in lockstep: empty from the start, or its console was dropped */
    u8 seat_gone_here[NSEAT]; /* it was dropped while the current overlay was running */
    u8 idle_cpu[NSEAT];     /* a CPU plays for a human who does nothing (2: the human is back, not handed over yet) */
    int idle_n[NSEAT];
    int idle_player;
    PADStatus idle_last[NSEAT];
    int gone_step[NSEAT];   /* steps since a CPU took this seat over, 0 = none did, or long ago (gone_pads) */
} G;

static Mp5netCallbacks s_cb;
static void (*s_present)(const Mp5StallModel *);
static unsigned (*s_stall_pad)(void);
static Mp5StallModel s_toast_model;
static int s_toast_up;

int mp5net_game_active(void) { return G.active; }
const char *mp5net_game_end_text(void) { return G.end_text; }
void mp5net_game_set_stall_present(void (*present)(const Mp5StallModel *m)) { s_present = present; }
void mp5net_game_set_stall_pad_source(unsigned (*pad_bits)(void)) { s_stall_pad = pad_bits; }

static u32 fnv32(const char *s, u32 h)
{
    for (; *s; s++) { h ^= (u8)*s; h *= 16777619u; }
    return h;
}

/* ---- stall banner glue (M2-3 notes) -------------------------------------------------------------------------------------------------------- */
static unsigned default_stall_pad(void)
{
    unsigned bits = 0;
    int k;
    for (k = 0; k < G.nseats && k < NSEAT; k++) {
        u16 b; s8 sx, sy, cx, cy;
        if (host_pad_state(k, &b, &sx, &sy, &cx, &cy)) bits |= b;
    }
    return bits;
}

static int now_ms_clock(void) { static int t; return t += 16; }

static void on_stall_cb(int stalled_ms, void *ud)
{
    static int s_last = -1;
    static int s_logged;
    Mp5StallIn in;
    Mp5StallModel m;
    Mp5netConsoleInfo ci;
    int i, found = -1, me = mp5net_my_slot();
    (void)ud;
    if (mp5net_state() == MP5NET_REJOINING) {   /* this console was dropped and asked to come back: waiting for the party's next turn (M5-4) */
        if (mp5_stall_rejoin_update(1, stalled_ms, s_stall_pad ? s_stall_pad() : default_stall_pad(), &m) == 2) {
            host_log("mp5net: the player gave up rejoining");
            mp5net_leave();
            mp5_stall_rejoin_reset();
            return;
        }
        if (s_present) s_present(&m);
        else if (!s_logged) { s_logged = 1; host_log("mp5net: rejoin banner: %s | %s", m.title, m.sub); }
        return;
    }
    found = mp5net_waiting_for();
    if (mp5net_resync_waiting() && stalled_ms < 10000) {   /* waiting at the turn boundary: the game's own words, and who it is for; after 10 s the window below, with Leave */
        char t[96];
        if (stalled_ms > 1500 && found >= 0 && mp5net_console_info(found, &ci)) snprintf(t, sizeof t, "Waiting for %s.", ci.name[0] ? ci.name : "a player");
        else snprintf(t, sizeof t, "The party goes on in a moment.");
        mp5_stall_message("Getting back in sync", t, stalled_ms, &m);
        if (s_present) s_present(&m);
        else if (!s_logged) { s_logged = 1; host_log("mp5net: stall banner: %s | %s", m.title, m.sub); }
        return;
    }
    if (stalled_ms < s_last) { mp5_stall_reset(); s_logged = 0; }
    s_last = stalled_ms;
    memset(&in, 0, sizeof in);
    in.stalled_ms = stalled_ms;
    in.reconnecting = mp5net_state() == MP5NET_RECONNECTING;
    in.silent_ms = -1;   /* the engine does not expose the peer's last-packet age yet (M2-3 open item 1): the wait time stands in */
    in.drop_ms = 20000;
    for (i = 0; i < MP5NET_MAX_CONSOLES && found < 0; i++) {
        if (i == me || !mp5net_console_info(i, &ci)) continue;
        if (ci.present && !ci.dropped && !ci.leaving && !ci.connected) { found = i; break; }
        if (found < 0 && ci.present && !ci.dropped && !ci.leaving) found = i;   /* talking but slow: the first other console */
    }
    in.name = (found >= 0 && mp5net_console_info(found, &ci)) ? ci.name : NULL;
    in.buttons = s_stall_pad ? s_stall_pad() : default_stall_pad();
    if (mp5_stall_update(&in, &m)) {   /* the player chose Leave */
        mp5net_log("game: Leave chosen in the stall banner");
        mp5net_leave();
        mp5_stall_end();
        return;
    }
    if (m.visible) {
        if (s_present) s_present(&m);
        else if (!s_logged || m.stage != s_logged) { s_logged = m.stage ? m.stage : 1; host_log("mp5net: stall banner: %s | %s%s", m.title, m.sub, m.leave_offered ? " | Leave offered" : ""); }
    }
}

static void on_event_cb(int event, int arg, void *ud)
{
    Mp5netConsoleInfo ci;
    (void)ud;
    if (event == MP5NET_EV_PEER_DROPPED) {
        if (mp5net_console_info(arg, &ci)) {
            mp5_stall_toast(ci.name, now_ms_clock(), 4000);
            s_toast_up = 1;
            host_log("mp5net: %s left. A computer player takes over.", ci.name);
        }
        mp5_stall_end();
    } else if (event == MP5NET_EV_STATE) {
        if (arg == MP5NET_RUNNING || arg == MP5NET_ENDED) mp5_stall_end();
    } else if (event == MP5NET_EV_RECONNECTED) {
        mp5_stall_end();
    } else if (event == MP5NET_EV_PEER_REJOINED) {
        if (arg == mp5net_my_slot()) {
            mp5_stall_toast_text("You are back in the party.", now_ms_clock(), 4000);
            host_log("mp5net: this console is back in the party");
        } else if (mp5net_console_info(arg, &ci)) {
            mp5_stall_toast_back(ci.name, now_ms_clock(), 4000);
            host_log("mp5net: %s is back. Their seat is theirs again.", ci.name);
        }
        s_toast_up = 1;
    } else if (event == MP5NET_EV_HOST_CHANGED) {
        char t[96];
        host_log("mp5net: console %d is the acting host now", arg);
        if (arg == mp5net_my_slot()) snprintf(t, sizeof t, "You are the host now.");
        else if (mp5net_console_info(arg, &ci)) snprintf(t, sizeof t, "%s is the host now.", ci.name[0] ? ci.name : "A player");
        else t[0] = 0;
        if (t[0]) { mp5_stall_toast_text(t, now_ms_clock(), 4000); s_toast_up = 1; }
    } else if (event == MP5NET_EV_DESYNC && mp5net_lockstep()) {
        mp5_stall_toast_text(G.kind == MP5G_KIND_PARTY ? "The game got out of sync. It is fixed at the end of this turn." : "The game got out of sync. Leave and start again to fix it.", now_ms_clock(), 5000);
        s_toast_up = 1;
    }
}

const Mp5netCallbacks *mp5net_game_callbacks(void)
{
    s_cb.on_event = on_event_cb;
    s_cb.on_stall = on_stall_cb;
    s_cb.ud = NULL;
    return &s_cb;
}

int mp5net_game_toast(Mp5StallModel *out)
{
    if (!s_toast_up) return 0;
    mp5_stall_toast_tick(now_ms_clock(), &s_toast_model);
    if (!s_toast_model.toast) { s_toast_up = 0; return 0; }
    if (out) *out = s_toast_model;
    return 1;
}

/* ---- the host's options (rule block) ----------------------------------------------------------------------------------------------------- */
typedef struct { int custom_on, has_board; u32 custom[2]; const u8 *board; } SessOpt;

static u32 rd32le(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static void wr32le(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

/* What a party goes on from (turn boundary, rejoin, continue): the board part of the save and the minigame records.  A record that only some consoles know makes them
 * go apart in the next minigame that shows or beats it (N9).  Which minigames are unlocked needs no place here: in a session all are, on every console. */
_Static_assert(sizeof GWGameStat.mg_record == 4 * RECORD_N, "the records changed");
static const u32 k_record_top[RECORD_N] = { 35999, 35999, 35999, 35999, 999, 35999, 35999, 35999, 35999, 99, 35999, 99, 99, 35999, 99 };   /* what the records page can show (mpex.c) */
static int party_data_get(u8 *out, int cap)
{
    int i;
    if (cap < PARTY_DATA_SIZE || SLBoardBlobGet(out, cap) != SL_BOARD_BLOB_SIZE) return -1;
    for (i = 0; i < RECORD_N; i++) {
        u32 v = GWGameStat.mg_record[i];
        wr32le(out + SL_BOARD_BLOB_SIZE + 4 * i, v > k_record_top[i] ? k_record_top[i] : v);
    }
    return PARTY_DATA_SIZE;
}

static int party_data_check(const u8 *in, int len)   /* 0 = usable; the bytes come from another console */
{
    int i, r;
    if (len != PARTY_DATA_SIZE) return -1;
    if ((r = SLBoardBlobCheck(in, SL_BOARD_BLOB_SIZE)) != 0) return r;
    for (i = 0; i < RECORD_N; i++) if (rd32le(in + SL_BOARD_BLOB_SIZE + 4 * i) > k_record_top[i]) return -8;
    return 0;
}

static int party_data_set(const u8 *in, int len)
{
    u32 now[RECORD_N];
    int i;
    if (party_data_check(in, len) != 0 || SLBoardBlobSet(in, SL_BOARD_BLOB_SIZE) != SL_BOARD_BLOB_SIZE) return -1;
    for (i = 0; i < RECORD_N; i++) {
        now[i] = rd32le(in + SL_BOARD_BLOB_SIZE + 4 * i);
        if (now[i] != GWGameStat.mg_record[i]) host_log("mp5net: minigame record %d: %u here, %u in the party", i, (unsigned)GWGameStat.mg_record[i], (unsigned)now[i]);
    }
    mp5net_save_records_replaced(GWGameStat.mg_record, now);
    memcpy(GWGameStat.mg_record, now, sizeof now);
    return len;
}

/* The bytes come from the host's console (authenticated and hashed by the engine, not trusted): 0 = usable. */
static int opt_parse(const u8 *d, int len, SessOpt *o)
{
    memset(o, 0, sizeof *o);
    if (!d || len < OPT_HEAD || d[0] != OPT_VER || d[1] > 1 || d[2] > 1 || d[3]) return -1;
    if (len != OPT_HEAD + (d[2] ? (int)PARTY_DATA_SIZE : 0)) return -2;
    o->custom_on = d[1];
    o->custom[0] = rd32le(d + 4);
    o->custom[1] = rd32le(d + 8);
    if (d[2]) {
        o->has_board = 1;
        o->board = d + OPT_HEAD;
        if (party_data_check(o->board, PARTY_DATA_SIZE) != 0) return -3;
    }
    return 0;
}

static int party_sav_load(u8 *blob);

int mp5net_game_host_start(int kind, int with_board, unsigned seed, u64 epoch)
{
    Mp5HubRules r;
    u8 d[OPT_HEAD + PARTY_DATA_SIZE];
    int len = OPT_HEAD;
    memset(&r, 0, sizeof r);
    r.unlock_all = 1;
    r.mg_inst = GWGameStat.party_pause.explain_mg;
    r.mg_com = GWGameStat.party_pause.show_com_mg;
    r.mg_pack = GWGameStat.party_pause.mg_list > 2 ? 0 : GWGameStat.party_pause.mg_list;
    r.mess_speed = GWGameStat.party_pause.mess_speed > 2 ? 1 : GWGameStat.party_pause.mess_speed;
    r.save_mode = 1;
    if (r.mg_pack == 2 && !GWGameStat.customPackEnable) r.mg_pack = 0;
    memset(d, 0, sizeof d);
    d[0] = OPT_VER;
    d[1] = GWGameStat.customPackEnable;
    wr32le(d + 4, GWGameStat.mg_custom[0]);
    wr32le(d + 8, GWGameStat.mg_custom[1]);
    if (with_board && kind == MP5G_KIND_PARTY && party_sav_load(d + OPT_HEAD) == 0) { d[2] = 1; len += PARTY_DATA_SIZE; }
    return mp5hub_start(seed, epoch, &r, d, len);
}

/* ---- the last party's board data: written on every console at every turn, so any of them can host the rest of it -------------------------------- */
static void net_path(char *out, size_t cap, const char *file);

static void party_sav_write(const u8 *blob, int len)
{
    char path[512];
    u8 head[12];
    FILE *f;
    int ok;
    if (G.kind != MP5G_KIND_PARTY) return;
    net_path(path, sizeof path, "party.sav");
    f = fopen(path, "wb");
    if (!f) return;
    wr32le(head, PARTY_SAV_MAGIC);
    wr32le(head + 4, (u32)len);
    wr32le(head + 8, mp5net_digest_hash(blob, (uint32_t)len, PARTY_SAV_MAGIC));
    ok = fwrite(head, 1, sizeof head, f) == sizeof head && fwrite(blob, 1, (size_t)len, f) == (size_t)len;
    if (fclose(f) != 0) ok = 0;
    if (!ok) remove(path);
}

static void party_sav_forget(void)
{
    char path[512];
    net_path(path, sizeof path, "party.sav");
    remove(path);
}

static int party_sav_load(u8 *blob)
{
    char path[512];
    u8 head[12];
    FILE *f;
    int ok;
    net_path(path, sizeof path, "party.sav");
    f = fopen(path, "rb");
    if (!f) return -1;
    ok = fread(head, 1, sizeof head, f) == sizeof head && rd32le(head) == PARTY_SAV_MAGIC && rd32le(head + 4) == (u32)PARTY_DATA_SIZE
        && fread(blob, 1, PARTY_DATA_SIZE, f) == (size_t)PARTY_DATA_SIZE
        && rd32le(head + 8) == mp5net_digest_hash(blob, PARTY_DATA_SIZE, PARTY_SAV_MAGIC) && party_data_check(blob, PARTY_DATA_SIZE) == 0;
    fclose(f);
    return ok ? 0 : -1;
}

int mp5net_game_continue_info(char *text, int cap)
{
    static const char *const k_board[6] = { "Toad's Midway Madness", "Goomba's Greedy Gala", "Shy Guy's Jungle Jam", "Boo's Haunted Bash", "Koopa's Seaside Soiree",
                                            "Bowser's Gnarly Party" };
    u8 blob[PARTY_DATA_SIZE];
    SystemState sys;
    if (party_sav_load(blob) != 0) return 0;
    memcpy(&sys, blob, sizeof sys);
    if (text) snprintf(text, (size_t)cap, "%s, turn %d of %d", k_board[blob[8] & 0x1F], sys.turn, sys.max_turn);   /* (card byte order: the board is the low 5 bits of byte 8; checked <= 5) */
    return 1;
}

/* ---- session state (all content unlocked) --------------------------------------------------------------------------------------------------- */
/* Everything the game reads is built here, the same on every console: defaults + the host's party options + everything unlocked.  Nothing comes from anybody's
 * save.  The rumble flag is on for all (some minigames keep it in their player work); each console's own Vibration setting acts in its pad layer. */
static void state_apply_session(const Mp5HubRules *r, const SessOpt *o)
{
    int i;
    GWGameStatReset();
    GWGameStat.unk_00 = 0;
    GWGameStat.language = 1;
    GWGameStat.sound_mode = 1;
    GWGameStat.rumble = 1;
    GWGameStat.create_time = 0;
    GWGameStat.mg_avail[0] = GWGameStat.mg_avail[1] = 0xFFFFFFFFu;
    GWGameStat.mg_custom[0] = o->custom[0];
    GWGameStat.mg_custom[1] = o->custom[1];
    GWGameStat.customPackEnable = o->custom_on;
    GWGameStat.open_w06 = 1;
    GWGameStat.veryHardUnlock = 1;
    GWGameStat.musicAllF = 0;
    GWGameStat.party_continue = 0;   /* the party menu never asks about a saved party: each console's card would answer differently */
    GWGameStat.story_continue = 0;
    memset(&GWSystem, 0, sizeof GWSystem);
    memset(GWPlayer, 0, sizeof GWPlayer);
    memset(GWPlayerCfg, 0, sizeof GWPlayerCfg);
    for (i = 0; i < NSEAT; i++) {
        GWPlayerCfg[i].character = -1;   /* as at boot */
        GWPlayerCfg[i].pad_idx = (s16)i;
        GWPlayerCfg[i].group = (s16)i;
        GWPlayerCfg[i].iscom = G.seat_cpu[i];
    }
    GWMGExplainSet(r ? r->mg_inst : 1);
    GWMGShowComSet(r ? r->mg_com : 1);
    GWMGListSet(r && (r->mg_pack != 2 || o->custom_on) ? r->mg_pack : 0);
    GWMessSpeedSet(r ? r->mess_speed : 1);
    GWSaveModeSet(1);
    GWGameStat.party_pause.explain_mg = GWSystem.explain_mg;
    GWGameStat.party_pause.show_com_mg = GWSystem.show_com_mg;
    GWGameStat.party_pause.mg_list = GWSystem.mg_list;
    GWGameStat.party_pause.mess_speed = GWSystem.mess_speed;
    GWGameStat.party_pause.save_mode = 1;
    /* engine and minigame globals outside those structs that the menus, a story game or an earlier party leave behind */
    mgTypeCurr = 0;
    memset(mgBattleStar, 0, sizeof mgBattleStar);
    mgBattleStarMax = 0;
    lbl_801D3E94 = 0;
    mgRecordExtra = 0;
    mgQuitExtraF = 0;
    mgPracticeEnableF = 0;
    mgInstExitEnableF = 0;
    mgBoardHostEnableF = 0;
    memset(mgTicTacToeGrid, 0, sizeof mgTicTacToeGrid);
    memset(mgIndexList, 0, sizeof mgIndexList);
    memcpy(&mgGameStatBackup, &GWGameStat, sizeof mgGameStatBackup);
    mgSeqOvlPrev = DLL_NONE;
    HuSysVWaitSet(1);
    WipeColorSet(255, 255, 255);
    omSysPauseEnable(TRUE);
    for (i = 0; i < 8; i++) charVoiceGroupStat[i] = 0;   /* which voices are loaded: every console loads (and stops its sounds for it) at the same overlay */
}

/* ---- the DOL's board statics ------------------------------------------------------------------------------------------------------------------ */
/* On a GameCube the board code's own variables only ever see one party after another in one process.  Here a console that already played meets one that did not,
 * and several of them are read before the board writes them (start.c playerOrderNew, mg_setup.c hilitePos, player.c itemPrev: found by FIZL0/partyboard's two-peer
 * runs).  The build links src/game/board into one object with its own sections (cmake/modules.cmake), so they can all go back to their boot values. */
extern char __start_pm_board_data[] __attribute__((weak)), __stop_pm_board_data[] __attribute__((weak));
extern char __start_pm_board_bss[] __attribute__((weak)), __stop_pm_board_bss[] __attribute__((weak));
static char *s_board_boot;

#ifdef MP5_SANITIZE
/* These copy whole sections on purpose, with the checker's guard zones between the variables: plain loops it does not look into (volatile: GCC would make
 * them calls of the checked memcpy again).  Everything else stays checked. */
__attribute__((no_sanitize("address"))) static void statics_copy(char *d, const char *s, size_t n) { size_t i; for (i = 0; i < n; i++) ((volatile char *)d)[i] = s[i]; }
__attribute__((no_sanitize("address"))) static void statics_zero(char *d, size_t n) { size_t i; for (i = 0; i < n; i++) ((volatile char *)d)[i] = 0; }
#else
#define statics_copy(d, s, n) memcpy(d, s, n)
#define statics_zero(d, n) memset(d, 0, n)
#endif

static void board_statics_snapshot(void)     /* at the first PADRead of the process: no board code has run */
{
    size_t n;
    if (s_board_boot || !__start_pm_board_data) return;
    n = (size_t)(__stop_pm_board_data - __start_pm_board_data);
    s_board_boot = (char *)malloc(n ? n : 1);
    if (s_board_boot) statics_copy(s_board_boot, __start_pm_board_data, n);
}

static void board_statics_reset(void)
{
    if (!s_board_boot) { host_log("mp5net: WARNING: the board statics are not in their own sections: not reset"); return; }
    statics_copy(__start_pm_board_data, s_board_boot, (size_t)(__stop_pm_board_data - __start_pm_board_data));
    if (__start_pm_board_bss) statics_zero(__start_pm_board_bss, (size_t)(__stop_pm_board_bss - __start_pm_board_bss));
}

/* ---- seats, CPU takeover ------------------------------------------------------------------------------------------------------------ */
static int seat_is_human_at_start(int s) { return mp5net_seat_console(s) >= 0; }

/* A connected seat is played by its human, every other one by a CPU.  Also undoes what the pause menu's controller page could do to another console's player. */
static void seats_apply(void)
{
    int p, s, cpu, dif = 1, n = 0, board = IS_BOARD(omcurovl);
    if (_CheckFlag(FLAG_TUTORIAL)) return;   /* the rules demonstration: four CPUs, pads in hand */
    for (p = 0; p < NSEAT; p++) if (GWPlayerCfg[p].iscom) { dif = GWPlayerCfg[p].diff; break; }   /* the party's own CPU level, else Normal */
    for (p = 0; p < NSEAT; p++) {
        s = GWPlayerCfg[p].pad_idx;
        if (s < 0 || s >= NSEAT) continue;
        cpu = G.seat_cpu[s] || G.idle_cpu[s];
        if (GWPlayerCfg[p].iscom == cpu && (!board || GWPlayer[p].com == cpu)) continue;
        if (cpu && !GWPlayerCfg[p].iscom) { GWPlayerCfg[p].diff = (s16)dif; GWPlayer[p].diff = dif; }
        GWPlayerCfg[p].iscom = (s16)cpu;
        GWPlayer[p].com = cpu;
        n++;
    }
    if (n) host_log("mp5net: seats at lockstep frame %d: %d%d%d%d (1 = CPU), %d player(s) changed", (int)G.frame, G.seat_cpu[0] || G.idle_cpu[0], G.seat_cpu[1] || G.idle_cpu[1],
                    G.seat_cpu[2] || G.idle_cpu[2], G.seat_cpu[3] || G.idle_cpu[3], n);
}

static void takeover_seat(int seat)
{
    G.seat_cpu[seat] = 1;
    G.seat_gone_here[seat] = 1;
    G.idle_cpu[seat] = 0;
    host_log("mp5net: seat %d becomes a CPU at lockstep frame %d", seat, (int)G.frame);
    if (!IS_SETUP(omcurovl)) seats_apply();
}

static void takeover_all_remote(void)
{
    int s;
    for (s = 0; s < NSEAT; s++)
        if ((s < G.first_seat || s >= G.first_seat + G.nseats) && !G.seat_cpu[s]) takeover_seat(s);
}

/* The seats as the engine has them: at the begin and after a rejoin (every console of the party is human again).  Same point on every console. */
static void seats_from_engine(void)
{
    int s;
    Mp5netConsoleInfo ci;
    for (s = 0; s < NSEAT; s++) {
        int c = mp5net_seat_console(s);
        G.seat_cpu[s] = (u8)(c < 0 || !mp5net_console_info(c, &ci) || ci.dropped);
        G.seat_gone_here[s] = 0;
        G.idle_cpu[s] = 0;
        G.idle_n[s] = 0;
    }
}

/* Only the pad that paused ends the pause.  When its player is gone (a CPU's pad says nothing), the acting host's pad takes its place
 * and everybody's START counts; when its player does
 * nothing for half a minute, everybody's START counts.  Before this the others looked at the pause screen for ever. */
#define PAUSE_IDLE 1800
extern int BoardPausePadGet(void), omSysPausePadGet(void);
static int pause_owner(void) { int p = BoardPausePadGet(); return p >= 0 && p < NSEAT ? p : omSysPausePadGet(); }
static void pause_watch(const uint8_t state[NSEAT])
{
    static PADStatus last;
    static int n, owner = -1;
    Mp5netConsoleInfo ci;
    int s, o = pause_owner(), ah = mp5net_acting_host();
    if (o != owner) {
        if (o >= 0) host_log("mp5net: paused by seat %d at lockstep frame %d", o, (int)G.frame);
        else host_log("mp5net: the pause of seat %d ends at lockstep frame %d", owner, (int)G.frame);
        owner = o; n = 0; memset(&last, 0, sizeof last);
    }
    if (o < 0) return;
    if (state[o] != MP5NET_SEAT_HUMAN) {
        if (ah >= 0 && mp5net_console_info(ah, &ci) && ci.first_seat >= 0 && ci.first_seat < NSEAT && state[ci.first_seat] == MP5NET_SEAT_HUMAN) G.cache[o] = G.cache[ci.first_seat];
        /* the acting host may have put the console down as well: anybody's START ends it, at once */
        for (s = 0; s < NSEAT; s++) if (s != o && state[s] == MP5NET_SEAT_HUMAN) G.cache[o].button |= G.cache[s].button & PAD_BUTTON_START;
        return;
    }
    if (G.cache[o].button != last.button || abs(G.cache[o].stickX - last.stickX) > 20 || abs(G.cache[o].stickY - last.stickY) > 20) { last = G.cache[o]; n = 0; }
    if (++n < PAUSE_IDLE) return;
    for (s = 0; s < NSEAT; s++) if (s != o && state[s] == MP5NET_SEAT_HUMAN && (G.cache[s].button & PAD_BUTTON_START)) G.cache[o].button |= PAD_BUTTON_START;
}

/* A player who does nothing on their own turn for a minute (asleep, away): a CPU plays until they press something.  Counted from the synced pads and the synced
 * game state only, so every console decides it on the same frame. */
extern int BoardStartRollPadGet(void);   /* board/start.c: whom the roll for the turn order waits for */
static void idle_watch(void)
{
    int s, turn, roll, p = -1, on_board = IS_BOARD(omcurovl) && !_CheckFlag(FLAG_TUTORIAL);
    const char *who;
    Mp5netConsoleInfo ci;
    char t[96];
    if (on_board && GWSystem.player_curr >= 0 && GWSystem.player_curr < NSEAT) p = GWSystem.player_curr;
    roll = on_board && p < 0 && omnextovl == DLL_NONE && !BoardIsKill() ? BoardStartRollPadGet() : 0;   /* no current player there */
    if (p != G.idle_player) { G.idle_player = p; memset(G.idle_n, 0, sizeof G.idle_n); }
    for (s = 0; s < NSEAT; s++) {
        int moved = G.cache[s].button != G.idle_last[s].button || abs(G.cache[s].stickX - G.idle_last[s].stickX) > 20 || abs(G.cache[s].stickY - G.idle_last[s].stickY) > 20;
        if (G.seat_cpu[s]) continue;
        if (moved) {
            G.idle_last[s] = G.cache[s];
            G.idle_n[s] = 0;
            if (G.idle_cpu[s] == 1) G.idle_cpu[s] = 2;          /* back: handed over when the CPU is not in the middle of this seat's turn */
        }
        if (G.idle_cpu[s] == 2 && (p < 0 || (GWPlayer[p].port & 3) != s)) {
            G.idle_cpu[s] = 0;
            if (on_board) seats_apply();
            continue;
        }
        turn = p >= 0 ? (GWPlayer[p].port & 3) == s : roll >> s & 1;
        if (!turn || G.idle_cpu[s] || BoardIsKill() || pause_owner() >= 0) continue;   /* (a pause is not their fault) */
        G.idle_n[s]++;
        who = mp5net_console_info(mp5net_seat_console(s), &ci) && ci.name[0] ? ci.name : "A player";
        if (G.idle_n[s] == IDLE_WARN) {
            snprintf(t, sizeof t, "%s: press a button, or a computer player takes over.", who);
            mp5_stall_toast_text(t, now_ms_clock(), 9000);
            s_toast_up = 1;
        } else if (G.idle_n[s] == IDLE_TAKE) {
            G.idle_cpu[s] = 1;
            snprintf(t, sizeof t, "A computer player plays for %s until they are back.", who);
            mp5_stall_toast_text(t, now_ms_clock(), 5000);
            s_toast_up = 1;
            host_log("mp5net: seat %d is idle: a CPU plays it from lockstep frame %d", s, (int)G.frame);
            seats_apply();
        }
    }
}

/* What was open when a CPU took a player over stays open: a question, a text, the map or a target asks once, when it opens, whether a CPU plays there, and waits for the
 * pad from then on.  So for a minute the pad of such a seat presses A and B in turn (the marked answer, or back).  What opens later knows the CPU and brings its own
 * presses.  Counted in lockstep steps, on the board only: the same on every console.  A pause has its own rule (pause_watch). */
static void seat_neutral(PADStatus *s);
static void gone_pads(void)
{
    enum { EVERY = 45, HOLD = 4, LAST = 3600 };
    int s, n;
    for (s = 0; s < NSEAT; s++) {
        if (!G.seat_gone_here[s] && G.idle_cpu[s] != 1) { G.gone_step[s] = 0; continue; }
        n = G.gone_step[s];
        if (n <= LAST) G.gone_step[s] = n + 1;
        if (n > LAST || n < EVERY || n % EVERY >= HOLD || !IS_BOARD(omcurovl) || omnextovl != DLL_NONE || pause_owner() >= 0) continue;
        if (G.cache[s].button) continue;   /* (seat 0: the acting host answers for it, menu_pad_to_acting_host) */
        seat_neutral(&G.cache[s]);
        G.cache[s].button = n / EVERY & 1 ? PAD_BUTTON_A : PAD_BUTTON_B;
    }
}

static void neutral_game_pads(void)
{
    int i;
    for (i = 0; i < NSEAT; i++) {
        HuPadBtn[i] = 0; HuPadBtnDown[i] = 0; HuPadBtnRep[i] = 0;
        HuPadStkX[i] = HuPadStkY[i] = HuPadSubStkX[i] = HuPadSubStkY[i] = 0;
        HuPadTrigL[i] = HuPadTrigR[i] = 0;
        HuPadDStk[i] = HuPadDStkRep[i] = 0;
        HuPadErr[i] = seat_is_human_at_start(i) ? PAD_ERR_NONE : PAD_ERR_NO_CONTROLLER;
    }
}

/* ---- the PADRead hook ----------------------------------------------------------------------------------------------------------------- */
static void clean_status(PADStatus *st) { memset(st, 0, sizeof(PADStatus) * NSEAT); }
static void seat_absent(PADStatus *s) { memset(s, 0, sizeof *s); s->err = PAD_ERR_NO_CONTROLLER; }
static void seat_neutral(PADStatus *s) { memset(s, 0, sizeof *s); s->err = PAD_ERR_NONE; }

static Mp5Pad pad_to_wire(const PADStatus *s)
{
    Mp5Pad p;
    memset(&p, 0, sizeof p);
    if (s->err != PAD_ERR_NONE) return p;   /* an owned seat without a pad is a neutral human (never a CPU) */
    p.button = s->button;
    p.sx = s->stickX; p.sy = s->stickY; p.cx = s->substickX; p.cy = s->substickY;
    p.lt = s->triggerL; p.rt = s->triggerR;
    return p;
}

static void wire_to_pad(const Mp5Pad *p, PADStatus *s)
{
    memset(s, 0, sizeof *s);
    s->err = PAD_ERR_NONE;
    s->button = p->button;
    s->stickX = p->sx; s->stickY = p->sy; s->substickX = p->cx; s->substickY = p->cy;
    s->triggerL = p->lt; s->triggerR = p->rt;
    /* analogA / analogB stay 0: sessions do not carry them (design section 1) */
}

#ifdef TARGET_VITA
#define LOCAL_RAW(k) (G.first_seat + (k))   /* the Vita's pad mapper (seat map) fills the seats this console owns */
#else
#define LOCAL_RAW(k) (k)                     /* the host's scripted pad k plays this console's k-th seat */
#endif

static void session_close(const char *why);   /* below */

/* ---- end-of-party save merge (M2-4, mp5net_save.c; design 3.4) ----------------------------------------------------------------------------- */
static void save_merge_proc(void)
{
    HuPrcVSleep();
    HuPrcVSleep();
    SLCommonSet();   /* the game's own save path with its own "Saving..." window; only the earnings differ from the player's save */
    if (SLSaveFlagGet()) {
        int ok = SLSave();
        host_log("MP5NET-SAVE: own save written (%s)", ok ? "ok" : "failed");
    } else host_log("MP5NET-SAVE: saving is off on this console; the earnings stay in memory");
    G.merge_pending = 0;
    G.merge_proc_up = 0;
    HuPrcEnd();
}

static void save_merge_after_party(const GameStat *party_end)
{
    char rep[512];
    GameStat before;
    int n, i, diff = 0;
    memcpy(&before, &GWGameStat, sizeof before);
    n = mp5net_save_merge(&GWGameStat, party_end, rep, sizeof rep);
    for (i = 0; i < (int)sizeof before; i++) if (((u8 *)&before)[i] != ((u8 *)&GWGameStat)[i]) diff++;
    host_log("MP5NET-SAVE: merged %d field(s) into this console's save: %s (%d bytes of GWGameStat differ from before the party)", n, rep[0] ? rep : "(nothing earned)", diff);
    G.merge_pending = n > 0;
}

static void save_merge_service(void)
{
    if (!G.merge_pending || G.merge_proc_up || omcurovl != DLL_modeseldll || !G.modesel) return;
    G.merge_proc_up = 1;
    if (!HuPrcCreate(save_merge_proc, 100, 0x8000, 0)) {   /* no memory: the mode select must not wait for a save that will not run */
        host_log("MP5NET-SAVE: no process for the save; the earnings stay in memory");
        G.merge_pending = 0;
        G.merge_proc_up = 0;
    }
}

/* The mode select waits for this (src/REL/modeseldll/modesel.c).  A failed save ends it too: save_merge_proc clears the flag when SLSave returns. */
int mp5net_game_save_pending(void) { return G.merge_pending; }

static void note_party_progress(void)
{
    int p, s;
    for (p = 0; p < NSEAT; p++) {
        s = GWPlayerCfg[p].pad_idx;
        if (!GWPlayerCfg[p].iscom && s >= G.first_seat && s < G.first_seat + G.nseats) mp5net_save_note_char(GWPlayerCfg[p].character);
    }
}
static void abort_to_mode_select(const char *why);

/* mstory3dll, the results of a party (result.c): the records the game books at the end, for the players of this console's own seats */
void mp5net_game_party_records(int board)
{
    int p, s, stars, coins;
    if (!G.active) return;
    note_party_progress();
    for (p = 0; p < NSEAT; p++) {
        s = GWPlayerCfg[p].pad_idx;
        if (GWPlayerCfg[p].iscom || s < G.first_seat || s >= G.first_seat + G.nseats) continue;
        stars = GWPlayer[p].stars_max - GWPlayer[p].handicap;
        coins = GWPlayer[p].coins_max;
        mp5net_save_note_result(board, stars < 0 ? 0 : stars, coins < 0 ? 0 : coins);
    }
    party_sav_forget();   /* played to the end: nothing to continue */
}

/* back to the mode select from anywhere, with the overlay history of a console that just came from the title (boot, mode select) */
static void mode_select_now(void)
{
    omovlhisidx = 1;
    omOvlHisChg(1, DLL_bootdll, 1, 0);
    omOvlHisChg(0, DLL_modeseldll, 1, 0);
    omOvlGotoEx(DLL_modeseldll, 1, 1, 0);
}

/* A board's processes have destructors that still use its models (last5.c KillHost: crash), and an overlay change frees the models first.  So a board that is
 * left from outside gets one frame in which its processes end, and the change comes with the next retrace. */
extern Process *omwatchproc;
static int s_leave_board;   /* 1: to the mode select, 2: to the party menu (rejoin) */
extern void host_dvd_deliver(void);
static void party_continue_now(void);
static void board_dirs_close(void)   /* what the board's own end closes (board/main.c DestroyBoard): a file that stays loaded makes the next board start a frame early */
{
    static const s32 dir[] = { DATADIR_W01, DATADIR_W02, DATADIR_W03, DATADIR_W04, DATADIR_W05, DATADIR_W06, DATADIR_W10, DATADIR_W20, DATADIR_W21, DATADIR_EFFECT,
        DATADIR_BGUEST, DATADIR_BKOOPASUIT, DATADIR_BBATTLE, DATADIR_BKOOPA, DATADIR_BKUJIYA, DATADIR_BYOKODORI, DATADIR_BOARD, DATADIR_BPAUSE, DATADIR_BLAST5 };
    u32 i;
    int n;
    for (i = 0; i < sizeof dir / sizeof dir[0]; i++) {
        s32 st = HuDataReadChk(dir[i]);
        if (st < 0) continue;
        for (n = 0; !HuDataGetAsyncStat(st) && n < 2000; n++) { host_dvd_deliver(); hdnet_sleep_us(1000); }   /* still being read */
        if (HuDataGetAsyncStat(st)) HuDataDirClose(dir[i]);
    }
}
static void leave_board_service(void)
{
    int to = s_leave_board;
    s_leave_board = 0;
    if (to) board_dirs_close();
    if (to == 2) party_continue_now();
    else if (to && omcurovl != DLL_modeseldll) mode_select_now();
}

static void leave_board_wait(void) { while (1) HuPrcVSleep(); }

static int leave_board_first(int to)   /* 1: a board runs, the change comes with the next retrace */
{
    if (!IS_BOARD(omcurovl)) return 0;
    s_leave_board = to;
    HuPrcChildKill(omwatchproc);
    HuPrcChildCreate(leave_board_wait, 0, 0x1000, 0, omwatchproc);   /* the overlay watch spins when it has neither a child nor a next overlay */
    return 1;
}

static void goto_mode_select(void)
{
    if (s_leave_board) return;
    if (!leave_board_first(1)) mode_select_now();
}

/* the party menu again, as after the mode select: it takes its Continue path at once (mentDll/main.c, mp5net_game_rejoin_continue) and the board restarts from the
 * board data in the save buffer */
static void goto_party_continue(void)
{
    if (leave_board_first(2)) return;
    board_dirs_close();   /* the results screen has begun to load the board */
    party_continue_now();
}

static void party_continue_now(void)
{
    omovlhisidx = 2;
    omOvlHisChg(2, DLL_bootdll, 1, 0);
    omOvlHisChg(1, DLL_modeseldll, 1, 0);
    omOvlHisChg(0, DLL_mentdll, 0, 0);
    omOvlGotoEx(DLL_mentdll, 1, 0, 0);
}

static u32 mask_of(const PADStatus *st)
{
    u32 m = 0;
    int i;
    for (i = 0; i < NSEAT; i++) if (st[i].err == PAD_ERR_NONE) m |= PAD_CHAN0_BIT >> i;
    return m;
}

#ifndef __vita__
extern void mp5net_wide_frame(int epoch, int frame);   /* mp5net_wide.c: PC test logs */
#else
#define mp5net_wide_frame(e, f) ((void)0)
#endif
static void test_step(void);
/* The end of every game step, drawn or not, on the PC and on the console (PortFrameEnd of host_main.c and vita_main.c): the digest of the state this step left.
 * The next PADRead sends it.  `always`: also without a session (the PC program's logs and replays).  Until 23 Dec only the PC program asked for the digest, so a
 * console never sent one and never noticed that a party had gone apart. */
u32 mp5net_game_step_end(u32 frame, int always)
{
    return always || G.active ? mp5net_digest_frame(frame) : 0;
}
/* the newest digest is from before this session or epoch: it is nobody's checksum */
static void digest_forget(void)
{
    const Mp5DigestFrame *d = mp5net_digest_last();
    G.last_digest_frame = d ? d->frame : 0xFFFFFFFFu;
    G.no_digest = 0;
}
/* The digest's own combined hash (d->hash) folds in the GAME frame number (host: s_nframe), which differs between consoles that entered the session at
 * different times.  The lockstep checksum is the fold of the per-field hashes only (no frame number): identical iff every field is identical.
 * The minigame records are part of it (N9). */
static uint32_t session_ck(const Mp5DigestFrame *d)
{
    return mp5net_digest_hash(d->field, (uint32_t)d->nfields * (uint32_t)sizeof(d->field[0]), 0x4d503443u ^ d->records);
}
extern u32 frand_port_seed_get(void);
extern s32 rnd_seed;
extern s32 msmStreamGetStatus(int);
extern u32 sndStreamCallbackFrq(u32 msTime);
extern void msmSysPeriodicPhaseReset(void) __attribute__((weak));   /* src/msm/msmsys.c (TARGET_PC) */
/* The sound engine still has the menu's streams winding down when the begin barrier opens, and how far they got depends on how long each console sat in the
 * menus. Run the mixer (and the DVD/ARAM queues it feeds on) in place until every stream is done, then restart every free-running phase counter, so that all
 * consoles start the first lockstep frame with the same sound state (D4/D6). Costs a few milliseconds of mixing, no game frame runs. */
extern void port_audio_frame(void);
extern void port_audio_frame_join(void);
extern void host_dvd_deliver(void);
extern void host_arq_deliver(void);
extern unsigned char salFrame, salAuxFrame;
extern void s3dPortPhaseReset(void);                          /* third_party/musyx snd3d.c: the 3D sounds' own 1-in-4 counter */
extern void synthKillAllVoices(unsigned char musiconly);
extern void vidInit(void);
extern void synthInitAllocationAids(void);
extern void voiceInitLastStarted(void);
extern void HuAudPortForget(void);                            /* src/game/audio.c */
static void audio_quiesce(void)
{
    int n, i, busy;
    HuAudPortForget();
    port_audio_frame_join();
    HuAudAllStop();   /* a sequence that still plays starts new voices while the voice lists restart below: their list then runs in a circle (MusyX hangs) */
    for (n = 0; n < 1200; n++) {
        busy = 0;
        for (i = 0; i < 16; i++) {
            s32 st = msmStreamGetStatus(i);
            if (st < 0) break;
            if (st != 0) busy = 1;
        }
        if (!busy) break;
        host_dvd_deliver();
        host_arq_deliver();
        port_audio_frame();
    }
    /* every stream is done: kill whatever voice is left, let the kills reach the mixer, then restart MusyX's voice allocation lists (free-list order, voice ids,
     * last-started table) so voice numbers do not depend on what each console played in the menus */
    synthKillAllVoices(0);
    for (i = 0; i < 12; i++) { host_dvd_deliver(); host_arq_deliver(); port_audio_frame(); }
    vidInit();
    synthInitAllocationAids();
    voiceInitLastStarted();
    if (MP5_TEST_ENV("MP5_NET_TRACE")) host_log("mp5net trace: audio quiesce: %d mixer frames, streams %d %d %d %d %d %d", n, (int)msmStreamGetStatus(0), (int)msmStreamGetStatus(1), (int)msmStreamGetStatus(2), (int)msmStreamGetStatus(3), (int)msmStreamGetStatus(4), (int)msmStreamGetStatus(5));
    port_audio_cadence_reset();
    /* MusyX streamHandle() skips STREAM_UPDATE_DELAY calls between refill checks with a counter that nothing resets: period 0 drains it to 0 within a few
     * mixer cycles (run here), then the default (20 ms = 3 skipped calls) is restored. msm's own 1-in-3 service timer is restarted directly. */
    sndStreamCallbackFrq(0);
    for (i = 0; i < 3; i++) { host_dvd_deliver(); host_arq_deliver(); port_audio_frame(); }   /* >= 9 cycles: the counter is 0 on every console */
    sndStreamCallbackFrq(20);   /* back to the default period (3 skipped calls) */
    port_audio_cadence_reset();
    if (msmSysPeriodicPhaseReset) msmSysPeriodicPhaseReset();
    s3dPortPhaseReset();
    salFrame = 0;        /* the mixer's double-buffer parities (third_party/musyx hardware.c): same phase on every console */
    salAuxFrame = 0;
}

static void trace_state(const char *what)
{
    static int on = -1;
    if (on < 0) on = MP5_TEST_ENV("MP5_NET_TRACE") != NULL;
    if (on) {
        const Mp5DigestFrame *d = mp5net_digest_last();
        host_log("mp5net trace: %s: retrace %u digest frame %d ovl %d counter %u frand %08x rnd8 %08x lockstep frame %d", what, (unsigned)VIGetRetraceCount(),
                 d ? (int)d->frame : -1, (int)omcurovl, (unsigned)GlobalCounter, (unsigned)frand_port_seed_get(), (unsigned)rnd_seed, (int)mp5net_frame());
    }
}

static u32 deliver(PADStatus *st, u32 mask)
{
    memcpy(st, G.cache, sizeof(PADStatus) * NSEAT);
    (void)mask;
    return mp5net_replay_pad(st, G.cache_mask);
}

/* ---- rejoin after a drop (M5-4, design decision 6b) ------------------------------------------------------------------------------------------------------ */
/* The others dropped this console (a computer player plays its seat).  Instead of going straight back to the mode select, a window in the game's own style
 * offers "Rejoin the party" / "Leave".  Rejoin asks the party (mp5net_rejoin_begin) and waits for its next turn boundary (banner "Rejoining the party", B leaves);
 * there the acting host's board data comes in and this console goes through the Party Mode menu's own Continue path (mentDll/main.c: mp5net_game_rejoin_continue)
 * straight back into the board, its seats human again from lockstep frame 0.  Headless test builds (MP5_NET_ROLE) rejoin only when MP5_TEST_REJOIN=<ms> says so. */
static int test_headless(void);   /* below: the MP5_NET_ROLE entry is on */

static int rejoin_wanted_by_test(int *after_ms)
{
    const char *e = MP5_TEST_ENV("MP5_TEST_REJOIN");
    if (e && *e) { *after_ms = atoi(e); return 1; }
    return 0;
}

static unsigned rejoin_pad_bits(void) { return s_stall_pad ? s_stall_pad() : default_stall_pad(); }

static int rejoin_offer_window(void)   /* 1 rejoin, 0 leave */
{
    Mp5StallModel m;
    int ms = 0, r, auto_ms = 0, logged = 0, test = rejoin_wanted_by_test(&auto_ms);
    mp5_stall_rejoin_reset();
    for (;;) {
        r = mp5_stall_rejoin_update(0, ms, rejoin_pad_bits(), &m);
        if (s_present) s_present(&m);
        else if (!logged) { logged = 1; host_log("mp5net: rejoin window: %s | %s | Rejoin the party / Leave", m.title, m.sub); }
        if (r == 1) { host_log("mp5net: the player chose Rejoin the party"); return 1; }
        if (r == 2) { host_log("mp5net: the player chose Leave"); return 0; }
        if (test_headless() && !test) return 0;                       /* headless entry without MP5_TEST_REJOIN: the old behaviour (the party is over for this console) */
        if (test && ms >= auto_ms) { host_log("mp5net test: rejoining after %d ms", ms); return 1; }
        mp5net_poll();
        hdnet_sleep_us(16000);
        ms += 16;
        if (ms > 30 * 60 * 1000) return 0;
    }
}

/* the board data of another console is in the save buffer: this console leaves whatever runs and starts the board again through the party menu's Continue */
static void board_restart(int olen, u32 seed)
{
    host_log("MP5NET-REJOIN: board data loaded (%d bytes)", olen);
    port_audio_set_lockstep(1);
    mp5net_det_resync(seed);
    audio_quiesce();
    {
        int s;
        for (s = 0; s < NSEAT; s++) {
            if (seat_is_human_at_start(s)) seat_neutral(&G.cache[s]);
            else seat_absent(&G.cache[s]);
        }
    }
    G.lockstep = 1;
    G.frame_open = 0;
    G.frame = 0;
    G.flush = 1;
    G.have_cache = 0;
    digest_forget();
    G.rejoin_continue = 1;
    G.start_wait = 1;
    G.start_seed = seed;
    seats_from_engine();
    G.board_reset = 1;
    HuARDirFree(DATADIR_BOARD);   /* as at the start of a session: kept by some screens only */
    goto_party_continue();
}

static int rejoin_run(void)   /* 1: this console is back in the party (the party menu is on its way), 0: it is not */
{
    u8 out[2048];
    int olen = 0, rc;
    u32 seed = 0;
    if (G.kind != MP5G_KIND_PARTY) {   /* Mini-Game mode has no turn end, where a console could come back (N13) */
        host_log("mp5net: no rejoin in Mini-Game mode");
        return 0;
    }
    do {   /* the party was not reached: offered again, until the player leaves or the party says that it is over */
        if (!mp5net_rejoin_possible()) return 0;
        if (!rejoin_offer_window()) { mp5_stall_rejoin_reset(); mp5_stall_end(); return 0; }
        mp5_stall_rejoin_reset();
        if (mp5net_rejoin_begin() != 0) return 0;
        host_log("mp5net: asking to rejoin the party; waiting for its next turn");
        rc = mp5net_rejoin_boundary(out, sizeof out, &olen, &seed);
        mp5_stall_end();
        mp5_stall_rejoin_reset();
        if (rc <= 0) {
            snprintf(G.end_text, sizeof G.end_text, "%s", mp5net_end_text());
            host_log("MP5NET-REJOIN: not rejoined: %s", G.end_text);
        }
    } while (rc <= 0);
    /* the engine is at frame 0 of the new epoch with this console's seats human.  The board data of the acting host goes into the save buffer the party menu's
     * Continue reads; the menu is started like a fresh launch of Party Mode (history: mode select, party menu) and takes Continue by itself. */
    if (party_data_set(out, olen) != olen) {   /* wrong length or values no board can have: a failed rejoin, the party is over for this console */
        host_log("MP5NET-REJOIN: the board data (%d bytes) is not usable: not rejoined", olen);
        snprintf(G.end_text, sizeof G.end_text, "The party could not be rejoined.");
        mp5net_leave();
        return 0;
    }
    board_restart(olen, seed);
    host_log("MP5NET-REJOIN: back in the party (resync #%d), the board restarts through the party menu's Continue", mp5net_resync_count());
    return 1;
}

/* The party went apart, and the others have been at the end of the turn for a while: this console's own turn is worth nothing any more (its board data is replaced
 * there), so it does not play it to the end.  Without this the others waited 90 s at most, or the inputs they feed this console ran out after 1,000 frames, and the
 * party ended instead of being repaired. */
#define BEHIND_MS 3000
static int behind_run(void)   /* 1: the party menu is on its way */
{
    static int again;
    u8 out[2048];
    int olen = 0, rc, ms = mp5net_resync_behind_ms();
    u32 seed = 0;
    if (ms < 0) { again = 0; return 0; }
    if (ms < BEHIND_MS + again || G.kind != MP5G_KIND_PARTY || omnextovl != DLL_NONE || !_CheckFlag(FLAG_BOARD_STARTED)) return 0;
    host_log("mp5net: the others have waited %d ms at the turn boundary: joining them there", ms);
    if (G.frame_open) { mp5net_tick_end(); G.frame_open = 0; }
    if ((rc = party_data_get(out, sizeof out)) > 0) mp5net_resync_offer(out, rc);
    rc = mp5net_resync_skip(out, sizeof out, &olen, &seed);
    mp5_stall_end();
    if (rc <= 0) { again += 10000; return 0; }
    if (party_data_set(out, olen) != olen) {
        host_log("MP5NET-RESYNC: the board data (%d bytes) is not usable, the party ends", olen);
        mp5net_resync_give_up();
        return 0;
    }
    board_restart(olen, seed);
    mp5_stall_toast_text("Back in sync.", now_ms_clock(), 3500);
    s_toast_up = 1;
    host_log("MP5NET-RESYNC: healed (resync #%d) from the middle of a turn, the board restarts", mp5net_resync_count());
    return 1;
}

/* src/REL/mentDll/main.c: the party menu asks whether it only restarts a party (a rejoin, or a party that is continued) */
int mp5net_game_rejoin_continue(void)
{
    int r = G.rejoin_continue;
    G.rejoin_continue = 0;
    if (r) host_log("MP5NET-REJOIN: the party menu takes its Continue path");
    return r;
}

/* right after the menu's own SLLoadBoard: the board data came from another console or another day: this session's seats decide who is human */
void mp5net_game_rejoin_loaded(void)
{
    host_log("MP5NET-REJOIN: the party menu loaded the board (turn %d of %d, board %d)", (int)GWSystem.turn, (int)GWSystem.max_turn, (int)GWSystem.board);
    seats_apply();
}

static void engine_ended(void)
{
    const char *t = mp5net_end_text();
    int why = mp5net_end_reason();
    G.lockstep = 0;
    G.frame_open = 0;
    mp5_stall_end();
    snprintf(G.end_text, sizeof G.end_text, "%s", t ? t : "");
    host_log("mp5net: the session engine ended (reason %d): %s", why, G.end_text);
    if (why == MP5NET_END_LEFT || why == MP5NET_END_FINISHED) {
        /* everybody else is gone (or got through the party before this console did): it plays the rest with CPUs in their seats */
        takeover_all_remote();
        host_log("mp5net: playing on alone with CPUs");
    } else if (why == MP5NET_END_DROPPED && rejoin_run()) {
        /* dropped, and the player came back (M5-4): rejoin_run started the party menu's Continue; lockstep goes on from frame 0 */
    } else {
        /* desync / dropped / timeout / cancelled: the party is over for this console */
        abort_to_mode_select(G.end_text[0] ? G.end_text : "The party ended.");
    }
}

/* M5-1: the game's menus and result screens are driven by pad channel 0 (the host, as on a GameCube).  When console 0 dropped, channel 0 is a CPU and nothing
 * could press A any more: the acting host's first seat drives channel 0 too, on every console alike (outside the minigames, where a seat that was human at
 * setup must not be steered by somebody else).  In the party / mini-game menus it also finishes the choices of a player who was dropped while they are open:
 * the menu keeps its own list of humans and waits for each of them. */
static void menu_pad_to_acting_host(const uint8_t state[4])
{
    Mp5netConsoleInfo ci;
    int s, src, ah = mp5net_acting_host();
    if (IS_MINIGAME(omcurovl)) return;
    if (ah < 0 || !mp5net_console_info(ah, &ci) || ci.first_seat < 0 || ci.first_seat >= NSEAT) return;
    src = ci.first_seat;
    if (state[src] != MP5NET_SEAT_HUMAN) return;
    if (state[0] != MP5NET_SEAT_HUMAN) G.cache[0] = G.cache[src];
    if (!IS_SETUP(omcurovl) && omcurovl != DLL_mstory3dll) return;   /* (the party's results listen to one player alone) */
    for (s = 0; s < NSEAT; s++) if (G.seat_gone_here[s]) G.cache[s] = G.cache[src];
}

/* The party's results (mstory3dll result.c fn_1_16924, fn_1_16AD4) listen to the first human seat alone (fn_1_373C): START ends them, A opens the table, B closes it.  If
 * that player has pressed nothing for a minute, they do not keep the others there: everybody's A, B and START count.
 * The closing show before it waits for the winner's A (result_seq.c fn_1_2420): the same rule; for a player who dropped it holds at once.  For the other seats it changes nothing, nobody reads their pads there. */
static void results_watch(const uint8_t state[NSEAT])
{
    static int n[NSEAT];
    u16 any = 0;
    int s;
    if (omcurovl != DLL_mstory3dll) { memset(n, 0, sizeof n); return; }
    for (s = 0; s < NSEAT; s++) {
        if (state[s] != MP5NET_SEAT_HUMAN) continue;
        if (G.cache[s].button || abs(G.cache[s].stickX) > 20 || abs(G.cache[s].stickY) > 20) n[s] = 0;
        else if (n[s] < IDLE_TAKE) n[s]++;
        any |= G.cache[s].button & (PAD_BUTTON_START | PAD_BUTTON_B | PAD_BUTTON_A);
    }
    for (s = 0; s < NSEAT; s++) if (state[s] == MP5NET_SEAT_HUMAN ? n[s] >= IDLE_TAKE : G.seat_gone_here[s]) G.cache[s].button |= any;
}

/* test hook (test builds only): really change this console's game state at a lockstep frame, so the digests differ (MP5_TEST_DIVERGE_AT=<frame>,
 * MP5_TEST_DIVERGE_CONSOLE=<console slot>, default 1) */
static void test_diverge(void)
{
    static int init, at = -1, con = 1;
    if (!init) {
        const char *e;
        init = 1;
        e = MP5_TEST_ENV("MP5_TEST_DIVERGE_AT");
        if (e && *e) at = atoi(e);
        e = MP5_TEST_ENV("MP5_TEST_DIVERGE_CONSOLE");
        if (e && *e) con = atoi(e);
    }
    if (at >= 0 && G.frame >= at && mp5net_my_slot() == con && GWSystem.turn >= 1 && omcurovl != DLL_mentdll) {
        const char *what = MP5_TEST_ENV("MP5_TEST_DIVERGE_WHAT");
        if (what && !strcmp(what, "record")) {
            GWGameStat.mg_record[4] = 77;
            host_log("mp5net test: changed a minigame record of this console at lockstep frame %d", (int)G.frame);
            at = -1;
            return;
        }
        GWPlayer[1].coins += 5;
        host_log("mp5net test: changed this console's game state (player 1 coins +5) at lockstep frame %d", (int)G.frame);
        at = -1;
    }
}

/* test hook (test builds only): MP5_TEST_PAUSE_AT=<lockstep frame> MP5_TEST_PAUSE_MS=<ms>: this console stops talking to the network for that long (a lost connection that
 * comes back): the others drop it; when it resumes the engine says END_DROPPED and the rejoin window (MP5_TEST_REJOIN) takes over */
extern s16 HuWinChoiceNowGet(s16 winId);
static int test_choice_open(void)
{
    int w, p = GWSystem.player_curr;
    if (!IS_BOARD(omcurovl) || p < 0 || p >= NSEAT || GWPlayer[p].com || (GWPlayer[p].port & 3) < G.first_seat || (GWPlayer[p].port & 3) >= G.first_seat + G.nseats) return 0;
    for (w = 0; w < 32; w++) if (HuWinChoiceNowGet((s16)w) >= 0) return 1;
    return 0;
}

static void test_pause(void)
{
    static int init, at = -1, ms = 0;
    static const char *ovl;   /* MP5_TEST_PAUSE_OVL=<start of a module's name>: 200 frames after it came up, instead of a frame number */
    static const char *on;    /* MP5_TEST_PAUSE_ON=choice: from that frame on, wait until the board asks a player of this console something */
    static int in;
    extern const char *host_ovl_current(void) __attribute__((weak));
    if (!init) {
        const char *e;
        init = 1;
        e = MP5_TEST_ENV("MP5_TEST_PAUSE_AT");
        if (e && *e) at = atoi(e);
        e = MP5_TEST_ENV("MP5_TEST_PAUSE_MS");
        if (e && *e) ms = atoi(e);
        ovl = MP5_TEST_ENV("MP5_TEST_PAUSE_OVL");
        on = MP5_TEST_ENV("MP5_TEST_PAUSE_ON");
    }
    if (ovl && host_ovl_current && !strncmp(host_ovl_current(), ovl, strlen(ovl)) && ++in == 200) { at = G.frame; ovl = NULL; }
    if (at >= 0 && G.frame >= at && ms > 0 && omcurovl != DLL_mentdll && (!on || test_choice_open())) {
        int t;
        host_log("mp5net test: this console goes silent for %d ms at lockstep frame %d", ms, (int)G.frame);
        at = -1;
        for (t = 0; t < ms; t += 100) hdnet_sleep_us(100000);   /* (no engine calls at all) */
        host_log("mp5net test: this console is back on the network");
    }
}

/* test hook (host test builds): MP5_TEST_SCENES=w1,401,402,...: from the party setup straight into one board / minigame after the other, MP5_TEST_SCENE_LEN
 * lockstep frames each (or until the scene returns to the setup), then the party ends.  Every console does it on the same lockstep frame. */
extern void host_probe_scene(int board, int mg) __attribute__((weak));
static void test_scenes(void)
{
    static const char *list;
    static int init, len = 3600, start = -1;
    if (!init) {
        const char *e = MP5_TEST_ENV("MP5_TEST_SCENE_LEN");
        init = 1;
        if (e && *e) len = atoi(e);
        list = MP5_TEST_ENV("MP5_TEST_SCENES");
        if (list && !*list) list = NULL;
    }
    if (!list || !host_probe_scene || G.frame < 120 || WipeStatGet()) return;
    if (start >= 0 && G.frame - start < len && !(omcurovl == DLL_mentdll && G.frame - start > 120)) return;
    if (!*list) { list = NULL; if (omcurovl != DLL_modeseldll) goto_mode_select(); return; }
    start = (int)G.frame;
    omovlhisidx = 2;
    host_log("mp5net test: scene %.4s at lockstep frame %d", list, (int)G.frame);
    if (*list == 'w') {
        omOvlHisChg(0, DLL_mstory3dll, 0, 0);   /* as the party setup: the board ends in the results and the closing show, and those in the mode select */
        host_probe_scene(atoi(list + 1) - 1, -1);
    }
    else host_probe_scene(-1, atoi(list));
    while (*list && *list != ',') list++;
    if (*list == ',') list++;
}

/* test hook (test builds only): MP5_TEST_END_AT=<lockstep frame> ends the party at that frame on every console (back to the mode select, so the end-of-party
 * save merge runs); MP5_TEST_END_EARN=1 first books a party's worth of earnings into the session GWGameStat (a play, a record, a character's best) */
static void test_end(void)
{
    static int init, at = -1, earn;
    if (!init) {
        const char *e;
        init = 1;
        e = MP5_TEST_ENV("MP5_TEST_END_AT");
        if (e && *e) at = atoi(e);
        earn = MP5_TEST_ENV("MP5_TEST_END_EARN") != NULL;
    }
    if (at >= 0 && G.frame >= at) {
        int b = GWSystem.board < 9 ? GWSystem.board : 0;
        at = -1;
        if (earn) {
            GWGameStat.board_play_count[b]++;
            GWGameStat.mg_record[0] = GWGameStat.mg_record[0] - 11;
            GWGameStat.present[3] = 1;
            GWPlayer[0].stars_max = GWPlayer[1].stars_max = 7;
            GWPlayer[0].coins_max = GWPlayer[1].coins_max = 123;
            mp5net_game_party_records(b);
            mp5net_save_note_minigame(5);
        }
        host_log("mp5net test: ending the party at lockstep frame %d (earn %d)", (int)G.frame, earn);
        if (omcurovl != DLL_modeseldll) goto_mode_select();
    }
}

/* ---- turn boundary (M5-2): called from resultdll's ResultMain on every console, the same logical point of every turn ---------------------------------------- */
int mp5net_game_turn_boundary(void)
{
    u8 mine[2048], out[2048];
    int olen = 0, rc;
    u32 seed = 0;
    s32 len;
    if (!G.active || !_CheckFlag(FLAG_BOARD_STARTED)) return 0;   /* (a mini-game mode result: no board) */
    len = party_data_get(mine, sizeof mine);
    if (len <= 0) return 0;
    party_sav_write(mine, (int)len);
    if (!G.lockstep || !mp5net_lockstep() || !mp5net_resync_pending()) return 0;
    host_log("mp5net: turn boundary: a repair or a rejoin is ordered (acting host: console %d)", mp5net_acting_host());
    rc = mp5net_resync_boundary(mine, len, out, sizeof out, &olen, &seed);
    mp5_stall_end();
    if (rc > 0) {
        unsigned back = mp5net_rejoin_last_mask() | mp5net_resync_last_skip();
        if (olen != len || party_data_set(out, olen) != olen) {   /* (checked before it was agreed on: does not happen) this console cannot follow and leaves */
            host_log("MP5NET-RESYNC: the board data (%d bytes) is not usable, the party ends here", olen);
            mp5net_resync_give_up();
            return 0;
        }
        /* Every console starts the board again through the party menu's Continue, in step.  Going on in this results screen (as MP5 does) kept what the consoles had
         * different here: its objects, the frame counter, rand8; they were apart again at frame 0 of the new epoch, for one more turn. */
        board_restart(olen, seed);
        if (back) host_log("MP5NET-REJOIN: console(s) %x back at the turn boundary (resync #%d); all consoles restart through the party menu's Continue", back, mp5net_resync_count());
        else {
            mp5_stall_toast_text("Back in sync.", now_ms_clock(), 3500);
            s_toast_up = 1;
            host_log("MP5NET-RESYNC: healed (resync #%d), the board restarts from this turn", mp5net_resync_count());
        }
        return 1;
    }
    return 0;
}

u32 mp5net_game_pad(PADStatus *st, u32 mask)
{
    PADStatus raw[NSEAT];
    u32 r;
    int s, k;
    board_statics_snapshot();
    leave_board_service();
    test_step();
    save_merge_service();
    if (!G.active) {
        if (G.armed) mp5hub_poll();   /* the mode is loading: keep the net layer alive (START block, keep-alives) until the begin barrier */
        return mp5net_replay_pad(st, mask);
    }
    r = VIGetRetraceCount();
    if (G.have_cache && G.cache_retrace == r) return deliver(st, mask);   /* a second PADRead in the same retrace (soft reset check): same answer */
    G.cache_retrace = r;
    G.have_cache = 1;
    memcpy(raw, st, sizeof raw);
    trace_state(G.flush > 0 ? "flush retrace" : "sync");
    clean_status(G.cache);
    if (G.flush > 0) {
        /* the retrace after the begin barrier: every console answers neutral pads, so the game's own pad history (held buttons, repeat counters) starts clean */
        if (G.start_wait) {
            /* a rejoin: the consoles come from different overlays (result screen, board), and a board takes a frame longer to go away.  Lockstep frame 0 is the
             * first retrace at which the party menu is the current overlay, on every console; everything that counts frames or time starts again there. */
            mp5net_poll();
            if (omcurovl == DLL_mentdll || ++G.start_wait > 1800) {
                if (omcurovl != DLL_mentdll) host_log("MP5NET-REJOIN: WARNING: the party menu did not start");
                G.start_wait = 0;
                G.flush = 0;
                mp5net_det_resync(G.start_seed);
                audio_quiesce();
                neutral_game_pads();
            }
        } else G.flush--;
        for (s = 0; s < NSEAT; s++) { if (seat_is_human_at_start(s)) seat_neutral(&G.cache[s]); else seat_absent(&G.cache[s]); }
    } else if (G.lockstep) {
        Mp5Pad local[NSEAT], out[NSEAT];
        uint8_t state[NSEAT];
        memset(local, 0, sizeof local);
        if (G.frame_open) {   /* close the frame that was simulated since the last retrace */
            const Mp5DigestFrame *d = mp5net_digest_last();
            if (d && d->frame != G.last_digest_frame) {
                trace_state("checksum");
                if (MP5_TEST_ENV("MP5_NET_TRACE")) host_log("mp5net trace: audio lf %d streams %d %d %d %d", (int)G.frame, (int)msmStreamGetStatus(0), (int)msmStreamGetStatus(1), (int)msmStreamGetStatus(2), (int)msmStreamGetStatus(3));
                if (MP5_TEST_ENV("MP5_NET_TRACE")) host_log("mp5net trace: checksum lockstep frame %d = digest frame %u hash %08x", (int)G.frame, (unsigned)d->frame, (unsigned)session_ck(d));
                mp5net_wide_frame(mp5net_resync_count(), (int)G.frame);
                mp5net_tick_checksum(G.frame, session_ck(d)); G.last_digest_frame = d->frame; G.no_digest = 0;
            } else if (++G.no_digest == 600) host_log("mp5net: WARNING: no state digest for 600 frames: a party that goes apart would not be noticed");
            mp5net_tick_end();
            G.frame_open = 0;
        }
        for (k = 0; k < G.nseats && k < NSEAT; k++) local[k] = pad_to_wire(&raw[LOCAL_RAW(k)]);
        if (behind_run()) {   /* (frame 0 comes when the party menu runs: G.cache is neutral until then) */
            G.have_cache = 1;
            G.cache_mask = mask_of(G.cache);
            return deliver(st, mask);
        }
        if (mp5net_tick_begin(local, out, state)) {
            G.frame = mp5net_frame();
            G.frame_open = 1;
            test_diverge();
            test_pause();
            test_end();
            test_scenes();
            if ((G.frame & 15) == 0) note_party_progress();
            for (s = 0; s < NSEAT; s++) {
                if (state[s] == MP5NET_SEAT_HUMAN) wire_to_pad(&out[s], &G.cache[s]);
                else {
                    seat_absent(&G.cache[s]);
                    if (state[s] == MP5NET_SEAT_TAKEOVER) takeover_seat(s);
                }
            }
            idle_watch();
            if (IS_BOARD(omcurovl) && omnextovl == DLL_NONE) seats_apply();   /* also after the pause menu's controller page */
            menu_pad_to_acting_host(state);
            gone_pads();
            pause_watch(state);
            results_watch(state);
        } else {
            engine_ended();
        }
    }
    if (!G.lockstep && G.flush <= 0) {
        /* no lockstep (a lone survivor, or the engine ended): this console's own pads on its own seats, CPUs elsewhere */
        for (s = 0; s < NSEAT; s++) seat_absent(&G.cache[s]);
        for (k = 0; k < G.nseats && k < NSEAT; k++) {
            s = G.first_seat + k;
            if (s < NSEAT) { G.cache[s] = raw[LOCAL_RAW(k)]; if (G.cache[s].err != PAD_ERR_NONE) seat_neutral(&G.cache[s]); G.cache[s].analogA = G.cache[s].analogB = 0; }
        }
        if (G.active) {   /* N1: the rules for a pause, the menus and the results hold here too: its players are the humans, this console is the acting host */
            uint8_t state[NSEAT];
            for (s = 0; s < NSEAT; s++) state[s] = s >= G.first_seat && s < G.first_seat + G.nseats ? MP5NET_SEAT_HUMAN : MP5NET_SEAT_CPU;
            menu_pad_to_acting_host(state);
            gone_pads();
            pause_watch(state);
            results_watch(state);
        }
    }
    G.cache_mask = mask_of(G.cache);
    return deliver(st, mask);
}

/* ---- begin / end ----------------------------------------------------------------------------------------------------------------------- */
static void net_path(char *out, size_t cap, const char *file)
{
#ifdef TARGET_VITA
    snprintf(out, cap, "%s/net/%s", GAME_DATA_ROOT, file);
#else
    const char *d = MP5_TEST_ENV("MP5_NET_DIR");   /* tests: one folder per console */
    snprintf(out, cap, "%s/%s", d && *d ? d : "net", file);
#endif
}

static void session_path(char *out, size_t cap)
{
    const char *e = MP5_TEST_ENV("MP5_NET_SESSION_SAVE");
    if (e && *e) snprintf(out, cap, "%s", e);
    else net_path(out, cap, "session.sav");
}

static int board_data_check(const void *d, int len) { return party_data_check((const u8 *)d, len); }

static void session_begin(int kind)
{
    const Mp5HubRules *rules;
    const u8 *gw;
    int gwlen = 0, s;
    SessOpt opt;
    char path[512];
    u64 unix_s;
    int me_first;
    if (mp5hub_begin() != 0) {   /* blocks (bounded, stall banner) until every console is here */
        snprintf(G.end_text, sizeof G.end_text, "%s", mp5hub_why());
        host_log("mp5net: begin barrier failed: %s", G.end_text);
        G.armed = MP5G_KIND_NONE;
        goto_mode_select();
        return;
    }
    rules = mp5hub_rules();
    gw = mp5hub_gw(&gwlen);
    if (opt_parse(gw, gwlen, &opt) != 0) {   /* the same bytes on every console: all of them stop here */
        snprintf(G.end_text, sizeof G.end_text, "The host's party settings could not be read.");
        host_log("mp5net: the host's options (%d bytes) are not usable", gwlen);
        mp5net_leave();
        G.armed = MP5G_KIND_NONE;
        goto_mode_select();
        return;
    }
    me_first = mp5net_local_first_seat();
    memset(&G.cache, 0, sizeof G.cache);
    G.kind = kind;
    G.first_seat = me_first < 0 ? 0 : me_first;
    G.nseats = mp5net_local_seats();
    G.end_text[0] = 0;
    /* 1. everything that is restored at the end */
    memcpy(&G.gw_saved, &GWGameStat, sizeof GWGameStat);
    memcpy(&G.sys_saved, &GWSystem, sizeof GWSystem);
    memcpy(G.player_saved, GWPlayer, sizeof GWPlayer);
    memcpy(G.cfg_saved, GWPlayerCfg, sizeof GWPlayerCfg);
    G.serial_saved = SLSerialNo;
    G.box_saved = curBoxNo;
    G.slot_saved = curSlotNo;
    {   /* (static: without a copy the party's board would land in the player's own save, REVIEW-NET-1224 A8) */
        static u8 keep[sizeof saveBuf] __attribute__((aligned(32)));
        G.savebuf_saved = keep;
        memcpy(keep, &saveBuf, sizeof saveBuf);
    }
    G.save_enable_saved = SaveEnableF;
    G.saved_ok = 1;
    /* 2. the same game state on every console */
    seats_from_engine();
    state_apply_session(rules, &opt);
    board_statics_reset();
    HuARDirFree(DATADIR_BOARD);
    SLSerialNo = 0;
    curBoxNo = 0;
    curSlotNo = 0;
    UnMountCnt = 0;
    mp5net_save_begin(&GWGameStat);   /* M2-4: the baseline the earnings of the party are measured from */
    G.merge_pending = 0;
    SaveEnableF = 0;      /* no card in a session: every console goes past the save screens alike */
    session_path(path, sizeof path);
    host_card_session_begin(path);
    unix_s = mp5net_epoch();
    if (unix_s < GC_UNIX_OFFSET) unix_s = GC_UNIX_OFFSET;
    port_audio_set_lockstep(1);   /* the game reads sound status: from here the mix goes by ticks, the same on every console */
    HuMemPortZeroNew = 1;
    mp5net_det_enter((u32)mp5net_seed(),(OSTime)((unix_s - GC_UNIX_OFFSET) * (u64)OS_TIMER_CLOCK), -1);   /* hard-stops all sound */
    audio_quiesce();
#ifdef TARGET_VITA
    {
        unsigned owned = 0;
        int k;
        for (k = 0; k < G.nseats; k++) owned |= 1u << (G.first_seat + k);
        mp5_seats_begin_session(owned, mp5_padmap_device_mask());   /* this console's pads fill its seats; rumble follows (D17) */
    }
#endif
    mp5_stall_reset();
    mp5net_resync_set_check(board_data_check);
    mp5net_resync_enable(true);   /* M5-2: a digest mismatch is healed at the next turn boundary instead of ending the party */
    if (!s_stall_pad) s_stall_pad = default_stall_pad;
    neutral_game_pads();
    G.active = 1;
    G.lockstep = 1;
    G.frame_open = 0;
    G.frame = 0;
    G.flush = 1;
    G.have_cache = 0;
    digest_forget();
    G.end_dll = DLL_modeseldll;
    G.board_reset = 0;
    G.idle_player = -1;
    G.rejoin_continue = 0;
    G.start_wait = 0;
    for (s = 0; s < NSEAT; s++) memset(&G.idle_last[s], 0, sizeof G.idle_last[s]);
    if (opt.has_board && kind == MP5G_KIND_PARTY && party_data_set(opt.board, PARTY_DATA_SIZE) == PARTY_DATA_SIZE) {
        G.rejoin_continue = 1;
        host_log("mp5net: continuing a party: turn %d of %d", (int)GWSystem.turn, (int)GWSystem.max_turn);
    } else if (kind == MP5G_KIND_PARTY) party_sav_forget();
    trace_state("begin");
    host_log("mp5net: session begins: %s, seed %08x, epoch %llu, console %d, seats %d..%d, unlock_all %d",
             kind == MP5G_KIND_MINIGAME ? "Minigame Mode" : "Party Mode", (unsigned)mp5net_seed(), (unsigned long long)unix_s, mp5net_my_slot(),
             G.first_seat, G.first_seat + G.nseats - 1, rules ? rules->unlock_all : 0);
}

static void session_close(const char *why)
{
    if (!G.active) return;
    host_log("mp5net: session closes (%s)", why ? why : "");
    if (G.lockstep) {
        if (G.frame_open) { mp5net_tick_end(); G.frame_open = 0; }
        mp5net_finish();
    }
    mp5hub_poll();
    mp5net_det_leave();
    HuMemPortZeroNew = 0;
    mp5net_resync_enable(false);
    host_card_session_end();
    if (G.saved_ok) {
        GameStat party_end;
        note_party_progress();
        memcpy(&party_end, &GWGameStat, sizeof party_end);   /* the session GWGameStat as the party left it (records, plays) */
        memcpy(&GWGameStat, &G.gw_saved, sizeof GWGameStat);
        memcpy(&GWSystem, &G.sys_saved, sizeof GWSystem);
        memcpy(GWPlayer, G.player_saved, sizeof GWPlayer);
        memcpy(GWPlayerCfg, G.cfg_saved, sizeof GWPlayerCfg);
        SLSerialNo = G.serial_saved;
        curBoxNo = G.box_saved;
        curSlotNo = G.slot_saved;
        save_merge_after_party(&party_end);
        if (G.savebuf_saved) { memcpy(&saveBuf, G.savebuf_saved, sizeof saveBuf); }
        SaveEnableF = G.save_enable_saved;
    }
    G.savebuf_saved = NULL;
    G.saved_ok = 0;
#ifdef TARGET_VITA
    mp5_seats_end_session();
#endif
    mp5_stall_end();
    G.active = 0;
    G.lockstep = 0;
    G.armed = MP5G_KIND_NONE;
    G.have_cache = 0;
    port_audio_set_lockstep(0);
    board_statics_reset();
    HuARDirFree(DATADIR_BOARD);   /* a party that ended in the middle of a board left its data there */
}

static void abort_to_mode_select(const char *why)
{
    host_log("mp5net: the party is over for this console: %s", why);
    if (omcurovl != DLL_modeseldll) goto_mode_select();
}

void mp5net_game_ovl_start(s16 dllno)
{
    G.modesel = 0;
    if (G.active && MP5_TEST_ENV("MP5_NET_TRACE")) host_log("mp5net trace: overlay %d starts", (int)dllno);
    if (G.active) {
        if (G.board_reset) { G.board_reset = 0; board_statics_reset(); HuARDirFree(DATADIR_BOARD); }
        memset(G.seat_gone_here, 0, sizeof G.seat_gone_here);
        if (dllno == (s16)G.end_dll) { session_close("back at the mode select"); return; }
        if (!IS_SETUP(dllno)) seats_apply();          /* before ObjectSetup: the minigames copy who is a CPU there */
        if (IS_MINIGAME(dllno)) mp5net_save_note_minigame((s16)GWSystem.mg_next);
        return;
    }
    if (G.armed == MP5G_KIND_PARTY && dllno == DLL_mentdll) session_begin(MP5G_KIND_PARTY);
    else if (G.armed == MP5G_KIND_MINIGAME && dllno == DLL_mgmodedll) session_begin(MP5G_KIND_MINIGAME);
}

/* src/REL/modeseldll/modesel.c: called every frame the mode wheel is up and waits for input */
void mp5net_game_modesel_idle(void) { G.modesel = 1; }
int mp5net_game_modesel_ready(void) { return G.modesel && omcurovl == DLL_modeseldll; }

int mp5net_game_launch(int kind)
{
    int i;
    if (G.active || G.armed) return -1;
    if (kind != MP5G_KIND_PARTY && kind != MP5G_KIND_MINIGAME) return -1;
    if (omcurovl != DLL_modeseldll || !G.modesel || WipeStatGet()) return -2;
    if (mp5hub_phase() != MP5HUB_READY) return -3;
    G.armed = kind;
    G.modesel = 0;
    /* what the mode select does when a mode is chosen (modeseldll/main.c fn_1_414); the rest of the state is set at the begin barrier */
    for (i = 0; i < NSEAT; i++) GWPlayerCfg[i].pad_idx = (s16)i;
    _ClearFlag(FLAG_ID_MAKE(1, 0));
    _ClearFlag(FLAG_ID_MAKE(1, 8));
    _ClearFlag(FLAG_ID_MAKE(1, 12));
    _ClearFlag(FLAG_ID_MAKE(1, 11));
    omOvlHisChg(0, DLL_modeseldll, 1, 0);
    omOvlCallEx(kind == MP5G_KIND_MINIGAME ? DLL_mgmodedll : DLL_mentdll, 1, 0, 0);
    return 0;
}

/* The disc's own identity for the join check: the data files' sizes (another region or a modified disc plays another game).  A disc whose files
 * have the same sizes counts as the same: the program code is ours in both USA revisions.
 * 0 = not known (unchecked). */
uint32_t mp5net_game_disc_id(void)
{
    static uint32_t id;
#define DATADIR(name, path) path,
    static const char *const k_file[] = {
#include "datadir_table.h"
        "mess/mini.dat", "mess/board.dat", "mess/mini_e.dat", "mess/board_e.dat", "sound/mpgcsnd.msm", "sound/mpgcstr.pdt"
    };
#undef DATADIR
    uint32_t h = 2166136261u, n = 0;
    size_t i;
    if (id) return id;
    for (i = 0; i < sizeof k_file / sizeof k_file[0]; i++) {
        DVDFileInfo fi;
        uint32_t w[2];
        s32 e = DVDConvertPathToEntrynum((char *)k_file[i]);
        w[0] = (uint32_t)i;
        w[1] = 0xFFFFFFFFu;
        if (e >= 0 && DVDFastOpen(e, &fi)) { w[1] = fi.length; DVDClose(&fi); n++; }
        h = mp5net_digest_hash(w, sizeof w, h);
    }
    id = n ? (h ? h : 1) : 0;
    return id;
}

/* ---- host test entry ------------------------------------------------------------------------------------------------------------------ */
static struct {
    int init, enabled, host;
    int stage;             /* 0 wait mode select, 1 settle, 2 hub open, 3 lobby, 4 started, 5 launched, 6 done */
    int settle, wait;
    int consoles, seats, delay, drop_ms, kind, exit_at_end;
    unsigned seed;
    u64 epoch;
    char hostaddr[64], name[32], version[32];
    unsigned fp;
    Mp5HubConfig cfg;
} T;

static void test_init(void)
{
    const char *e;
    T.init = 1;
    e = MP5_TEST_ENV("MP5_NET_ROLE");
    if (!e || !*e) return;
    T.enabled = 1;
    T.host = !strcmp(e, "host");
    T.consoles = MP5_TEST_ENV("MP5_NET_CONSOLES") ? atoi(MP5_TEST_ENV("MP5_NET_CONSOLES")) : 2;
    T.seats = MP5_TEST_ENV("MP5_NET_SEATS") ? atoi(MP5_TEST_ENV("MP5_NET_SEATS")) : 1;
    T.delay = MP5_TEST_ENV("MP5_NET_DELAY") ? atoi(MP5_TEST_ENV("MP5_NET_DELAY")) : 0;
    T.drop_ms = MP5_TEST_ENV("MP5_NET_DROP_MS") ? atoi(MP5_TEST_ENV("MP5_NET_DROP_MS")) : 20000;
    T.settle = MP5_TEST_ENV("MP5_NET_SETTLE") ? atoi(MP5_TEST_ENV("MP5_NET_SETTLE")) : 150;
    T.kind = MP5_TEST_ENV("MP5_NET_MODE") && !strcmp(MP5_TEST_ENV("MP5_NET_MODE"), "minigame") ? MP5G_KIND_MINIGAME : MP5G_KIND_PARTY;
    T.seed = MP5_TEST_ENV("MP5_NET_SEED") ? (unsigned)strtoul(MP5_TEST_ENV("MP5_NET_SEED"), NULL, 0) : 0x13579bdfu;
    T.epoch = MP5_TEST_ENV("MP5_NET_EPOCH") ? strtoull(MP5_TEST_ENV("MP5_NET_EPOCH"), NULL, 0) : 1767225600ull;
    T.exit_at_end = MP5_TEST_ENV("MP5_NET_EXIT") != NULL;
    snprintf(T.hostaddr, sizeof T.hostaddr, "%s", MP5_TEST_ENV("MP5_NET_HOST") ? MP5_TEST_ENV("MP5_NET_HOST") : "127.0.0.1:24506");
    snprintf(T.name, sizeof T.name, "%s", MP5_TEST_ENV("MP5_NET_NAME") ? MP5_TEST_ENV("MP5_NET_NAME") : (T.host ? "HOST" : "GUEST"));
    snprintf(T.version, sizeof T.version, "%s", MP5_TEST_ENV("MP5_NET_VERSION") ? MP5_TEST_ENV("MP5_NET_VERSION") : VERSION_DEFAULT);
    T.fp = MP5_TEST_ENV("MP5_NET_FP") ? (unsigned)strtoul(MP5_TEST_ENV("MP5_NET_FP"), NULL, 0) : fnv32(T.version, fnv32("MP4NET1", 2166136261u));
    memset(&T.cfg, 0, sizeof T.cfg);
    T.cfg.net.fingerprint = T.fp;
    snprintf(T.cfg.net.version, sizeof T.cfg.net.version, "%s", T.version);
    T.cfg.net.disc_id = mp5net_game_disc_id();
    T.cfg.net.port = MP5_TEST_ENV("MP5_NET_PORT") ? (uint16_t)atoi(MP5_TEST_ENV("MP5_NET_PORT")) : 0;
    T.cfg.net.name = T.name;
    T.cfg.net.local_seats = T.seats;
    T.cfg.net.delay = T.delay;
    T.cfg.net.drop_ms = T.drop_ms;
    T.cfg.link = MP5HUB_LINK_UDP;
    host_log("mp5net test entry: role %s, name %s, seats %d, consoles %d, mode %s, port %d, drop %d ms", T.host ? "host" : "guest", T.name, T.seats, T.consoles,
             T.kind == MP5G_KIND_MINIGAME ? "minigame" : "party", (int)T.cfg.net.port, T.drop_ms);
}

static int test_headless(void) { if (!T.init) test_init(); return T.enabled; }

static void test_step(void)
{
    if (!T.init) test_init();
    if (!T.enabled || T.stage >= 6) return;
    if (G.active) {
        if (T.stage < 5) T.stage = 5;
        return;
    }
    if (T.stage == 5) {   /* the party ended and the game is back at the mode select */
        if (omcurovl == DLL_modeseldll && G.modesel && !G.merge_pending) {   /* (after the end-of-party save was written) */
            host_log("MP5NET-TEST: session ended: %s", G.end_text[0] ? G.end_text : "ok");
            T.stage = 6;
            if (T.exit_at_end) host_request_quit();
        }
        return;
    }
    if (T.stage >= 2 && T.stage < 5) mp5hub_poll();
    switch (T.stage) {
    case 0:
        if (omcurovl == DLL_modeseldll && G.modesel) { T.stage = 1; T.wait = 0; }
        break;
    case 1:
        if (omcurovl != DLL_modeseldll) { T.stage = 0; break; }
        if (++T.wait >= T.settle) {
            if (mp5hub_open(&T.cfg, mp5net_game_callbacks()) < 0) { host_log("MP5NET-TEST: link failed: %s", mp5hub_why()); T.stage = 6; break; }
            T.stage = 2;
        }
        break;
    case 2:
        if (mp5hub_phase() == MP5HUB_BROWSE) {
            int rc = T.host ? mp5hub_host(NULL) : mp5hub_join_ip(T.hostaddr, NULL);
            if (rc != 0) { host_log("MP5NET-TEST: %s failed: %s", T.host ? "host" : "join", mp5hub_why()); T.stage = 6; break; }
            T.stage = 3; T.wait = 0;
            host_log("MP5NET-TEST: lobby: %s", T.host ? "hosting" : T.hostaddr);
        } else if (mp5hub_phase() == MP5HUB_FAILED) { host_log("MP5NET-TEST: link failed: %s", mp5hub_why()); T.stage = 6; }
        break;
    case 3:
        T.wait++;
        if (T.host || mp5hub_phase() == MP5HUB_HOSTING) {   /* (a guest that took over a lobby whose host left starts the party for the rest) */
            if (mp5net_console_count() >= (T.host ? T.consoles : T.consoles - 1) && mp5net_console_count() >= 2 && T.wait > 120 + (T.host ? 0 : 60)) {
                if (mp5net_game_host_start(T.kind, MP5_TEST_ENV("MP5_NET_CONTINUE") != NULL, T.seed, T.epoch) != 0) { host_log("MP5NET-TEST: start failed: %s", mp5hub_why()); T.stage = 6; break; }
                T.stage = 4;
                host_log("MP5NET-TEST: START sent (%d consoles)", mp5net_console_count());
            }
        } else if (mp5hub_phase() == MP5HUB_READY) T.stage = 4;
        else if (mp5hub_phase() == MP5HUB_BROWSE && T.wait > 30) { host_log("MP5NET-TEST: join refused: %s", mp5hub_why()); T.stage = 6; }
        if (T.wait > 60 * 60 * 5) { host_log("MP5NET-TEST: lobby timeout"); T.stage = 6; }
        break;
    case 4:
        if (mp5hub_phase() == MP5HUB_READY) {
            int rc = mp5net_game_launch(T.kind);
            if (rc == 0) { T.stage = 5; host_log("MP5NET-TEST: launching %s mode", T.kind == MP5G_KIND_MINIGAME ? "Minigame" : "Party"); }
            else if (rc == -2) host_log("MP5NET-TEST: waiting for the mode select");
        } else if (mp5hub_phase() == MP5HUB_FAILED || mp5hub_phase() == MP5HUB_ENDED) { host_log("MP5NET-TEST: lobby ended: %s", mp5hub_why()); T.stage = 6; }
        break;
    }
}
