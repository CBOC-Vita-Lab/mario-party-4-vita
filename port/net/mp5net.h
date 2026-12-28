/* mp5net: the netplay engine (deterministic input lockstep of the four GameCube pad channels), forked from Melee HD's hdnet.
 *
 * Differences from hdnet (design: port/reports/mp-design.md sections 1, 4, 5.1):
 *   - a console owns 1..4 SEATS (pad channels); the wire carries the pads of all of a console's seats; at most 4 seats in a session
 *   - START carries a session block (the host's packed GwCommon + rules, up to MP5NET_BLOCK_MAX bytes), sent in chunks over the reliable channel
 *     and verified with SHA-256 before the joiner reports READY
 *   - drop to CPU: a console that stays silent for drop_ms (20 s) or says Leave is dropped on ONE frame agreed by every survivor
 *     (F = the highest frame any survivor holds of that console's pads; whoever lacks frames up to F gets them forwarded); from F+1 its seats
 *     read as "no controller" and the game hook turns them into CPUs
 *   - the lowest surviving console is the ACTING HOST (it starts drop agreements); when the host drops the next one takes over, the party goes on
 *   - no spectators, no chat, no scene hand-off marks; a clean end of the session is mp5net_finish()
 *   - build fingerprint + version text + disc id exchanged at join; a mismatch is refused with a plain sentence (mp5net_end_text)
 * Everything is called from the GAME THREAD; there is no internal thread. */
#ifndef MP5NET_H
#define MP5NET_H

#include "hdnet.h" /* vendored: HdnetAddr, HdnetTransportKind (the types the vendored transports use) */
#include "mp5net_ids.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MP5NET_MAX_CONSOLES 4
#define MP5NET_MAX_SEATS 4
#define MP5NET_NAME_MAX 16        /* bytes incl. NUL */
#define MP5NET_BLOCK_MAX 4096     /* session block: GwCommon packed is about 1.4 KB */

/* One pad sample on the wire (8 bytes). analogA/analogB are not carried: sessions zero them (no MP5 code reads them). */
typedef struct Mp5Pad {
    uint16_t button;
    int8_t sx, sy, cx, cy;
    uint8_t lt, rt;
} Mp5Pad;

typedef enum Mp5netState {
    MP5NET_IDLE = 0,
    MP5NET_HOSTING,      /* lobby open on the host, consoles may join */
    MP5NET_JOINING,      /* join sent, waiting for the welcome */
    MP5NET_LOBBY,        /* joined; waiting for the host to start */
    MP5NET_READY,        /* START (and the whole session block) received/sent: call mp5net_begin() */
    MP5NET_RUNNING,      /* lockstep running */
    MP5NET_RECONNECTING, /* a console went silent mid-session: everybody waits (until the drop) */
    MP5NET_ENDED,        /* over: see mp5net_end_reason() / mp5net_end_text() */
    MP5NET_REJOINING     /* this console was dropped and asked to come back: waiting for the next turn boundary (mp5net_rejoin_*) */
} Mp5netState;

typedef enum Mp5netEnd {
    MP5NET_END_NONE = 0,
    MP5NET_END_LEFT = 1,         /* everybody else left */
    MP5NET_END_TIMEOUT = 2,      /* nobody heard / a wait never ended */
    MP5NET_END_DESYNC = 3,       /* frame digests disagreed */
    MP5NET_END_INCOMPATIBLE = 4, /* version / build / disc / protocol differs (end text says which) */
    MP5NET_END_BLOCK = 5,        /* the session block did not verify */
    MP5NET_END_FULL = 6,         /* room or seats full */
    MP5NET_END_CANCELLED = 7,    /* this console left (mp5net_leave) */
    MP5NET_END_DROPPED = 8,      /* the others dropped this console (it was silent too long): "Connection lost" */
    MP5NET_END_FINISHED = 9,     /* clean end: mp5net_finish() here or on every console */
    MP5NET_END_HOSTLEFT = 10,    /* the host left or vanished while still in the lobby */
    MP5NET_END_KICKED = 11,      /* the host removed this console from the lobby ("The host removed you from the room.") */
    MP5NET_END_REJOIN_REFUSED = 13, /* a rejoin was refused: the party has ended ("The party has already ended, so you can't rejoin.") */
    MP5NET_END_UNREACHABLE = 14, /* a rejoin found nobody of the party for a minute; it can be tried again */
    MP5NET_END_SLEEP = 12        /* this console went to sleep (system resume): the session cannot be rejoined in v1, mp-design 4.5 ("The console went to sleep...") */
} Mp5netEnd;

typedef enum Mp5netEvent {
    MP5NET_EV_STATE = 1,         /* arg = new Mp5netState */
    MP5NET_EV_PEER_JOINED = 2,   /* arg = console slot */
    MP5NET_EV_PEER_LEFT = 3,     /* arg = console slot (lobby: gone; lockstep: said Leave, the drop follows) */
    MP5NET_EV_DELAY = 4,         /* arg = new input delay in frames */
    MP5NET_EV_DESYNC = 5,        /* arg = frame */
    MP5NET_EV_RECONNECTING = 6,  /* arg = console slot that went silent */
    MP5NET_EV_RECONNECTED = 7,   /* arg = console slot */
    MP5NET_EV_START = 8,         /* the host started: state is READY */
    MP5NET_EV_PEER_DROPPED = 9,  /* arg = console slot; its seats become CPUs on frame mp5net_drop_frame()+1 */
    MP5NET_EV_HOST_CHANGED = 10, /* arg = console slot of the new acting host */
    MP5NET_EV_PEER_REJOINED = 11 /* arg = console slot that is back in the party (its seats are human again from frame 0 of the new epoch); also on the console that rejoined (arg = its own slot) */
} Mp5netEvent;

typedef struct Mp5netCallbacks {
    void (*on_event)(int event, int arg, void* ud);
    /* Called about every 16 ms from INSIDE a blocking wait (waiting for a console's input, the begin barrier, finish): the UI may draw one
     * frame ("Waiting for KIRA..."). stalled_ms counts this wait. */
    void (*on_stall)(int stalled_ms, void* ud);
    void* ud;
} Mp5netCallbacks;

typedef struct Mp5netConfig {
    uint32_t fingerprint;                /* build fingerprint: VPK version + git id + module table hash; a console with another one is refused */
    char version[MP5NET_VERSION_MAX];    /* human version "1.2" for the refusal sentence */
    uint32_t disc_id;                    /* hash of the disc's FST + main.dol size (a different region/revision is refused); 0 = unchecked */
    uint16_t port;                       /* 0 = MP5NET_PORT */
    const char* name;                    /* display name, up to 15 bytes UTF-8 */
    int max_consoles;                    /* host: 2..4 */
    int local_seats;                     /* seats this console brings: 1..4 (a PS TV with two pads online: 2) */
    int delay;                           /* 0 = Auto (2..8 frames), else 1..16 frames */
    int drop_ms;                         /* silence before a console becomes a CPU; 0 = 20000 */
    int transport;                       /* HdnetTransportKind */
    int no_auth;                         /* 1 = no datagram authentication on direct paths (tests only; env MP5NET_NOAUTH=1 does the same) */
} Mp5netConfig;

/* ---- lifecycle ------------------------------------------------------------------------------------------------------ */
int mp5net_init(const Mp5netConfig* cfg, const Mp5netCallbacks* cb); /* 0 ok, <0 error (transport down) */
void mp5net_shutdown(void);
void mp5net_poll(void); /* once per frame in menus; also called by the engine itself during a session */

/* ---- rooms ----------------------------------------------------------------------------------------------------------
 * Host: mp5net_host() opens the lobby; consoles join (a console that asks for more seats than are free is refused FULL).
 * mp5net_host_start() sends START + the session block to everybody (state -> READY on all). Every console then calls mp5net_begin() when it
 * is at the same logical point (the start of the target overlay); begin blocks (bounded, on_stall) until all are there; then frame 0 starts. */
int mp5net_host(void);
int mp5net_join(const HdnetAddr* host);
int mp5net_join_slot(const HdnetAddr* host, int want_slot);
void mp5net_set_passcode(const char* code);
/* host only; needs >= 2 consoles; block = the host's packed GwCommon + rules (<= MP5NET_BLOCK_MAX); seed/epoch are agreed session values. 0 ok */
int mp5net_host_start(uint32_t seed, uint64_t epoch, const void* block, int block_len);
int mp5net_begin(void);   /* 0 ok, <0 failed (state ENDED) */
void mp5net_finish(void); /* clean end at an agreed frame (e.g. back at mdsel): waits (bounded) until peers hold our last inputs, then tells them */
void mp5net_leave(void);  /* this console leaves: tells the peers (they turn its seats into CPUs) and ends the session */
void mp5net_kick(int slot); /* host only, lobby only */
void mp5net_note_sleep(void); /* any thread, atomics only: this console slept (vita_power.c resume hook); the next mp5net_poll / pump tells the peers and ends the session (END_SLEEP) */
void mp5net_reset(void);  /* after an ended session: back to IDLE; the transport stays up */

/* ---- queries (safe any time) ----------------------------------------------------------------------------------------- */
Mp5netState mp5net_state(void);
int mp5net_end_reason(void);       /* Mp5netEnd */
const char* mp5net_end_text(void); /* plain sentence for the end screen ("" when none) */
int mp5net_my_slot(void);          /* console slot 0..3, -1 none */
int mp5net_console_count(void);    /* consoles in the lobby/session (dropped ones included until the session ends) */
int mp5net_acting_host(void);      /* lowest console slot that is neither dropped nor leaving; -1 none */
bool mp5net_is_acting_host(void);
uint32_t mp5net_seed(void);
uint64_t mp5net_epoch(void);
const uint8_t* mp5net_block(int* len); /* the verified session block (valid from READY until reset) */
int32_t mp5net_frame(void);        /* lockstep frame about to be simulated, -1 outside lockstep */
int mp5net_local_seats(void);      /* seats of this console */
int mp5net_local_first_seat(void); /* seat number (pad channel) of this console's first seat, -1 before START */

typedef struct Mp5netConsoleInfo {
    int present;
    int slot;
    int connected;     /* heard within the last second (or this console) */
    int dropped;       /* agreed drop */
    int leaving;       /* said Leave, drop pending */
    int nseats;
    int first_seat;    /* -1 before START */
    char name[MP5NET_NAME_MAX];
    HdnetAddr addr;
    int rtt_ms;        /* -1 until measured */
    int jitter_ms;
    int loss_permille;
    int path_kind;     /* 0 unknown, 1 LAN/direct, 2 internet P2P, 3 relay, 4 ad hoc */
} Mp5netConsoleInfo;
int mp5net_console_info(int slot, Mp5netConsoleInfo* out); /* 0 if absent */

typedef enum Mp5netSeatState {
    MP5NET_SEAT_CPU = 0,       /* empty seat, or a human seat after its drop frame: no controller, the game runs a CPU */
    MP5NET_SEAT_HUMAN = 1,     /* a human's synced pad */
    MP5NET_SEAT_TAKEOVER = 2   /* THIS frame is the first one without the human (frame F+1): flip GwPlayer[s].comF / type here */
} Mp5netSeatState;
int mp5net_seat_console(int seat); /* console slot owning the seat, -1 empty/unknown */
int32_t mp5net_drop_frame(int console_slot); /* the agreed F of a dropped console, -1 if not dropped */

typedef struct Mp5netStats {
    int delay_setting;
    int delay_frames;
    int rtt_ms, jitter_ms, loss_permille;
    int quality;        /* 0 stable, 1 warning, 2 stalling, 3 reconnecting */
    int32_t frame;
    uint32_t stalls, stall_ms, max_stall_ms, resent, desyncs;
    uint32_t drops;     /* consoles dropped so far */
    int lead_x100;
    uint64_t bytes_tx, bytes_rx;
    uint32_t packets_tx;
} Mp5netStats;
void mp5net_stats(Mp5netStats* out);
void mp5net_set_delay(int setting);

/* ---- per-tick entry points for the game hooks (game thread) ----------------------------------------------------------- */
bool mp5net_lockstep(void); /* RUNNING or RECONNECTING */
/* Start of frame f: hand in this console's local seat pads (local[0..local_seats-1]); get the synced pads of seats 0..3 and their state
 * (Mp5netSeatState). Blocks, bounded, until every needed input of this frame is here; returns false when the session ended meanwhile (the caller
 * then leaves the session: pads are neutral, seats CPU). */
bool mp5net_tick_begin(const Mp5Pad local[4], Mp5Pad out[4], uint8_t seat_state[4]);
/* The digest of the frame just simulated (light digest, 32 bit). Sent in every packet; after a mismatch see the turn boundary below. */
void mp5net_tick_checksum(int32_t frame, uint32_t ck);
void mp5net_tick_end(void); /* advances the frame counter */
uint64_t mp5net_pace_adjust_ns(void); /* extra ns to add to the next frame's wait (time sync: this console is ahead) */
/* ---- the turn boundary: repair and rejoin (docs/NET.md section 1) ------------------------------------------------------------------------
 * With this enabled a digest mismatch does not end the party.  The acting host orders the repair in its input stream, so every console knows of it from the same frame on.
 * After a mismatch one side is right: the one with more than half of the consoles, else the acting host's.  The right side stops at its next TURN BOUNDARY (a point the game
 * reaches at the end of every turn) and calls mp5net_resync_boundary(); the wrong side plays on until the right side waits there, then leaves its turn
 * (mp5net_resync_behind_ms, mp5net_resync_skip).  Everybody goes on from the right side's board data, in a new epoch, from frame 0.
 * Not enabled (Mini-Game mode has no turns): after a mismatch the wrong side ends with MP5NET_END_DESYNC, the others play on. */
void mp5net_resync_enable(bool on);          /* before the session */
void mp5net_resync_set_check(int (*check)(const void* data, int len)); /* the game's check of board data from another console, 0 = usable; NULL = none */
bool mp5net_resync_pending(void);            /* a repair or a rejoin is ordered for the next boundary */
bool mp5net_resync_waiting(void);            /* inside a boundary (the stall window says so) */
int mp5net_waiting_for(void);                /* the console that the current wait is for, -1 unknown: while a frame's input is missing, and at the boundary */
int mp5net_resync_count(void);               /* boundaries carried out in this session */
int mp5net_resync_fails(void);               /* decisions of the current boundary that came to nothing; 0 after a success */
void mp5net_resync_give_up(void);            /* this console leaves the party (it cannot use the data) */
void mp5net_resync_request(void);            /* tests: this console alone behaves as if a repair were ordered */
/* Call it at EVERY turn boundary with this console's board data (at most 1,200 bytes; out_max at least that).  0: nothing to do, play on.  1: `out` holds the board data of the
 * party (also on the console it comes from), *new_seed the new seed; load it, the next mp5net_tick_begin is frame 0.  -1: the session is over.  Blocks, calling on_stall;
 * mp5net_leave() from there gives up.  A console that does not come is left out after drop_ms + 2 s, a rejoiner after 10 s. */
int mp5net_resync_boundary(const void* mine, int mine_len, void* out, int out_max, int* out_len, uint32_t* new_seed);
/* Wrong side: how long the right side has waited for this console (-1: it does not), and the way there from the middle of a turn. */
int mp5net_resync_behind_ms(void);
int mp5net_resync_skip(void* out, int out_max, int* out_len, uint32_t* new_seed);
void mp5net_resync_offer(const void* mine, int len); /* before mp5net_resync_skip: this console's state, used only when nobody is left who finished the turn */
unsigned mp5net_resync_last_skip(void);      /* who came that way to the last boundary */

/* A console that was dropped may come back at the next boundary.  mp5net_rejoin_begin() asks (state REJOINING); mp5net_rejoin_boundary() blocks, calling on_stall, until the
 * party took it in (1, as above), the party is over (-1, MP5NET_END_REJOIN_REFUSED) or nobody was heard for a minute (-1, MP5NET_END_UNREACHABLE: it can be tried again). */
bool mp5net_rejoin_possible(void);
int mp5net_rejoin_begin(void);       /* 0 ok (state REJOINING), <0 not possible */
int mp5net_rejoin_boundary(void* out, int out_max, int* out_len, uint32_t* new_seed);
unsigned mp5net_rejoin_last_mask(void); /* bit per console slot: who came back at the last boundary */
bool mp5net_rejoin_waiting(void);       /* somebody is ordered to come back at the next boundary */

/* Application messages on the reliable channel (type >= 0x10). */
bool mp5net_app_send(uint8_t type, const void* payload, int len);
int mp5net_app_recv(uint8_t* type, void* payload, int max); /* >= 0 length, -1 empty */
/* The same, plus the console slot of the peer the datagram really came from (taken from the connection, never from the payload): use this to decide who a message is from. */
int mp5net_app_recv_from(uint8_t* type, void* payload, int max, int* from_slot);

/* ---- same-Wi-Fi discovery (the host broadcasts a beacon each second while its lobby is open) -------------------------------- */
typedef struct Mp5netLanEntry {
    char name[MP5NET_NAME_MAX];
    HdnetAddr addr;
    int consoles, max_consoles, seats_used, in_session;
    int age_ms;
} Mp5netLanEntry;
int mp5net_lan_listen(int on);
int mp5net_lan_list(Mp5netLanEntry* out, int max);

/* ---- diagnostics ------------------------------------------------------------------------------------------------------ */
/* Sanitized JSON for a problem report: counters, delay history, drops, the last 64 digests; no names or addresses. Returns the length. */
size_t mp5net_report_json(char* buf, size_t cap);
void mp5net_log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
/* Digest log for the harness (MP5NET_CK_LOG=<file>): one "frame digest" line per frame. */
void mp5net_ck_log(int32_t frame, uint32_t ck);

#ifdef __cplusplus
}
#endif

#endif
