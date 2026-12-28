/* mp5net engine: deterministic input lockstep of up to four consoles / four pad channels (seats) over an unreliable datagram transport.
 * Forked from Melee HD's hdnet_core.cpp (platforms/vita-hd/net, same authors); the lockstep core, link statistics, adaptive delay, time sync and
 * reliable channel are as in Melee. Changed for Mario Party 5 (design port/reports/mp-design.md sections 1, 3.3, 4, 5.1):
 *
 *   Seats      A console owns 1..4 seats. Its input packets carry the pads of all its seats (8 bytes each). Seats are numbered in console-slot order
 *              at START (the host is console 0 = channel 0, which drives the game's menus). An empty seat is a CPU for the whole session.
 *   Block      START carries seed, epoch and a SESSION BLOCK (the host's packed GwCommon + rules) in R_BLOCK chunks, verified with SHA-256.
 *   Drop       A console silent for drop_ms (or that said Leave) becomes a CPU on ONE frame agreed by all survivors:
 *                1. the initiator (lowest surviving console that is not itself a target) sends R_DROP_QUERY{targets};
 *                2. every survivor FREEZES the targets (ignores their inputs from then on) and answers R_DROP_HAVE{newest contiguous frame it holds};
 *                3. F = the maximum (no console can have simulated past its own have, so nobody has passed F); R_DROP{targets, F} goes to everybody;
 *                4. survivors that lack frames up to F ask for them (P_FWDREQ) and any survivor that has them forwards them (P_FWD);
 *                5. from F+1 the target's seats read as CPU (tick output state TAKEOVER on F+1, CPU after).
 *              A survivor that does not answer the query is added to the targets and the query restarts. A dropped console that is still alive is
 *              told with P_DROPPED and ends with END_DROPPED.
 *   Host       Nothing but the drop initiative depends on the host (full mesh, everybody simulates): when console 0 drops, the next console is
 *              the acting host (mp5net_acting_host) and the session goes on.
 *   Removed    Spectators, chat, the scene hand-off marks (a session begins and ends at agreed overlay boundaries: mp5net_begin / mp5net_finish).
 *
 * Model: every console samples its pads each tick and writes them into slot (frame + delay) of its input ring; the ring is streamed to every other
 * console (full mesh) with redundancy until acknowledged. Tick f runs when the slots of frame f of ALL live consoles are present: a missing remote
 * input makes the tick WAIT (bounded, with the stall callback so the UI can keep presenting), never run ahead. Same binary + same inputs + same
 * seed -> same result. Every packet carries the newest (frame, digest) the sender computed.
 *
 * Orders (rejoin, repair) are inputs: the acting host writes them into its own input stream (Peer::ctl), so every console applies them on the same frame, also when
 * the host dies meanwhile.  The turn boundary: see "the turn boundary" below; docs/NET.md section 1. */
#include "mp5net.h"
#include "hdnet_tx.h"
#include "../include/port/test_env.h"

#include <new>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace NpNet { bool SystemRandom(void*, void* out, size_t n); }

extern "C" void pc_log_line(const char* fmt, ...) __attribute__((weak));
extern "C" void hdnet_set_passcode(const char* code); /* hdnet_auth.cpp (vendored) */

extern "C" void mp5net_log(const char* fmt, ...) {
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (pc_log_line) pc_log_line("%s", line);
    else fprintf(stderr, "%s\n", line);
}

namespace {

/* ---- SHA-256 (public domain style, small) -------------------------------------------------------------------------------- */
struct Sha256 {
    uint32_t h[8];
    uint64_t len;
    uint8_t buf[64];
    int n;
    static uint32_t ror(uint32_t x, int r) { return (x >> r) | (x << (32 - r)); }
    void init() {
        static const uint32_t iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
        memcpy(h, iv, sizeof h);
        len = 0;
        n = 0;
    }
    void block(const uint8_t* p) {
        static const uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
            0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
            0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
            0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
            0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
            0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
        for (int i = 16; i < 64; i++) {
            uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; i++) {
            uint32_t S1 = ror(e, 6) ^ ror(e, 11) ^ ror(e, 25), ch = (e & f) ^ (~e & g), t1 = hh + S1 + ch + k[i] + w[i];
            uint32_t S0 = ror(a, 2) ^ ror(a, 13) ^ ror(a, 22), mj = (a & b) ^ (a & c) ^ (b & c), t2 = S0 + mj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    void update(const void* data, size_t l) {
        const uint8_t* p = (const uint8_t*)data;
        len += l;
        while (l) {
            size_t t = 64 - (size_t)n;
            if (t > l) t = l;
            memcpy(buf + n, p, t);
            n += (int)t; p += t; l -= t;
            if (n == 64) { block(buf); n = 0; }
        }
    }
    void final(uint8_t out[32]) {
        uint64_t bits = len * 8;
        uint8_t pad = 0x80;
        update(&pad, 1);
        pad = 0;
        while (n != 56) update(&pad, 1);
        uint8_t lb[8];
        for (int i = 0; i < 8; i++) lb[i] = (uint8_t)(bits >> (56 - 8 * i));
        update(lb, 8);
        for (int i = 0; i < 8; i++) { out[i * 4] = (uint8_t)(h[i] >> 24); out[i * 4 + 1] = (uint8_t)(h[i] >> 16); out[i * 4 + 2] = (uint8_t)(h[i] >> 8); out[i * 4 + 3] = (uint8_t)h[i]; }
    }
};

struct Peer;
void reset_peer(Peer* p);
void lobby_host_lost(int gone, int reason);
void lost_before_begin(int slot);
void resend_start_to_lobby_peers();
void send_start_all();
double fabs_d(double v) { return v < 0 ? -v : v; }

enum { RING = 1024, MAXP = MP5NET_MAX_CONSOLES, SEATS = MP5NET_MAX_SEATS };
enum { DELAY_MAX = 12 }; /* frames: 200 ms.  With less, a link of 150 ms each way could not run at full speed (8 frames: 49 fps) */
enum { CKN = 64, LEADN = 48, HDR = 28, MAXPKT = 1400, WINDOW = 64, PADSZ = 8 };
enum PktType : uint8_t { P_INPUT = 1, P_REL = 2, P_FWD = 3, P_FWDREQ = 4, P_JOIN = 5, P_PING = 6, P_BEACON = 7, P_REJECT = 8, P_DROPPED = 9,
                         P_REJOINREQ = 10, P_REJOINACK = 11 /* M5-4 rejoin */, P_RS = 12 /* the turn boundary: a console's whole state */ };
enum RelType : uint8_t { R_ACK = 0, R_WELCOME = 1, R_ROSTER = 2, R_START = 3, R_BEGIN = 4, R_BYE = 5, R_BLOCK = 6, R_KICK = 8,
                         R_DROP_QUERY = 9, R_DROP_HAVE = 10, R_DROP = 11,
                         R_RS_REQ = 12 /* "we differ": frame and digest of the sender */, R_APP = 0x10, R_APP_END = 0xF0 };
/* an order in the acting host's input stream, one byte a frame; + console slot */
enum Ctl : uint8_t { CTL_NONE = 0, CTL_REJOIN = 1, CTL_CANCEL = 5, CTL_HEAL = 9 };
enum { RELQ = 32, RELMAX = 200, BLOCKCHUNK = 188 };
enum RejectSub : uint8_t { SUB_PROTO = 0, SUB_BUILD = 1, SUB_DISC = 2 };
const double kFrameMs = 1000.0 / 60.0;
const uint32_t kBeaconMagic = MP5NET_BEACON_MAGIC;

struct RelMsg {
    uint16_t seq;
    uint8_t type, len;
    uint8_t data[RELMAX];
    uint64_t sent_at;
    int sends;
};

struct Peer {
    bool present = false, gone = false, reconnecting = false, joined = false;
    bool leaving = false;   /* said Leave: the drop is started at once */
    bool finished = false;  /* clean end (mp5net_finish) */
    bool frozen = false;    /* a drop is being agreed: its frames above `cap` are kept, but not played */
    int32_t cap = -1;
    uint64_t frozen_at = 0;
    bool dropped = false;   /* agreed drop */
    int32_t drop_frame = -1;
    int begin_round = -1;
    int nseats = 1;
    int first_seat = -1;
    char name[MP5NET_NAME_MAX] = {};
    HdnetAddr addr = {0, 0};
    uint64_t ident = 0;     /* who it is on an encrypted link (HdTx::last_ident); 0 = the transport cannot tell, or not heard yet */
    /* inbound input stream of this console */
    int32_t have = -1;      /* newest contiguous frame stored */
    int32_t acked = -1;     /* newest frame of MY stream this peer acknowledged */
    Mp5Pad ring[RING][SEATS];
    uint8_t ctl[RING];      /* its orders, one a frame (only the acting host's count) */
    uint8_t last_epoch = 0; /* the epoch in its last packet */
    uint64_t last_input = 0; /* when its last input packet came, with or without a new frame */
    /* link */
    uint64_t last_rx = 0, last_tx = 0, last_ping = 0, join_sent = 0, last_dropnote = 0, last_fwdreq = 0, last_fwd = 0;
    uint32_t last_rx_ts = 0;
    uint64_t last_rx_ts_at = 0;
    uint16_t pseq_tx = 0;
    int32_t pseq_rx = -1;
    uint32_t pk_total = 0, pk_lost = 0;
    int loss_permille = 0;
    double rtt = -1, jit = 0;
    double rtt_low = -1;            /* the quickest round trip lately (rises slowly): what the way itself takes; the rest is waiting */
    uint32_t echo_ts = 0; uint64_t echo_at = 0; bool echo_sent = true;   /* the packet to report back: the latest one since the last report, see note_link */
    int rtt_odd = 0;        /* how often samples were far above the average lately */
    /* reliable channel */
    RelMsg q[RELQ];
    int qn = 0;
    uint16_t tx_seq = 1, rx_expect = 1;
    bool ack_dirty = false;
    /* digests of the peer's reports */
    uint32_t ck[CKN];
    int32_t ckf[CKN];
    /* time sync */
    double lead[LEADN];
    int lead_n = 0, lead_i = 0;
    int32_t tx_hi = -1;
    int32_t rframe = -1;    /* the newest frame number the peer said it is simulating (resync ghost feed) */
    /* rejoin (M5-4), survivor side */
    bool rejoin = false;    /* ordered by the acting host, at the same frame on every console: this dropped console takes part in the next boundary */
    uint64_t ask_at = 0;    /* its last request */
    uint64_t rj_ack_at = 0;
    uint64_t rj_block = 0;  /* acting host: no new order before this time (it asked, but did not come) */
    int rj_missed = 0;
    int32_t ord_frame = -1; /* acting host: the frame that carries the last order about it */
    uint8_t diff = 0;       /* consoles whose digest differed from this one's in this epoch */
};

struct Query {
    bool active = false;
    uint8_t mask = 0;
    uint32_t nonce = 0;
    uint64_t started = 0;
    bool replied[MAXP] = {};
    int32_t have[MAXP][MAXP];   /* [responder][target] */
    uint64_t fetch = 0, asked = 0; /* everybody answered: since when this console fetches frames that only another one says it has */
};

uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | p[1] << 8); }
void wr32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
void wr16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

void pad_put(uint8_t* p, const Mp5Pad& d) {
    wr16(p, d.button);
    p[2] = (uint8_t)d.sx; p[3] = (uint8_t)d.sy; p[4] = (uint8_t)d.cx; p[5] = (uint8_t)d.cy;
    p[6] = d.lt; p[7] = d.rt;
}
void pad_get(const uint8_t* p, Mp5Pad* d) {
    d->button = rd16(p);
    d->sx = (int8_t)p[2]; d->sy = (int8_t)p[3]; d->cx = (int8_t)p[4]; d->cy = (int8_t)p[5];
    d->lt = p[6]; d->rt = p[7];
}

/* A name from anywhere (H1): only the characters the game's font can write; the window text codes and everything else become '?'.  dst gets MP5NET_NAME_MAX bytes. */
void clean_name(char* dst, const char* src) {
    int n = 0;
    for (; n < MP5NET_NAME_MAX - 1 && src[n]; n++) { const unsigned char c = (unsigned char)src[n]; dst[n] = c >= 0x20 && c <= 0x7E ? (char)c : '?'; }
    memset(dst + n, 0, (size_t)(MP5NET_NAME_MAX - n));
    bool blank = true;
    for (int i = 0; i < n; i++) if (dst[i] != ' ') blank = false;
    if (blank) { memset(dst, 0, MP5NET_NAME_MAX); snprintf(dst, MP5NET_NAME_MAX, "Player"); }
}

bool seq_after(uint16_t a, uint16_t b) { return (int16_t)(a - b) > 0; }

/* the turn boundary (M5-2, rewritten after docs/REVIEW-NET-1223.md) */
enum { RS_BLOB_MAX = 1200 };   /* the whole state goes into one packet */
enum RsFlag : uint8_t { RS_READY = 1, RS_SKIP = 2, RS_REJOIN = 4, RS_PROM = 8, RS_ACK = 16, RS_LEAD = 32, RS_PROP = 64, RS_DONE = 128 };
/* the decision of a boundary.  Its number is the new epoch; the low two bits are the slot of the console that made it, so no two consoles can make the same one. */
struct RsDecision {
    bool valid = false;
    uint8_t num = 0, drop = 0, back = 0;   /* drop: who is out from frame 0 on; back: who rejoins */
    uint32_t seed = 0;
    int len = 0;
    uint8_t data[RS_BLOB_MAX];
};
struct RsPeer {                /* the last P_RS of a console */
    uint64_t at = 0, ready_since = 0;
    uint8_t flags = 0, prom = 0, ack = 0, lead = 0, heard = 0;
    RsDecision d;              /* with RS_PROP / RS_DONE the decision, else only d.data: the board data of its own turn */
};
struct Resync {
    bool enabled = false;      /* the game has a turn boundary: a mismatch is repaired there, a dropped console may come back there */
    bool heal = false;         /* ordered: repair at the next boundary */
    bool heal_sent = false;    /* acting host: the order is on its way */
    bool waiting = false;      /* inside the boundary */
    bool skip = false;         /* this console left its own turn (or it is on the wrong side): its data does not count */
    uint8_t epoch = 0;         /* in every packet header (byte 13): frames and orders of another epoch mean nothing here */
    int count = 0, fails = 0;  /* fails: attempts of the current boundary that came to nothing */
    uint8_t last_skip = 0;
    uint64_t since = 0, all_at = 0, lead_at = 0, prop_at = 0, sent_at = 0;
    bool kick = false;
    uint8_t out = 0;           /* leader: consoles that do not follow; the next decision drops them */
    uint8_t late = 0;          /* leader: rejoiners that did not come in time */
    uint8_t top = 0;           /* highest number seen */
    uint8_t climb[MP5NET_MAX_CONSOLES] = {}; /* how far each console alone has pushed it up in this epoch */
    bool prom_ok = false; uint8_t prom = 0; int prom_to = -1;
    uint8_t promised[32] = {}; /* every number this console promised to follow in this wait, a bit each */
    bool lead_ok = false; uint8_t lead = 0; bool proposed = false;
    RsDecision mine;           /* data only */
    RsDecision ack;            /* the decision this console holds and confirmed */
    RsDecision done;           /* the last one it carried out, for consoles that did not hear of it */
    uint8_t done_from = 0;     /* the epoch it was made in */
    RsPeer p[MP5NET_MAX_CONSOLES];
};

/* rejoin, rejoiner side */
struct Rejoin {
    uint32_t nonce = 0;
    uint64_t t0 = 0, last_req = 0, last_any = 0;
    uint8_t refused = 0;     /* consoles that said the party is over */
    bool acked = false;
    uint8_t last_mask = 0;   /* who rejoined at the last boundary (all consoles) */
};

struct Engine {
    bool up = false;
    Resync rs;
    Rejoin rj;
    Mp5netConfig cfg;
    Mp5netCallbacks cb;
    char my_name[MP5NET_NAME_MAX];
    HdTx* tx = NULL;
    uint16_t port = 0;
    Mp5netState state = MP5NET_IDLE;
    int end_reason = 0;
    uint32_t session = 0;
    uint32_t seed = 0;
    uint64_t epoch = 0;
    uint8_t round = 0;
    bool host = false;          /* lobby authority (created the room, or took over when the host dropped before the party began); in lockstep the acting host is computed */
    uint64_t start_resend_until = 0, start_resend_at = 0; /* a host that took over after START re-sends it for a while to guests that missed it */
    int hslot = 0;              /* console slot of the lobby host (0 until a host change) */
    int me = -1;
    int nconsoles = 0;
    int max_consoles = 2;
    int my_seats = 1;
    int drop_ms = 20000;
    Peer pl[MAXP];
    int seat_console[SEATS];
    int acting_prev = -1;
    int32_t frame = -1;
    int32_t written = -1;
    int delay = 3, delay_want = 3;
    int32_t delay_stable = 0;
    uint64_t begin_us = 0;
    uint32_t my_ck[CKN];
    int32_t my_ckf[CKN];
    int32_t last_ck_frame = -1;
    uint32_t last_ck = 0;
    int desync_frame = -1;
    Mp5netStats st;
    uint64_t last_stall_end = 0, stall_cb_at = 0;
    int stalled_ms_cur = 0;
    bool in_stall_cb = false;
    /* session block */
    uint8_t block[MP5NET_BLOCK_MAX];
    int block_len = 0, block_got = 0;
    uint8_t block_sha[32];
    bool block_ok = false;
    /* app messages */
    struct App { uint8_t type; uint8_t len; uint8_t from; uint8_t data[RELMAX]; }; /* from = console slot of the peer the packet came from (never from the payload) */
    App app[16];
    int app_n = 0;
    uint64_t rx_ident = 0;  /* of the datagram in hand */
    /* lan */
    bool lan_on = false;
    struct Lan { bool used; Mp5netLanEntry e; uint64_t at; };
    Lan lan[8];
    uint64_t last_beacon = 0;
    uint64_t last_pump = 0; /* when the socket was last read */
    bool pump_late = false; /* the game was busy (loading) before this read: the datagrams waited here, their round trip says nothing about the link */
    /* join */
    HdnetAddr host_addr = {0, 0};
    uint64_t join_started = 0;
    int want_slot = -1;
    char end_text[240];
    uint8_t buf[2048];
    int32_t delay_hist[8]; int delay_hist_n = 0;
    int wait_for = -1;      /* the console a wait is for (mp5net_waiting_for) */
    uint8_t stuck = 0;      /* consoles that talk but keep everybody waiting (N10): dropped like silent ones */
    int (*check)(const void*, int) = NULL; /* the game's check of board data from another console: 0 = usable */
    Query q;
    uint32_t query_nonce = 0;
    struct DropAsk { uint8_t mask = 0, ok_mask = 0; uint32_t nonce = 0; uint64_t until = 0, ok_at = 0; };
    DropAsk dq[MAXP];           /* a question that this console cannot answer yet (until != 0); ok_mask: the last one it answered */
    uint64_t lone_at = 0;               /* when the last other console was dropped and this one went on alone (0: never) */
    uint64_t dropped_said[MAXP] = {};   /* when each console last said that this one was dropped */
    uint8_t said_away[MAXP] = {};       /* ... and how sure it is that it was not away itself (its `away`) */
    /* Who was away, when parts of a party meet again?  0: this console heard somebody all the time.  1: it heard nobody for as long as a drop takes, so it may be the
     * one.  2: it stood still itself for that long (no engine call), so it was.  Until everybody has been together again for a while. */
    uint8_t away = 0;
    uint32_t away_drops = 0;            /* E.st.drops when that began: somebody dropped since then may have a party of its own */
    uint64_t away_at = 0, last_service = 0;
    int32_t drop_log[MAXP];     /* frames of agreed drops, for the report */
#ifdef MP5NET_TESTHOOKS
    int deaf_slot = -1; int32_t deaf_from = 0; /* test only: MP5NET_TEST_DEAF="slot:frame" ignores that console's direct inputs from that frame on */
#endif
};

Engine E;

uint64_t now_us() { return hdnet_now_us(); }
bool is_console(int slot) { return slot >= 0 && slot < MAXP; }
bool lockstep_on() { return E.state == MP5NET_RUNNING || E.state == MP5NET_RECONNECTING; }

void event(int ev, int arg) { if (E.cb.on_event) E.cb.on_event(ev, arg, E.cb.ud); }
void set_state(Mp5netState s) {
    if (E.state == s) return;
    E.state = s;
    event(MP5NET_EV_STATE, (int)s);
}

void send_bye_burst(uint8_t reason);

void set_end_text(int r) {
    const char* t = "";
    switch (r) {
    case MP5NET_END_LEFT: t = "The other players left the game."; break;
    case MP5NET_END_TIMEOUT: t = "The connection to the other players was lost."; break;
    case MP5NET_END_DESYNC: t = "The game went out of sync, so the party was ended."; break;
    case MP5NET_END_INCOMPATIBLE: return; /* set by the caller (names both versions) */
    case MP5NET_END_BLOCK: t = "The party settings from the host did not arrive intact."; break;
    case MP5NET_END_FULL: t = "That room is full."; break;
    case MP5NET_END_CANCELLED: t = "You left the game."; break;
    case MP5NET_END_DROPPED: t = "Connection lost."; break;
    case MP5NET_END_FINISHED: t = "The party is over."; break;
    case MP5NET_END_HOSTLEFT: t = "The host left the room."; break;
    case MP5NET_END_KICKED: t = "The host removed you from the room."; break;
    case MP5NET_END_SLEEP: t = "The console went to sleep, so the game was ended. Start or join a new room to play again."; break;
    case MP5NET_END_UNREACHABLE: t = "The party can't be reached right now."; break;
    case MP5NET_END_REJOIN_REFUSED: t = "The party has already ended, so you can't rejoin it."; break;
    default: break;
    }
    snprintf(E.end_text, sizeof E.end_text, "%s", t);
}

void end_session(int reason, bool notify_peers = false) {
    if (E.state == MP5NET_ENDED) return;
    if (notify_peers) send_bye_burst((uint8_t)reason);
    E.end_reason = reason;
    set_end_text(reason);
    mp5net_log("mp5net: session ended (%d) %s", reason, E.end_text);
    set_state(MP5NET_ENDED);
}

/* ---- packet building ---------------------------------------------------------------------------------------------------- */
int put_hdr(uint8_t* b, uint8_t type, Peer* to) {
    b[0] = 'M'; b[1] = 'H'; b[2] = MP5NET_PROTO; b[3] = type;
    wr32(b + 4, E.session);
    wr32(b + 8, E.cfg.fingerprint);
    b[12] = (uint8_t)(E.me < 0 ? 0xFF : E.me);
    b[13] = E.rs.epoch;
    wr16(b + 14, to ? (uint16_t)(to->rx_expect - 1) : 0);
    wr16(b + 16, to ? to->pseq_tx++ : 0);
    uint64_t now = now_us();
    wr32(b + 18, (uint32_t)now);
    wr32(b + 22, to ? to->echo_ts : 0);
    uint32_t hold = 0;
    if (to && to->echo_at) hold = (uint32_t)((now - to->echo_at) / 100);
    if (to) to->echo_sent = true;
    wr16(b + 26, hold > 0xFFFF ? 0xFFFF : (uint16_t)hold);
    return HDR;
}

void tx_to(Peer* p, const uint8_t* b, int n) {
    if (!E.tx || !p) return;
    E.tx->send_as(p->addr, p->ident, b, (size_t)n);
    p->last_tx = now_us();
    E.st.bytes_tx += (uint64_t)n;
    E.st.packets_tx++;
    p->ack_dirty = false;
}

void send_simple(Peer* p, PktType t, const uint8_t* body = NULL, int blen = 0) {
    uint8_t b[HDR + 64];
    int n = put_hdr(b, t, p);
    if (blen > 0 && blen <= 64) { memcpy(b + n, body, (size_t)blen); n += blen; }
    tx_to(p, b, n);
}

/* ---- reliable channel --------------------------------------------------------------------------------------------------- */
bool rel_send(Peer* p, uint8_t type, const void* data, int len) {
    if (!p || !p->present || len < 0 || len > RELMAX || p->qn >= RELQ) return false;
    RelMsg& m = p->q[p->qn++];
    m.seq = p->tx_seq++;
    m.type = type;
    m.len = (uint8_t)len;
    if (len) memcpy(m.data, data, (size_t)len);
    m.sent_at = 0;
    m.sends = 0;
    return true;
}

void rel_flush(Peer* p, uint64_t now) {
    double rto = p->rtt > 0 ? p->rtt * 1.6 + 20 : 120;
    if (rto < 60) rto = 60;
    if (rto > 600) rto = 600;
    int sent = 0;
    for (int i = 0; i < p->qn && sent < 4; i++) {
        RelMsg& m = p->q[i];
        if (m.sends == 0 || now - m.sent_at > (uint64_t)(rto * 1000)) {
            uint8_t b[HDR + 4 + RELMAX];
            int n = put_hdr(b, P_REL, p);
            wr16(b + n, m.seq); b[n + 2] = m.type; b[n + 3] = m.len;
            memcpy(b + n + 4, m.data, m.len);
            tx_to(p, b, n + 4 + m.len);
            m.sent_at = now;
            m.sends++;
            sent++;
        }
    }
}

void rel_acked(Peer* p, uint16_t ack) {
    if (seq_after(ack, (uint16_t)(p->tx_seq - 1))) return; /* of a number never sent since the last reset: the other side has not reset its channel yet (rejoin) */
    int w = 0;
    for (int i = 0; i < p->qn; i++)
        if (seq_after(p->q[i].seq, ack)) p->q[w++] = p->q[i];
    p->qn = w;
}

/* to every present console but this one that is not dropped/finished/in `skip` */
void rel_all(uint8_t type, const void* data, int len, uint8_t skip = 0) {
    for (int i = 0; i < MAXP; i++) {
        Peer& p = E.pl[i];
        if (i == E.me || !p.present || p.dropped || p.finished || (skip >> i & 1)) continue;
        rel_send(&p, type, data, len);
    }
}

void send_bye_burst(uint8_t reason) {
    if (!E.up || !E.tx || E.state == MP5NET_IDLE || E.state == MP5NET_ENDED || E.state == MP5NET_JOINING || E.state == MP5NET_REJOINING) return;
    uint8_t b[1] = {reason};
    rel_all(R_BYE, b, 1);
    for (int r = 0; r < 3; r++) {
        uint64_t now = now_us();
        for (int i = 0; i < MAXP; i++) if (i != E.me && E.pl[i].present && !E.pl[i].dropped) {
            if (E.pl[i].qn > 0) E.pl[i].q[E.pl[i].qn - 1].sent_at = 0;
            rel_flush(&E.pl[i], now);
        }
        E.tx->service();
        if (r < 2) hdnet_sleep_us(2000);
    }
}

/* ---- roster / seats --------------------------------------------------------------------------------------------------- */
enum { ROSTER_ENTRY = 1 + MP5NET_NAME_MAX + 4 + 2 + 1 + 8, ROSTER_LEN = 1 + MAXP * ROSTER_ENTRY };

int roster_put(uint8_t* o) {
    int n = 0;
    o[n++] = (uint8_t)E.nconsoles;
    for (int i = 0; i < MAXP; i++) {
        o[n++] = E.pl[i].present ? 1 : 0;
        memcpy(o + n, E.pl[i].name, MP5NET_NAME_MAX); n += MP5NET_NAME_MAX;
        wr32(o + n, E.pl[i].addr.ip); n += 4;
        wr16(o + n, E.pl[i].addr.port); n += 2;
        o[n++] = (uint8_t)E.pl[i].nseats;
        const uint64_t id = i == E.me ? 0 : E.pl[i].ident;   /* so that the guests know each other's keys before they hear each other */
        wr32(o + n, (uint32_t)id); wr32(o + n + 4, (uint32_t)(id >> 32)); n += 8;
    }
    return n;
}

void compute_seats() {
    int s = 0;
    for (int k = 0; k < SEATS; k++) E.seat_console[k] = -1;
    for (int i = 0; i < MAXP; i++) {
        E.pl[i].first_seat = -1;
        if (!E.pl[i].present) continue;
        E.pl[i].first_seat = s;
        for (int k = 0; k < E.pl[i].nseats && s < SEATS; k++) E.seat_console[s++] = i;
    }
}

/* false: a roster no host can have (more seats than the game has); nothing of it is taken */
bool roster_get(const uint8_t* o, int len) {
    if (len < ROSTER_LEN) return true;
    int n = 1;
    int seats = 0;
    for (int i = 0; i < MAXP; i++) {
        const uint8_t* e = o + 1 + i * ROSTER_ENTRY;
        const int ns = e[1 + MP5NET_NAME_MAX + 4 + 2];
        if (e[0]) seats += ns < 1 || ns > SEATS ? 1 : ns;
    }
    if (seats > SEATS) { mp5net_log("mp5net: a roster with %d seats is refused", seats); return false; }
    for (int i = 0; i < MAXP; i++) {
        bool pr = o[n++] != 0;
        char name[MP5NET_NAME_MAX];
        clean_name(name, (const char*)o + n); n += MP5NET_NAME_MAX;
        uint32_t ip = rd32(o + n); n += 4;
        uint16_t port = rd16(o + n); n += 2;
        int ns = o[n++];
        const uint64_t id = (uint64_t)rd32(o + n) | (uint64_t)rd32(o + n + 4) << 32; n += 8;
        if (ns < 1 || ns > SEATS) ns = 1;
        Peer& p = E.pl[i];
        if (i == E.me) { p.present = pr; continue; }
        if (!pr) { p.present = false; continue; }
        if (!p.present) {
            if (i != 0) reset_peer(&p); /* somebody else (or the same player again) in this place: the reliable channel starts at 1 on both sides */
            p.present = true;
            p.last_rx = now_us();
            if (i != 0) { p.addr.ip = ip; p.addr.port = port; } /* the host's own address is the one we reached */
            p.have = -1; p.acked = -1;
            event(MP5NET_EV_PEER_JOINED, i);
        }
        p.nseats = ns;
        if (id) p.ident = id;
        memcpy(p.name, name, MP5NET_NAME_MAX);
        if (i != 0 && p.addr.ip == 0) { p.addr.ip = ip; p.addr.port = port; }
    }
    int count = 0;
    for (int i = 0; i < MAXP; i++) if (E.pl[i].present) count++;
    E.nconsoles = count;
    return true;
}

void broadcast_roster() {
    uint8_t o[RELMAX];
    int n = roster_put(o);
    for (int i = 1; i < MAXP; i++)
        if (E.pl[i].present) rel_send(&E.pl[i], R_ROSTER, o, n);
}

int seats_used() {
    int n = 0;
    for (int i = 0; i < MAXP; i++) if (E.pl[i].present) n += E.pl[i].nseats;
    return n;
}

void query_reset() {
    E.q = Query();
    for (int i = 0; i < MAXP; i++) { E.dq[i] = Engine::DropAsk(); E.dropped_said[i] = 0; E.said_away[i] = 0; }
    E.lone_at = 0; E.stuck = 0; E.away = 0; E.last_service = 0;
}

void stream_reset() {
    for (int i = 0; i < MAXP; i++) {
        Peer& p = E.pl[i];
        p.have = -1; p.acked = -1; p.gone = false; p.leaving = false; p.finished = false; p.frozen = false; p.dropped = false; p.drop_frame = -1; p.diff = 0; p.rejoin = false; p.ord_frame = -1;
        memset(p.ctl, 0, sizeof p.ctl);
        p.lead_n = p.lead_i = 0; p.tx_hi = -1;
        for (int k = 0; k < CKN; k++) p.ckf[k] = -1;
        E.drop_log[i] = -1;
    }
    for (int k = 0; k < CKN; k++) E.my_ckf[k] = -1;
    E.frame = -1; E.written = -1;
    E.last_ck_frame = -1;
    E.desync_frame = -1;
    query_reset();
    E.acting_prev = -1;
}

/* ---- delay ---------------------------------------------------------------------------------------------------------------- */
double worst_rtt() {
    double w = -1;
    for (int i = 0; i < MAXP; i++)
        if (i != E.me && E.pl[i].present && !E.pl[i].dropped && E.pl[i].rtt > w) w = E.pl[i].rtt;
    return w;
}
double worst_jit() {
    double w = 0;
    for (int i = 0; i < MAXP; i++)
        if (i != E.me && E.pl[i].present && !E.pl[i].dropped && E.pl[i].jit > w) w = E.pl[i].jit;
    return w;
}
int worst_loss() {
    int w = 0;
    for (int i = 0; i < MAXP; i++)
        if (i != E.me && E.pl[i].present && E.pl[i].loss_permille > w) w = E.pl[i].loss_permille;
    return w;
}

double worst_low() {   /* half of the quickest round trip, of the console with the longest one */
    double w = 0, r = -1;
    for (int i = 0; i < MAXP; i++)
        if (i != E.me && E.pl[i].present && !E.pl[i].dropped && E.pl[i].rtt > r) { r = E.pl[i].rtt; w = E.pl[i].rtt_low; }
    return w < 0 ? 0 : w > r ? r : w;
}
int auto_delay() {
    double rtt = worst_rtt();
    if (rtt < 0) return 3;
    /* only the way itself is the same in both directions; the waiting may all be in ours */
    double need = rtt - worst_low() / 2.0 + 2.0 * worst_jit() + 4.0 + (worst_loss() > 30 ? 8.0 : 0.0);
    int d = (int)(need / kFrameMs + 0.999);
    if (d < 2) d = 2; /* floor 2 on Same Wi-Fi / Nearby (design section 7) */
    if (d > DELAY_MAX) d = DELAY_MAX;
    return d;
}

int setting_to_delay(int s) { return s <= 0 ? 0 : (s > 16 ? 16 : s); }

/* ---- stats / quality ------------------------------------------------------------------------------------------------------ */
double lead_avg(Peer* p) {
    if (p->lead_n < 8) return 0;
    double a[LEADN];
    int n = p->lead_n;
    for (int i = 0; i < n; i++) a[i] = p->lead[i];
    for (int i = 1; i < n; i++) { double v = a[i]; int j = i - 1; while (j >= 0 && a[j] > v) { a[j + 1] = a[j]; j--; } a[j + 1] = v; }
    int lo = n / 3, hi = n - n / 3;
    double s = 0;
    for (int i = lo; i < hi; i++) s += a[i];
    return s / (hi - lo);
}

double lead_max() {
    double m = -99;
    bool any = false;
    for (int i = 0; i < MAXP; i++) {
        if (i == E.me || !E.pl[i].present || E.pl[i].dropped) continue;
        double v = lead_avg(&E.pl[i]);
        if (!any || v > m) m = v;
        any = true;
    }
    return any ? m : 0;
}

/* ---- acting host / eligibility -------------------------------------------------------------------------------------------- */
bool alive(int i) { return E.pl[i].present && !E.pl[i].dropped && !E.pl[i].finished; }

int acting_host() {
    for (int i = 0; i < MAXP; i++)
        if (!(i == E.me && E.state == MP5NET_REJOINING) && E.pl[i].present && !E.pl[i].dropped && !E.pl[i].leaving && !E.pl[i].gone) return i;
    return -1;
}

bool silent(int i, uint64_t now, uint64_t us = 1500000ull) { return E.pl[i].last_rx && now > E.pl[i].last_rx && now - E.pl[i].last_rx >= us; }

/* is `s` allowed to run a drop agreement for `mask`? (nobody lower is alive and outside the mask) */
bool valid_initiator(int s, uint8_t mask) {
    if (s < 0 || s >= MAXP || (mask >> s & 1)) return false;
    for (int j = 0; j < s; j++)
        if (alive(j) && !(mask >> j & 1)) return false;
    return true;
}

bool others_alive() {
    for (int i = 0; i < MAXP; i++) if (i != E.me && alive(i)) return true;
    return false;
}
/* a console that was dropped because it went silent can ask to come back; one that said Leave cannot */
bool lone_may_return() {
    if (!E.rs.enabled) return false;
    for (int i = 0; i < MAXP; i++) if (i != E.me && E.pl[i].present && E.pl[i].dropped && !E.pl[i].leaving && !E.pl[i].gone) return true;
    return false;
}
bool lone() { return lockstep_on() && !others_alive(); }

void note_acting_host() {
    int a = acting_host();
    if (a != E.acting_prev) {
        int old = E.acting_prev;
        E.acting_prev = a;
        if (old >= 0 && a >= 0) {
            mp5net_log("mp5net: acting host is now console %d", a);
            event(MP5NET_EV_HOST_CHANGED, a);
        }
    }
}

/* ---- inbound ------------------------------------------------------------------------------------------------------------- */
Peer* peer_by_addr(const HdnetAddr& a) {
    for (int i = 0; i < MAXP; i++)
        if (E.pl[i].present && i != E.me && E.pl[i].addr.ip == a.ip && E.pl[i].addr.port == a.port) return &E.pl[i];
    return NULL;
}

void note_link(Peer* p, const uint8_t* b, uint64_t now) {
    p->last_rx = now;
    uint32_t ts = rd32(b + 18);
    /* Wi-Fi that saves power holds packets back and hands over a tenth of a second of them at once (24 Dec, a real Vita: 70 % speed at a delay of 2).  The
     * newest of such a bunch is always quick; reported back is therefore the one that took longest since the last report.  Not when this console was busy itself. */
    if (p->echo_sent || E.pump_late || (int32_t)(((uint32_t)now - ts) - ((uint32_t)p->echo_at - p->echo_ts)) > 0) { p->echo_ts = ts; p->echo_at = now; p->echo_sent = false; }
    p->last_rx_ts = ts;
    p->last_rx_ts_at = now;
    uint32_t echo = rd32(b + 22);
    uint16_t hold = rd16(b + 26);
    if (echo) {
        uint32_t el = (uint32_t)now - echo;
        double rtt = (double)el / 1000.0 - (double)hold / 10.0;
        if (rtt >= 0 && rtt < 5000) p->rtt_low = p->rtt_low < 0 || rtt < p->rtt_low ? rtt : p->rtt_low + (rtt - p->rtt_low) * 0.002;
        if (rtt >= 0 && rtt < 5000 && !(E.pump_late && p->rtt >= 0)) {
            /* The other console loads too, and its busy time cannot be seen from here: a sample far above the average counts only when they keep coming (more
             * than one in five).  One loading pause used to put the input delay at its limit for half a minute. */
            const bool odd = p->rtt >= 0 && rtt > p->rtt * 1.5 + 30.0;
            p->rtt_odd += odd ? 4 : p->rtt_odd > 0 ? -1 : 0;
            if (p->rtt_odd > 40) p->rtt_odd = 40;
            if (p->rtt < 0) { p->rtt = rtt; p->jit = 0; }
            else if (odd && p->rtt_odd <= 20) {}
            else {
                double d = rtt - p->rtt;
                p->jit += (fabs_d(d) - p->jit) * 0.125;
                p->rtt += d * 0.125;
            }
        }
    }
    uint16_t ps = rd16(b + 16);
    if (p->pseq_rx >= 0) {
        int16_t gap = (int16_t)(ps - (uint16_t)p->pseq_rx);
        if (gap > 1) p->pk_lost += (uint32_t)(gap - 1);
        if (gap > 0) { p->pk_total += (uint32_t)gap; p->pseq_rx = ps; }
    } else {
        p->pseq_rx = ps;
        p->pk_total = 1;
    }
    if (p->pk_total >= 240) {
        p->loss_permille = (int)(p->pk_lost * 1000 / p->pk_total);
        p->pk_total = p->pk_lost = 0;
    }
}

/* The consoles that are right after a mismatch: the side with more than half of the consoles, without one the acting host's side.  One console alone can so never make
 * three others leave their turn, and of two the host's game counts. */
uint8_t right_side() {
    int n = 0; uint8_t a = 0;
    for (int i = 0; i < MAXP; i++) if (alive(i)) { n++; a |= (uint8_t)(1u << i); }
    for (int i = 0; i < MAXP; i++) {
        if (!(a >> i & 1)) continue;
        const uint8_t g = (uint8_t)(a & ~E.pl[i].diff);
        if (__builtin_popcount(g) * 2 > n) return g;
    }
    const int h = acting_host();
    return h < 0 ? a : (uint8_t)(a & ~E.pl[h].diff);
}
bool on_right_side() { return right_side() >> E.me & 1; }

void do_desync(int32_t f) {
    if (E.desync_frame >= 0) return;
    E.desync_frame = f;
    E.st.desyncs++;
    mp5net_log("mp5net: DESYNC at frame %d", f);
    if (E.rs.enabled) {   /* the acting host orders the repair when it sees the difference: tell everybody what this console has */
        uint8_t m[8]; const int k = f & (CKN - 1);
        wr32(m, (uint32_t)f); wr32(m + 4, E.my_ckf[k] == f ? E.my_ck[k] : 0);
        if (E.my_ckf[k] == f) rel_all(R_RS_REQ, m, 8);
        mp5net_log("mp5net: out of sync at frame %d: repaired at the next turn boundary", f);
    }
    event(MP5NET_EV_DESYNC, f);
}

void differ(int a, int b, int32_t f, uint32_t ca, uint32_t cb) {
    if (E.pl[a].diff >> b & 1) return;
    E.pl[a].diff |= (uint8_t)(1u << b); E.pl[b].diff |= (uint8_t)(1u << a);
    mp5net_log("mp5net: digest mismatch at frame %d: console %d %08x, console %d %08x", f, a, ca, b, cb);
    if (a == E.me || b == E.me) do_desync(f);
}

/* the digest of console `slot` for frame f, against everybody's */
void ck_compare(int slot, int32_t f, uint32_t ck) {
    if (!lockstep_on() || E.pl[slot].dropped) return;
    const int idx = f & (CKN - 1);
    if (slot != E.me) { E.pl[slot].ckf[idx] = f; E.pl[slot].ck[idx] = ck; }
    for (int j = 0; j < MAXP; j++) {
        if (j == slot || !alive(j)) continue;
        const int32_t jf = j == E.me ? E.my_ckf[idx] : E.pl[j].ckf[idx];
        const uint32_t jc = j == E.me ? E.my_ck[idx] : E.pl[j].ck[idx];
        if (jf == f && jc != ck) differ(slot, j, f, ck, jc);
    }
}

/* store `count` frames of console p starting at `first`, pads packed nseats per frame; returns frames taken */
int store_frames(Peer* p, int32_t first, int count, const uint8_t* pads, const uint8_t* ctl, int32_t upto) {
    int taken = 0;
    for (int i = 0; i < count; i++) {
        int64_t f = (int64_t)first + i;
        if (f <= p->have) continue;
        if (f != (int64_t)p->have + 1) break;
        if (upto >= 0 && f > upto) break;
        if (E.frame >= 0 && f > (int64_t)E.frame + RING - 16) break;
        if (E.frame < 0 && f > RING - 16) break;
        for (int s = 0; s < p->nseats; s++) pad_get(pads + (i * p->nseats + s) * PADSZ, &p->ring[f & (RING - 1)][s]);
        p->ctl[f & (RING - 1)] = ctl ? ctl[i] : 0;
        p->have = (int32_t)f;
        taken++;
    }
    return taken;
}

void on_input(Peer* p, int slot, const uint8_t* b, int n, uint64_t now) {
    const uint8_t* q = b + HDR;
    int left = n - HDR;
    if (left < 4 + 4 + 1 + 1 + 4 + 4 + 4) return;
    int32_t rframe = (int32_t)rd32(q); q += 4;
    int32_t first = (int32_t)rd32(q); q += 4;
    int count = *q++;
    int ns = *q++;
    left -= 10;
    if (ns != p->nseats || left < count * ns * PADSZ + 12) return;
    const uint8_t* pads = q;
    q += count * ns * PADSZ;
    int32_t ack = (int32_t)rd32(q); q += 4;
    int32_t ckf = (int32_t)rd32(q); q += 4;
    uint32_t ck = rd32(q); q += 4;
    left -= count * ns * PADSZ + 12;
    const uint8_t* ctl = left >= count ? q : NULL;   /* the orders come last */
    p->last_input = now;
    int32_t upto = -1;
#ifdef MP5NET_TESTHOOKS
    if (slot == E.deaf_slot) upto = E.deaf_from - 1;
#endif
    store_frames(p, first, count, pads, ctl, upto);
    {   /* L11: it is added to later.  (From the peer's last one on: while this console waits at a turn boundary the peer goes on for as long as its turn lasts.) */
        const int32_t from = E.rs.waiting && p->rframe > E.frame ? p->rframe : E.frame < 0 ? 0 : E.frame, top = from < 1 << 30 ? from + RING : 1 << 30;
        if (rframe > top) rframe = top;
    }
    if (rframe > p->rframe) p->rframe = rframe;
    if (ack > p->acked && ack <= E.written) p->acked = ack; /* M5-3: a peer can only acknowledge frames of mine that exist (INT_MAX made send_inputs_to overflow) */
    if (ckf >= 0) ck_compare(slot, ckf, ck);
    if (E.frame >= 0 && p->rtt >= 0) {
        double lead = ((double)E.frame - (double)rframe) - (p->rtt / 2.0) / kFrameMs; /* M5-3: in double (int E.frame - INT_MIN overflowed) */
        p->lead[p->lead_i] = lead;
        p->lead_i = (p->lead_i + 1) % LEADN;
        if (p->lead_n < LEADN) p->lead_n++;
    }
}

/* the newest frame of target x that anybody in the running agreement has; *who: the console that has it (this one first) */
int32_t query_newest(int x, int* who) {
    int32_t m = E.pl[x].have;
    if (who) *who = E.me;
    for (int r = 0; r < MAXP; r++) if (E.q.replied[r] && E.q.have[r][x] > m) { m = E.q.have[r][x]; if (who) *who = r; }
    return m;
}

/* P_FWD: [target u8][first i32][count u8][pads of target's seats...][its orders, count bytes] frames of console `target` forwarded by a survivor */
void on_fwd(const uint8_t* b, int n) {
    const uint8_t* q = b + HDR;
    int left = n - HDR;
    if (left < 6) return;
    int x = q[0];
    int32_t first = (int32_t)rd32(q + 1);
    int count = q[5];
    q += 6; left -= 6;
    if (!is_console(x) || x == E.me || !E.pl[x].present) return;
    Peer& t = E.pl[x];
    int32_t upto = t.drop_frame;
    if (!t.dropped) {   /* only for an agreed drop (F known), or while this console runs the agreement: frames up to what somebody says it has (query_fetch) */
        if (!E.q.active || !E.q.fetch || !(E.q.mask >> x & 1)) return;
        upto = query_newest(x, NULL);
    }
    if (left < count * t.nseats * PADSZ) return;
    left -= count * t.nseats * PADSZ;
    int taken = store_frames(&t, first, count, q, left >= count ? q + count * t.nseats * PADSZ : NULL, upto);
    if (taken > 0) mp5net_log("mp5net: %d forwarded frame(s) of console %d stored (now have %d of %d)", taken, x, t.have, upto);
}

/* P_FWDREQ: [target u8][from i32]: somebody lacks frames `from..` of console `target`; send what we hold */
void on_fwdreq(Peer* from_peer, const uint8_t* b, int n) {
    if (n < HDR + 5) return;
    int x = b[HDR];
    int32_t from = (int32_t)rd32(b + HDR + 1);
    if (!is_console(x) || !E.pl[x].present || x == E.me) return;
    Peer& t = E.pl[x];
    if (from < 0 || t.have < from) return;
    uint64_t now = now_us();
    if (now - from_peer->last_fwd < 15000) return;
    from_peer->last_fwd = now;
    int per = (MAXPKT - HDR - 6) / (t.nseats * PADSZ + 1);
    if (per > 60) per = 60;
    int count = t.have - from + 1;
    if (count > per) count = per;
    if (from < t.have - (RING - 32)) return;
    uint8_t out[MAXPKT];
    int k = put_hdr(out, P_FWD, from_peer);
    out[k++] = (uint8_t)x;
    wr32(out + k, (uint32_t)from); k += 4;
    out[k++] = (uint8_t)count;
    for (int i = 0; i < count; i++)
        for (int s = 0; s < t.nseats; s++) { pad_put(out + k, t.ring[(from + i) & (RING - 1)][s]); k += PADSZ; }
    for (int i = 0; i < count; i++) out[k++] = t.ctl[(from + i) & (RING - 1)];
    tx_to(from_peer, out, k);
}

void send_reject(const HdnetAddr& to, uint8_t why, uint8_t sub) {
    uint8_t b[HDR + 2 + MP5NET_VERSION_MAX + 8];
    int n = put_hdr(b, P_REJECT, NULL);
    wr32(b + 4, 0); /* H4: the session id is for members */
    b[n++] = why;
    b[n++] = sub;
    memset(b + n, 0, MP5NET_VERSION_MAX);
    snprintf((char*)b + n, MP5NET_VERSION_MAX, "%s", E.cfg.version);
    n += MP5NET_VERSION_MAX;
    wr32(b + n, E.cfg.fingerprint); n += 4;
    wr32(b + n, E.cfg.disc_id); n += 4;
    if (E.tx) E.tx->send(to, b, (size_t)n);
}

void on_join(const HdnetAddr& from, const uint8_t* b, int n, uint64_t now) {
    enum { JOIN_BODY = 1 + 1 + MP5NET_NAME_MAX + MP5NET_VERSION_MAX + 4 };
    if (!E.host || n < HDR + JOIN_BODY) return;
    int pref = (b[HDR] >> 4) - 1;
    int ns = b[HDR + 1];
    char name[MP5NET_NAME_MAX];
    clean_name(name, (const char*)b + HDR + 2);
    uint32_t disc = rd32(b + HDR + 2 + MP5NET_NAME_MAX + MP5NET_VERSION_MAX);
    if (b[2] != MP5NET_PROTO) { send_reject(from, MP5NET_END_INCOMPATIBLE, SUB_PROTO); return; }
    if (rd32(b + 8) != E.cfg.fingerprint) { send_reject(from, MP5NET_END_INCOMPATIBLE, SUB_BUILD); return; }
    if (E.cfg.disc_id && disc && disc != E.cfg.disc_id) { send_reject(from, MP5NET_END_INCOMPATIBLE, SUB_DISC); return; }
    Peer* have = peer_by_addr(from);
    if (have && have->ident == E.rx_ident) { rel_flush(have, now); return; } /* a repeated JOIN */
    if (have) { /* another console at the address of one that is in the room: the first one was closed and started again, or somebody writes its address */
        if (E.state != MP5NET_HOSTING || now - have->last_rx < 3000000ull) return;
        mp5net_log("mp5net: %s started again", have->name);
        const int was = (int)(have - E.pl);
        have->present = false;
        E.nconsoles--;
        event(MP5NET_EV_PEER_LEFT, was);
    }
    if (E.state != MP5NET_HOSTING || E.hslot != 0) { send_reject(from, MP5NET_END_FULL, 0); return; } /* (a host that took over a lobby accepts no new joiners: they reach slot 0 only) */
    if (ns < 1 || ns > SEATS || seats_used() + ns > SEATS) { send_reject(from, MP5NET_END_FULL, 0); return; }
    Peer* p = NULL;
    int slot = -1;
    if (pref >= 1 && pref < E.max_consoles && !E.pl[pref].present) { p = &E.pl[pref]; slot = pref; }
    else for (int i = 1; i < E.max_consoles; i++) if (!E.pl[i].present) { p = &E.pl[i]; slot = i; break; }
    if (!p) { send_reject(from, MP5NET_END_FULL, 0); return; }
    reset_peer(p);
    p->present = true; p->joined = true;
    p->ident = E.rx_ident;
    p->addr = from;
    p->nseats = ns;
    memcpy(p->name, name, MP5NET_NAME_MAX);
    p->last_rx = now;
    E.nconsoles++;
    mp5net_log("mp5net: %s joined as console %d (%d seat%s)", name, slot, ns, ns == 1 ? "" : "s");
    uint8_t w[4 + MP5NET_NAME_MAX + 1];
    w[0] = (uint8_t)slot; w[1] = (uint8_t)E.max_consoles; w[2] = (uint8_t)ns;
    w[3] = (uint8_t)E.pl[E.me].nseats;
    memcpy(w + 4, E.my_name, MP5NET_NAME_MAX);
    rel_send(p, R_WELCOME, w, 4 + MP5NET_NAME_MAX);
    event(MP5NET_EV_PEER_JOINED, slot);
    broadcast_roster();
}

void on_start_msg(const uint8_t* d, int len) {
    /* [seed4][round1][epoch8][roster][blen2][sha32] */
    int need = 4 + 1 + 8 + ROSTER_LEN + 2 + 32;
    if (len < need) return;
    E.seed = rd32(d);
    E.round = d[4];
    E.epoch = (uint64_t)rd32(d + 5) | (uint64_t)rd32(d + 9) << 32;
    if (!roster_get(d + 13, ROSTER_LEN)) { end_session(MP5NET_END_BLOCK, true); return; }
    {   /* A4: this console has to be in its own party, with the seats it brought: the game indexes its pads by them */
        const uint8_t* mine = d + 13 + 1 + E.me * ROSTER_ENTRY;
        if (!mine[0] || mine[1 + MP5NET_NAME_MAX + 4 + 2] != E.my_seats) { mp5net_log("mp5net: a START without this console's %d seat(s) is refused", E.my_seats); end_session(MP5NET_END_BLOCK, true); return; }
    }
    int bl = rd16(d + 13 + ROSTER_LEN);
    memcpy(E.block_sha, d + 13 + ROSTER_LEN + 2, 32);
    stream_reset();
    compute_seats();
    E.block_len = bl > MP5NET_BLOCK_MAX ? -1 : bl;
    E.block_got = 0;
    E.block_ok = false;
    mp5net_log("mp5net: START seed %08x consoles %d block %d bytes", E.seed, E.nconsoles, bl);
    if (E.block_len < 0) { end_session(MP5NET_END_BLOCK, true); return; }
    if (E.block_len == 0) { E.block_ok = true; set_state(MP5NET_READY); event(MP5NET_EV_START, 0); }
}

void on_block_msg(const uint8_t* d, int len) {
    if (len < 3 || E.block_len <= 0 || E.block_ok) return;
    int off = rd16(d);
    int l = len - 2;
    if (off != E.block_got || off + l > E.block_len) { end_session(MP5NET_END_BLOCK, true); return; }
    memcpy(E.block + off, d + 2, (size_t)l);
    E.block_got += l;
    if (E.block_got == E.block_len) {
        Sha256 s; uint8_t h[32];
        s.init(); s.update(E.block, (size_t)E.block_len); s.final(h);
        if (memcmp(h, E.block_sha, 32) != 0) { mp5net_log("mp5net: session block SHA-256 mismatch"); end_session(MP5NET_END_BLOCK, true); return; }
        E.block_ok = true;
        set_state(MP5NET_READY);
        event(MP5NET_EV_START, 0);
    }
}

/* ---- drop agreement --------------------------------------------------------------------------------------------------------- */
void apply_drop(uint8_t mask, const int32_t F[MAXP]) {
    if (mask >> E.me & 1) { end_session(MP5NET_END_DROPPED, false); return; }
    for (int x = 0; x < MAXP; x++) {
        if (!(mask >> x & 1) || !E.pl[x].present) continue;
        Peer& p = E.pl[x];
        if (p.dropped) {
            if (p.drop_frame != F[x]) mp5net_log("mp5net: DROP CONFLICT console %d: %d vs %d", x, p.drop_frame, F[x]);
            continue;
        }
        p.dropped = true; p.frozen = true; p.drop_frame = F[x]; p.reconnecting = false;
        E.drop_log[x] = F[x];
        E.st.drops++;
        if ((int64_t)E.frame > (int64_t)F[x] + 1) { mp5net_log("mp5net: DROP of console %d at %d arrived after frame %d", x, F[x], E.frame); }   /* (this console played on with its pads: the digests show whether that made a difference) */
        mp5net_log("mp5net: console %d (%s) dropped at frame %d; its seats become CPUs on frame %d", x, p.name, F[x], F[x] + 1);
        event(MP5NET_EV_PEER_DROPPED, x);
    }
    E.q = Query();
    if (E.state == MP5NET_RECONNECTING) {
        bool still = false;
        for (int i = 0; i < MAXP; i++) if (E.pl[i].reconnecting) still = true;
        if (!still) set_state(MP5NET_RUNNING);
    }
    note_acting_host();
    /* nobody else is left.  When a dropped console may come back (it lost its connection, it did not leave), the lockstep goes on with this console alone:
     * its party is the one the other rejoins at the next turn.  Otherwise the session is over and the game plays on by itself. */
    if (!others_alive()) {
        if (!lone_may_return()) { end_session(MP5NET_END_LEFT, false); return; }
        E.lone_at = now_us();
        mp5net_log("mp5net: no other console is left; the party stays open for a rejoin");
    }
}

uint8_t away_now() { return E.away ? E.away : lone() ? 1 : 0; }   /* (a console that dropped everybody may be the one whose network was gone) */

void send_dropped_note(Peer* p, uint8_t mask) {
    uint8_t b[HDR + 2];
    int n = put_hdr(b, P_DROPPED, p);
    b[n++] = mask;
    b[n++] = away_now();
    tx_to(p, b, n);
}

void drop_query_service(uint64_t now);

/* a console alone tells the ones it dropped, once a second for two minutes: a console that was cut off (and went on alone too) then learns that it may rejoin */
const uint64_t LONE_HEAL_US = 120000000ull;
void lone_service(uint64_t now) {
    if (!E.lone_at || now - E.lone_at > LONE_HEAL_US || !lone()) return;
    uint8_t m = 0;
    for (int i = 0; i < MAXP; i++) if (E.pl[i].dropped) m |= (uint8_t)(1u << i);
    for (int i = 0; i < MAXP; i++) {
        Peer& p = E.pl[i];
        if (i == E.me || !p.present || !p.dropped || now - p.ask_at < 3000000ull || p.leaving || p.gone || now - p.last_dropnote < 1000000ull) continue;
        p.last_dropnote = now;
        send_dropped_note(&p, m);
    }
}

void freeze_mask(uint8_t mask) {
    for (int x = 0; x < MAXP; x++) if ((mask >> x & 1) && E.pl[x].present) { E.pl[x].frozen = true; E.pl[x].cap = E.pl[x].have; E.pl[x].frozen_at = now_us(); }
}

void query_send() {
    uint8_t m[5];
    m[0] = E.q.mask;
    wr32(m + 1, E.q.nonce);
    rel_all(R_DROP_QUERY, m, 5, E.q.mask);
}

void query_start(uint8_t mask, uint64_t now) {
    E.q.active = true;
    E.q.mask = mask;
    E.q.nonce = ++E.query_nonce ^ (uint32_t)E.session;
    E.q.started = now; E.q.fetch = E.q.asked = 0;
    for (int i = 0; i < MAXP; i++) E.q.replied[i] = false;
    freeze_mask(mask);
    mp5net_log("mp5net: starting drop agreement for mask %x", mask);
    query_send();
}

void query_decide() {
    uint8_t mask = E.q.mask;
    int32_t F[MAXP];
    for (int x = 0; x < MAXP; x++) {
        F[x] = -1;
        if (!(mask >> x & 1)) continue;
        F[x] = query_newest(x, NULL);
    }
    uint8_t body[1 + 4 * MAXP];
    int n = 0;
    body[n++] = mask;
    for (int x = 0; x < MAXP; x++) if (mask >> x & 1) { wr32(body + n, (uint32_t)F[x]); n += 4; }
    rel_all(R_DROP, body, n, mask);
    for (int x = 0; x < MAXP; x++) {
        Peer& p = E.pl[x];
        if ((mask >> x & 1) && p.present) { send_dropped_note(&p, mask); send_dropped_note(&p, mask); }
    }
    apply_drop(mask, F);
}

/* A3 (docs/REVIEW-NET-1224.md): the order names the newest frame that anybody has, and everybody then waits for the frames up to it.  A console that only says it has some (or
 * dies before it hands them on) let the whole party wait until it ended.  So this console first gets them itself; who does not deliver in two seconds is left out as well.
 * True: this console has all of them. */
bool query_fetch(uint64_t now) {
    uint8_t bad = 0;
    if (!E.q.fetch) E.q.fetch = now;
    const bool ask = now - E.q.asked >= 40000ull, late = now - E.q.fetch > 2000000ull;
    bool all = true;
    for (int x = 0; x < MAXP; x++) {
        if (!(E.q.mask >> x & 1) || !E.pl[x].present) continue;
        int who = E.me;
        if (query_newest(x, &who) <= E.pl[x].have) continue;
        all = false;
        if (late) { bad |= (uint8_t)(1u << who); continue; }
        if (!ask) continue;
        E.q.asked = now;
        Peer& s = E.pl[who];
        uint8_t b[HDR + 5];
        int n = put_hdr(b, P_FWDREQ, &s);
        b[n++] = (uint8_t)x;
        wr32(b + n, (uint32_t)(E.pl[x].have + 1)); n += 4;
        tx_to(&s, b, n);
    }
    if (bad) {
        mp5net_log("mp5net: drop agreement: console(s) %x do not hand on the frames they say they have: leaving them out", bad);
        query_start((uint8_t)(E.q.mask | bad), now);
    }
    return all;
}

/* while a boundary is being decided nobody is dropped by agreement: the decision says who is out */
bool rs_deciding() { return E.rs.waiting && (E.rs.prom_ok || E.rs.lead_ok || E.rs.ack.valid); }

void drop_service(uint64_t now) {
    if (!lockstep_on()) return;
    if (rs_deciding()) { E.q = Query(); return; }
    drop_query_service(now);
    /* N15: an order that never comes must not shut a console out for ever (the answer it was frozen for has expired by then too) */
    for (int x = 0; x < MAXP; x++) { Peer& p = E.pl[x]; if (p.frozen && !p.dropped && !(E.q.active && (E.q.mask >> x & 1)) && now - p.frozen_at > 5000000ull) p.frozen = false; }
    uint64_t drop_us = (uint64_t)E.drop_ms * 1000ull;
    if (E.q.active) {
        /* complete? */
        bool all = true, timed_out = now - E.q.started > 3000000ull;
        uint8_t silent = 0;
        for (int i = 0; i < MAXP; i++) {
            if (i == E.me || !alive(i) || (E.q.mask >> i & 1)) continue;
            if (!E.q.replied[i]) { all = false; silent |= (uint8_t)(1u << i); }
        }
        if (all) { if (query_fetch(now)) query_decide(); return; }
        if (timed_out) {
            mp5net_log("mp5net: drop agreement: consoles %x did not answer, adding them", silent);
            query_start((uint8_t)(E.q.mask | silent), now);
            return;
        }
        /* resend queries that may have been lost is the reliable channel's job */
        return;
    }
    uint8_t targets = 0;
    for (int i = 0; i < MAXP; i++) {
        if (i == E.me || !alive(i)) continue;
        Peer& p = E.pl[i];
        if (p.leaving || (E.stuck >> i & 1) || silent(i, now, drop_us)) targets |= (uint8_t)(1u << i);
    }
    if (!targets) return;
    if (!valid_initiator(E.me, targets)) return; /* the lowest surviving console runs it */
    query_start(targets, now);
    if (!E.q.active) return;
    /* only this console left alive? decide at once */
    bool any = false;
    for (int i = 0; i < MAXP; i++) if (i != E.me && alive(i) && !(targets >> i & 1)) any = true;
    if (!any) query_decide();
}

/* M5: may this console's agreement for `mask` count here?  Everybody it names below itself must be gone for this console too: it said Leave, was dropped
 * already, or has not been heard for 1.5 s.  Otherwise one guest could remove the host. */
bool initiator_ok(int slot, uint8_t mask, uint64_t now) {
    if (!valid_initiator(slot, mask)) return false;
    for (int j = 0; j < slot; j++) {
        if (!(mask >> j & 1) || j == E.me || !alive(j)) continue;
        const Peer& p = E.pl[j];
        if (!p.leaving && !(E.stuck >> j & 1) && !silent(j, now)) return false;
    }
    return true;
}

void drop_query_answer(int slot, uint8_t mask, uint32_t nonce) {
    if (E.q.active) E.q = Query(); /* a lower console runs it: yield */
    E.dq[slot].ok_mask = mask; E.dq[slot].ok_at = now_us();
    freeze_mask(mask);
    uint8_t out[1 + 4 + 4 * MAXP];
    int n = 0;
    wr32(out, nonce); n = 4;
    out[n++] = mask;
    for (int x = 0; x < MAXP; x++) if (mask >> x & 1) { wr32(out + n, (uint32_t)E.pl[x].have); n += 4; }
    rel_send(&E.pl[slot], R_DROP_HAVE, out, n);
}

void on_drop_query(int slot, const uint8_t* d, int len, uint64_t now) {
    if (len < 5 || !lockstep_on() || rs_deciding()) return;
    uint8_t mask = d[0];
    if (!valid_initiator(slot, mask) || (mask >> E.me & 1)) return;
    /* it may have noticed the loss (or got the Leave) a moment before us: keep the question while its asker waits for answers (3 s) */
    E.dq[slot].mask = mask; E.dq[slot].nonce = rd32(d + 1); E.dq[slot].until = now + 2800000ull;
    drop_query_service(now);
}

void drop_query_service(uint64_t now) {
    for (int s = 0; s < MAXP; s++) {
        Engine::DropAsk& a = E.dq[s];
        if (!a.until) continue;
        if (now > a.until || !lockstep_on() || !alive(s)) { a.until = 0; continue; }
        if (!initiator_ok(s, a.mask, now)) continue;
        a.until = 0;
        drop_query_answer(s, a.mask, a.nonce);
    }
}

/* Somebody says that this console was dropped.  One voice is not enough (M5): it ends here when every other console heard in the last 1.5 s says so. */
void on_dropped_note(int slot, uint64_t now, uint8_t away = 0) {
    if (away > away_now()) return;   /* it was away, this console was not (or is less sure): away_service on its side makes it come back to this party */
    E.dropped_said[slot] = now; E.said_away[slot] = away;
    if (lone()) {
        /* The connection broke for both sides: each dropped the other and went on alone.  One of the parties must be the one that goes on: the one with more
         * consoles (two of them say so), else the one of the lower console.  Only shortly after the break: later both keep the party they have. */
        if (!E.pl[slot].dropped || E.pl[slot].leaving || E.pl[slot].gone || !E.lone_at || now - E.lone_at > LONE_HEAL_US + 30000000ull) return;
        int voices = 0;
        for (int i = 0; i < MAXP; i++)
            if (i != E.me && E.pl[i].present && E.pl[i].dropped && !E.pl[i].leaving && !E.pl[i].gone && E.dropped_said[i] && now - E.dropped_said[i] < 3000000ull) voices++;
        if (voices < 2 && slot > E.me) return;
        mp5net_log("mp5net: console %d has the party; this one was alone", slot);
        end_session(MP5NET_END_DROPPED, false);
        return;
    }
    for (int i = 0; i < MAXP; i++) {
        const Peer& p = E.pl[i];
        if (i == E.me || !p.present || p.dropped || p.finished || p.gone || !p.last_rx || now - p.last_rx >= 1500000ull) continue;
        if (!E.dropped_said[i] || now - E.dropped_said[i] > 3000000ull) return;
    }
    end_session(MP5NET_END_DROPPED, false);
}

/* This console was away, and one that was not says "you were dropped": that is enough, its party goes on and this one asks to come back (between equals the part with
 * the lowest console stays).  Without this the party of one console ended when two others had been away at once: back together they were two voices against one. */
void away_service(uint64_t now) {
    const uint64_t gap = (uint64_t)E.drop_ms * 750ull;   /* (three quarters of the silence that gets a console dropped) */
    const bool stood = E.last_service && now - E.last_service >= gap;
    uint64_t newest = 0;
    int n = 0, lowest = E.me;
    bool together = true;
    E.last_service = now;
    for (int i = 0; i < MAXP; i++) {
        const Peer& p = E.pl[i];
        if (i == E.me || !alive(i) || p.leaving) continue;
        n++;
        if (p.last_rx > newest) newest = p.last_rx;
        const bool said = E.dropped_said[i] && now - E.dropped_said[i] < 3000000ull;
        if (said || silent(i, now, 1000000ull)) together = false;
        else if (i < lowest) lowest = i;
    }
    if (stood || !E.away) E.away_drops = E.st.drops;
    if (stood) E.away = 2;
    else if (n && !E.away && now > newest && now - newest >= gap) E.away = 1;
    if (stood || !together) E.away_at = now;
    else if (n && E.away && E.st.drops == E.away_drops && now - E.away_at > 3000000ull) E.away = 0;   /* a gap that nobody was dropped for */
    if (!E.away) return;
    for (int i = 0; i < MAXP; i++) {
        if (i == E.me || !E.pl[i].present || E.pl[i].leaving || E.pl[i].gone || !E.dropped_said[i] || now - E.dropped_said[i] > 3000000ull) continue;
        if (E.said_away[i] > E.away || (E.said_away[i] == E.away && i > lowest)) continue;
        mp5net_log("mp5net: console %d has the party (away %d, this one %d)", i, E.said_away[i], E.away);
        end_session(MP5NET_END_DROPPED, false);
        return;
    }
}

void on_drop_have(int slot, const uint8_t* d, int len) {
    if (!E.q.active || len < 5) return;
    if (slot < 0 || slot >= MAXP || E.pl[slot].dropped || (E.q.mask >> slot & 1)) return;
    uint32_t nonce = rd32(d);
    uint8_t mask = d[4];
    if (nonce != E.q.nonce || mask != E.q.mask) return;
    int n = 5;
    int64_t max_hv = (int64_t)E.frame + E.delay + 64;
    for (int x = 0; x < MAXP; x++) {
        if (!(mask >> x & 1)) continue;
        if (len < n + 4) return;
        int32_t hv = (int32_t)rd32(d + n); n += 4;
        if (hv < -1 || (int64_t)hv > (int64_t)E.frame + RING) return; /* M5-3: same bound as R_DROP (it becomes the agreed F) */
        if ((int64_t)hv > max_hv) hv = (int32_t)max_hv;
        E.q.have[slot][x] = hv;
    }
    E.q.replied[slot] = true;
}

void on_drop(int slot, const uint8_t* d, int len, uint64_t now) {
    if (len < 1 || !lockstep_on() || rs_deciding()) return;
    uint8_t mask = d[0];
    if (mask >> E.me & 1) { on_dropped_note(slot, now); return; } /* M5: an order against this console is one voice, like the note */
    if (!valid_initiator(slot, mask)) return;
    if (!(E.dq[slot].ok_mask && E.dq[slot].ok_mask == mask && now - E.dq[slot].ok_at < 5000000ull) && !initiator_ok(slot, mask, now)) {   /* (answered before: the question was in order) */
        mp5net_log("mp5net: console %d wants to drop %x, but they are here: ignored", slot, mask);
        return;
    }
    E.dq[slot].ok_mask = 0;
    int32_t F[MAXP];
    int n = 1;
    for (int x = 0; x < MAXP; x++) {
        F[x] = -1;
        if (!(mask >> x & 1)) continue;
        if (len < n + 4) return;
        F[x] = (int32_t)rd32(d + n); n += 4;
        if (F[x] < -1 || F[x] > E.frame + RING) return; /* M5-3: a drop frame no console can hold (INT_MAX overflowed F + 1 in apply_drop) */
    }
    apply_drop(mask, F);
}

/* fetch missing frames of dropped consoles from the survivors */
void fwd_service(uint64_t now) {
    if (!lockstep_on()) return;
    for (int x = 0; x < MAXP; x++) {
        Peer& t = E.pl[x];
        if (!t.present || !t.dropped || t.have >= t.drop_frame) continue;
        for (int i = 0; i < MAXP; i++) {
            if (i == E.me || !alive(i)) continue;
            Peer& s = E.pl[i];
            if (now - s.last_fwdreq < 40000) continue;
            s.last_fwdreq = now;
            uint8_t b[HDR + 5];
            int n = put_hdr(b, P_FWDREQ, &s);
            b[n++] = (uint8_t)x;
            wr32(b + n, (uint32_t)(t.have + 1)); n += 4;
            tx_to(&s, b, n);
        }
    }
}

/* ---- rejoin (M5-4, design decision 6b) --------------------------------------------------------------------------------------------------- */
/* Survivor side: a dropped console sends P_REJOINREQ{nonce} every 100 ms to every console.  Only the acting host acts on it: it writes the order "console x takes part in
 * the next boundary" into its input stream, so every console has it at the same frame, before or after a turn's end.  Everybody answers with P_REJOINACK{nonce, code,
 * drop mask}: 0 yes (acting host), 1 the party is over here, 2 heard, wait. */
uint8_t rejoin_mask() {
    uint8_t m = 0;
    for (int i = 0; i < MAXP; i++) if (i != E.me && E.pl[i].present && E.pl[i].rejoin) m |= (uint8_t)(1u << i);
    return m;
}
uint8_t drop_mask_now() {
    uint8_t m = 0;
    for (int i = 0; i < MAXP; i++) if (E.pl[i].present && E.pl[i].dropped) m |= (uint8_t)(1u << i);
    return m;
}
/* Every boundary starts the reliable channels again, at numbers taken from the decision, so what was on its way before cannot be mistaken for something new. */
void rel_reset(Peer* p, uint32_t nonce) {
    const uint16_t base = (uint16_t)(0x4000u | ((nonce ^ nonce >> 16) & 0x3FFFu));
    p->qn = 0; p->tx_seq = base; p->rx_expect = base; p->ack_dirty = false;
}
void send_rejoin_ack(Peer* p, uint32_t nonce, uint8_t code, uint8_t dmask) {
    uint8_t body[6];
    wr32(body, nonce); body[4] = code; body[5] = dmask;
    send_simple(p, P_REJOINACK, body, 6);
}
void on_rejoin_req(Peer* p, int slot, const uint8_t* b, int n, uint64_t now) {
    if (n < HDR + 4 || E.state == MP5NET_REJOINING) return;
    uint32_t nonce = rd32(b + HDR);
    if (!nonce) return;
    const bool party = lockstep_on() && E.rs.enabled;
    if (party && p->dropped) {
        if (now - p->ask_at > 3000000ull) mp5net_log("mp5net: console %d (%s) asks to rejoin at the next turn boundary", slot, p->name);
        p->ask_at = now;
        p->last_rx = now;
    }
    if (now - p->rj_ack_at < 100000ull) return;
    p->rj_ack_at = now;
    send_rejoin_ack(p, nonce, !party ? 1 : p->dropped && acting_host() == E.me ? 0 : 2, drop_mask_now());
}

/* rejoiner side: the answer of a survivor */
void on_rejoin_ack(Peer* p, int slot, const uint8_t* b, int n, uint64_t now) {
    (void)p;
    if (E.state != MP5NET_REJOINING || n < HDR + 6 || rd32(b + HDR) != E.rj.nonce) return;
    uint8_t code = b[HDR + 4], dmask = b[HDR + 5];
    if (code == 1) {   /* over for that console; it may have left a party that goes on without it */
        E.rj.refused |= (uint8_t)(1u << slot);
        return;
    }
    E.rj.last_any = now; E.rj.refused = 0;
    if (code != 0 || (dmask >> slot & 1)) return;
    if (!E.rj.acked) mp5net_log("mp5net: console %d accepted the rejoin: it happens at the next turn boundary", slot);
    E.rj.acked = true;
    for (int i = 0; i < MAXP; i++)
        if (i != E.me && E.pl[i].present) { E.pl[i].dropped = (dmask >> i & 1) != 0; E.pl[i].drop_frame = -1; }
}

/* the acting host's order for the frame it writes now */
uint8_t host_order(int32_t w, uint64_t now) {
    if (!E.rs.enabled || acting_host() != E.me) return CTL_NONE;
    if (!E.rs.heal && !E.rs.heal_sent)
        for (int i = 0; i < MAXP; i++)
            if (alive(i) && E.pl[i].diff) { E.rs.heal_sent = true; return CTL_HEAL; }
    for (int x = 0; x < MAXP; x++) {
        Peer& p = E.pl[x];
        if (x == E.me || !p.present || !p.dropped || p.ord_frame >= E.frame) continue;
        const bool asks = p.ask_at && now - p.ask_at < 2000000ull;
        if (!p.rejoin && asks && now >= p.rj_block) { p.ord_frame = w; return (uint8_t)(CTL_REJOIN + x); }
        if (p.rejoin && now - p.ask_at > 10000000ull) { p.ord_frame = w; return (uint8_t)(CTL_CANCEL + x); }
    }
    return CTL_NONE;
}

/* every console, with the inputs of frame f in hand: the order of the console that is the acting host at that frame */
void apply_order(int32_t f) {
    int h = 0;
    while (h < MAXP && !(E.pl[h].present && !(E.pl[h].dropped && E.pl[h].drop_frame < f))) h++;
    if (h == MAXP || !E.rs.enabled) return;
    const uint8_t c = E.pl[h].ctl[f & (RING - 1)];
    if (c == CTL_HEAL) { if (!E.rs.heal) mp5net_log("mp5net: repair at the next turn boundary (ordered at frame %d)", f); E.rs.heal = true; return; }
    if (c >= CTL_REJOIN && c < CTL_REJOIN + MAXP) {
        const int x = c - CTL_REJOIN; Peer& p = E.pl[x];
        if (!p.present || !p.dropped || p.drop_frame >= f || x == E.me) return;
        if (!p.rejoin) mp5net_log("mp5net: console %d (%s) comes back at the next turn boundary (ordered at frame %d)", x, p.name, f);
        p.rejoin = true;
    } else if (c >= CTL_CANCEL && c < CTL_CANCEL + MAXP) {
        Peer& p = E.pl[c - CTL_CANCEL];
        if (p.rejoin) mp5net_log("mp5net: console %d (%s) will not rejoin: it went silent", c - CTL_CANCEL, p.name);
        p.rejoin = false;
    }
}

/* ---- the turn boundary ------------------------------------------------------------------------------------------------------------------------ */
/* Every console that waits at the end of the turn sends its WHOLE state (P_RS) to the others 25 times a second: there is no message that can be lost, come twice or belong
 * to an attempt that is over.
 *   1. The lowest console that is heard leads.  When everybody is there it takes a number higher than any seen; the others promise to follow no lower one.
 *   2. It proposes ONE decision under that number: who is out, who is back, the new seed and the board data.  A console that holds all of it confirms the number.
 *   3. Everybody confirmed: the leader carries it out (the number becomes the epoch) and says so.  Whoever still waits asks with every packet and is told, by any console
 *      that is through; the data comes with it.
 * The leader dies: the next one asks for promises.  Everybody who is left has confirmed the old decision: it is carried out.  Somebody has not: nobody can have carried it
 * out, a new one is made. */
uint8_t rs_rel(uint8_t v) { return (uint8_t)(v - E.rs.epoch); }
void rs_seen(uint8_t v) { if (rs_rel(v) < 128 && rs_rel(v) > rs_rel(E.rs.top)) E.rs.top = v; }
bool rs_fresh(int i, uint64_t now) { return E.rs.p[i].at && now - E.rs.p[i].at < 1500000ull; }
bool rs_ready(int i, uint64_t now) { return rs_fresh(i, now) && (E.rs.p[i].flags & RS_READY); }
bool rs_survivor(int i) { return i != E.me && alive(i) && !E.pl[i].leaving && !E.pl[i].gone && !(E.rs.out >> i & 1); }

void rs_send(Peer* p) {
    const bool rejoiner = E.state == MP5NET_REJOINING, done = !E.rs.waiting;
    uint8_t b[MAXPKT];
    int n = put_hdr(b, P_RS, p), f = 0;
    const uint64_t now = now_us();
    const RsDecision* d = NULL;
    if (done) { f = RS_DONE; d = &E.rs.done; }
    else {
        f = RS_READY | (E.rs.skip ? RS_SKIP : 0) | (rejoiner ? RS_REJOIN : 0) | (E.rs.prom_ok ? RS_PROM : 0) | (E.rs.ack.valid ? RS_ACK : 0) | (E.rs.lead_ok ? RS_LEAD : 0);
        if (E.rs.lead_ok && E.rs.proposed) { f |= RS_PROP; d = &E.rs.ack; }
    }
    uint8_t heard = 0;
    for (int i = 0; i < MAXP; i++) if (i == E.me || (E.pl[i].present && !silent(i, now))) heard |= (uint8_t)(1u << i);
    b[n++] = (uint8_t)f; b[n++] = E.rs.prom; b[n++] = E.rs.ack.num; b[n++] = E.rs.lead; b[n++] = heard;
    b[n++] = d ? d->num : 0; b[n++] = d ? d->drop : 0; b[n++] = d ? d->back : 0;
    wr32(b + n, d ? d->seed : 0); n += 4;
    if (!d) d = &E.rs.mine;
    wr16(b + n, (uint16_t)d->len); n += 2;
    memcpy(b + n, d->data, (size_t)d->len); n += d->len;
    tx_to(p, b, n);
}
enum { RS_HEAD = 5 + 3 + 4 + 2, RS_CLIMB = 28 /* honest consoles pass on numbers a few higher; three that only count must stay below the 100 of rs_new_number */ };

void on_rs(Peer* p, int slot, const uint8_t* b, int n, uint64_t now) {
    if (n < HDR + RS_HEAD || E.me < 0) return;
    const uint8_t* q = b + HDR;
    const uint8_t f = q[0];
    const int len = rd16(q + 12);
    if (len > RS_BLOB_MAX || n < HDR + RS_HEAD + len) return;
    const bool me_back = E.state == MP5NET_REJOINING;
    if (me_back) {
        if (f & RS_REJOIN) return;
        E.rj.last_any = now; E.rj.refused = 0;
    } else {
        if (!lockstep_on() || !E.rs.enabled) return;
        const bool out = p->dropped;
        if (out && !(f & RS_REJOIN)) return;
        if (out) { p->ask_at = now; p->last_rx = now; }
        if (!(f & RS_DONE) && !E.rs.waiting && E.rs.done.valid && !out && (f & RS_REJOIN ? E.rs.done.back >> slot & 1 : b[13] == E.rs.done_from)) {
            /* it still waits where this console went on */
            if (now - p->last_dropnote > 30000ull) { p->last_dropnote = now; rs_send(p); }
            return;
        }
        if (!out && !(f & RS_DONE) && b[13] != E.rs.epoch) return;
        if (!out && (f & RS_REJOIN)) return;
    }
    if ((f & RS_DONE) && !me_back && (rs_rel(q[5]) == 0 || rs_rel(q[5]) >= 128)) return;
    if (!me_back && !p->dropped) {   /* numbers far above everything seen are made up */
        const uint8_t t = rs_rel(E.rs.top);
        static const uint8_t at[4] = {1, 2, 3, 5};
        for (int k = 0; k < 4; k++) if (rs_rel(q[at[k]]) < 128 && rs_rel(q[at[k]]) > t + 16) return;
        if (E.rs.climb[slot] > RS_CLIMB) return;   /* A2: it only counts, and would use up the numbers of the others: like a console that says nothing here */
    }
    RsPeer& r = E.rs.p[slot];
    if (!rs_ready(slot, now) && (f & RS_READY)) r.ready_since = now;
    if (f != r.flags || q[1] != r.prom || q[2] != r.ack || q[3] != r.lead) E.rs.kick = true;   /* answer news at once */
    r.at = now; r.flags = f; r.prom = q[1]; r.ack = q[2]; r.lead = q[3]; r.heard = q[4];
    r.d.valid = (f & (RS_PROP | RS_DONE)) != 0;
    r.d.num = q[5]; r.d.drop = q[6]; r.d.back = q[7]; r.d.seed = rd32(q + 8);
    r.d.len = len; memcpy(r.d.data, q + RS_HEAD, (size_t)len);
    if (!me_back && !p->dropped) {
        const uint8_t t = rs_rel(E.rs.top);
        if (f & RS_PROM) rs_seen(r.prom);
        if (f & RS_ACK) rs_seen(r.ack);
        if (f & RS_LEAD) rs_seen(r.lead);
        if (r.d.valid) rs_seen(r.d.num);
        bool leads = true;   /* the console that leads takes a new number for each attempt: those are not counted */
        for (int j = 0; j < slot; j++) if (j == E.me || (alive(j) && !silent(j, now))) leads = false;
        const int up = E.rs.climb[slot] + (leads ? 0 : rs_rel(E.rs.top) - t);
        if (up > RS_CLIMB && E.rs.climb[slot] <= RS_CLIMB) mp5net_log("mp5net: console %d only counts at the turn boundary: ignored there", slot);
        E.rs.climb[slot] = (uint8_t)(up > 255 ? 255 : up);
    }
}

void on_rel(Peer* p, int slot, const uint8_t* b, int n, uint64_t now) {
    if (n < HDR + 4) return;
    uint16_t seq = rd16(b + HDR);
    uint8_t type = b[HDR + 2], len = b[HDR + 3];
    if (len > RELMAX || n < HDR + 4 + len) return;
    if (lockstep_on() && b[13] != E.rs.epoch) {   /* from before (or after) a boundary: it means nothing here, except that its sender is gone */
        if (type == R_BYE && !p->finished && !p->leaving) { p->leaving = true; event(MP5NET_EV_PEER_LEFT, slot); note_acting_host(); }
        return;
    }
    p->ack_dirty = true;
    if (seq != p->rx_expect) return;
    p->rx_expect++;
    const uint8_t* d = b + HDR + 4;
    switch (type) {
    case R_ACK: break;
    case R_WELCOME:
        if (!E.host && slot == 0 && E.state == MP5NET_JOINING && len >= 4 + MP5NET_NAME_MAX) {
            int me = d[0];
            if (me < 1 || me >= MAXP) break;
            E.me = me;
            E.max_consoles = (d[1] >= 2 && d[1] <= MAXP) ? (int)d[1] : (int)MAXP;
            E.pl[0].nseats = d[3] >= 1 && d[3] <= SEATS ? d[3] : 1;
            clean_name(E.pl[0].name, (const char*)d + 4);
            E.pl[0].present = true;
            E.pl[E.me].present = true;
            E.pl[E.me].nseats = E.my_seats;
            memcpy(E.pl[E.me].name, E.my_name, MP5NET_NAME_MAX);
            mp5net_log("mp5net: joined %s as console %d", E.pl[0].name, E.me);
            set_state(MP5NET_LOBBY);
        }
        break;
    case R_ROSTER:
        if (!E.host && slot == E.hslot && (E.state == MP5NET_JOINING || E.state == MP5NET_LOBBY)) roster_get(d, len);
        break;
    case R_START:
        /* M5-3: only once the welcome gave this console its slot (E.me >= 1): a START in JOINING with no welcome left E.me = -1 and mp5net_begin indexed E.pl[-1] */
        if (!E.host && slot == E.hslot && E.me >= 1 && (E.state == MP5NET_LOBBY || E.state == MP5NET_JOINING)) on_start_msg(d, len);
        break;
    case R_BLOCK:
        if (!E.host && slot == E.hslot && E.state == MP5NET_LOBBY) on_block_msg(d, len);
        break;
    case R_BEGIN:
        if (is_console(slot) && len >= 1) E.pl[slot].begin_round = d[0];
        break;
    case R_BYE: {
        int reason = len >= 1 ? (int)d[0] : (int)MP5NET_END_LEFT;
        if (reason == MP5NET_END_FINISHED && lockstep_on()) { p->finished = true; mp5net_log("mp5net: console %d finished", slot); break; }
        p->gone = true;
        event(MP5NET_EV_PEER_LEFT, slot);
        if (E.state == MP5NET_READY) lost_before_begin(slot);
        else if (E.state == MP5NET_LOBBY || E.state == MP5NET_HOSTING) {
            if (E.host) { p->present = false; E.nconsoles--; broadcast_roster(); }
            else if (slot == E.hslot) lobby_host_lost(slot, reason == MP5NET_END_TIMEOUT ? MP5NET_END_TIMEOUT : MP5NET_END_HOSTLEFT);
            else p->present = false;
        } else if (lockstep_on()) {
            p->leaving = true; /* the drop agreement starts at once; its seats become CPUs on the agreed frame */
            note_acting_host();
        }
        break;
    }
    case R_RS_REQ:   /* a digest like the ones in the input packets, sent once more where a loss would hide it.  By itself it orders nothing. */
        if (len >= 8 && lockstep_on() && (int32_t)rd32(d) >= 0) ck_compare(slot, (int32_t)rd32(d), rd32(d + 4));
        break;
    case R_KICK:
        if (!E.host && slot == E.hslot) end_session(MP5NET_END_KICKED);
        break;
    case R_DROP_QUERY: on_drop_query(slot, d, len, now); break;
    case R_DROP_HAVE: on_drop_have(slot, d, len); break;
    case R_DROP: on_drop(slot, d, len, now); break;
    default:
        if (type >= R_APP && type < R_APP_END && E.app_n < 16) {
            Engine::App& a = E.app[E.app_n++];
            a.type = type; a.len = len; a.from = (uint8_t)slot;
            memcpy(a.data, d, len);
        }
        break;
    }
    (void)now;
}

void on_beacon(const HdnetAddr& from, const uint8_t* b, int n, uint64_t now) {
    if (!E.lan_on || n < HDR + 4 + MP5NET_NAME_MAX + 4) return;
    if (b[2] != MP5NET_PROTO || rd32(b + HDR) != kBeaconMagic) return; /* not a host of this game */
    Engine::Lan* slot = NULL;
    for (int i = 0; i < 8; i++)
        if (E.lan[i].used && E.lan[i].e.addr.ip == from.ip && E.lan[i].e.addr.port == from.port) slot = &E.lan[i];
    if (!slot) for (int i = 0; i < 8; i++) if (!E.lan[i].used) { slot = &E.lan[i]; break; }
    if (!slot) return;
    const uint8_t* q = b + HDR + 4;
    slot->used = true;
    slot->at = now;
    slot->e.addr = from;
    clean_name(slot->e.name, (const char*)q);
    slot->e.consoles = q[MP5NET_NAME_MAX];
    slot->e.max_consoles = q[MP5NET_NAME_MAX + 1];
    slot->e.seats_used = q[MP5NET_NAME_MAX + 2];
    slot->e.in_session = q[MP5NET_NAME_MAX + 3];
}

void handle_datagram(const HdnetAddr& from, const uint8_t* b, int n, uint64_t now) {
    if (n < HDR || b[0] != 'M' || b[1] != 'H') return;
    E.rx_ident = E.tx ? E.tx->last_ident() : 0;
    E.st.bytes_rx += (uint64_t)n;
    uint8_t type = b[3];
    if (type == P_BEACON) { on_beacon(from, b, n, now); return; }
    if (type == P_JOIN) { on_join(from, b, n, now); return; }
    uint32_t sess = rd32(b + 4);
    if (type == P_REJECT) {
        if (E.state == MP5NET_JOINING && from.ip == E.host_addr.ip && from.port == E.host_addr.port && n >= HDR + 2 + MP5NET_VERSION_MAX + 8) {
            int why = b[HDR], sub = b[HDR + 1];
            char hv[MP5NET_VERSION_MAX];
            memcpy(hv, b + HDR + 2, MP5NET_VERSION_MAX);
            hv[MP5NET_VERSION_MAX - 1] = 0;
            for (int i = 0; hv[i]; i++) if ((unsigned char)hv[i] < 0x20 || (unsigned char)hv[i] > 0x7E) hv[i] = '?'; /* L14: it is shown and logged */
            if (why == MP5NET_END_INCOMPATIBLE) {
                if (sub == SUB_DISC)
                    snprintf(E.end_text, sizeof E.end_text, "The host's game disc is a different version or region than this console's. Both need the same " GAME_NAME " (USA) disc.");
                else if (sub == SUB_BUILD && strcmp(hv, E.cfg.version) != 0)
                    snprintf(E.end_text, sizeof E.end_text, "This console has " GAME_NAME " port %s, the host has %s. Update both to the same version.", E.cfg.version, hv);
                else if (sub == SUB_BUILD)
                    snprintf(E.end_text, sizeof E.end_text, "This console and the host run different builds of " GAME_NAME " port %s. Install the same version on both.", hv);
                else
                    snprintf(E.end_text, sizeof E.end_text, "The host uses a different network protocol (port %s). Update both to the same version.", hv);
                E.end_reason = MP5NET_END_INCOMPATIBLE;
                mp5net_log("mp5net: refused: %s", E.end_text);
                set_state(MP5NET_ENDED);
            } else end_session(why);
        }
        return;
    }
    if (rd32(b + 8) != E.cfg.fingerprint || b[2] != MP5NET_PROTO) return;
    uint8_t fromb = b[12];
    Peer* p = NULL;
    int slot = -1;
    if (E.state == MP5NET_JOINING) {
        if (fromb == 0 && from.ip == E.host_addr.ip && from.port == E.host_addr.port && sess != 0) {
            E.session = sess;
            p = &E.pl[0];
            slot = 0;
            if (p->ident && p->ident != E.rx_ident) return;
            p->ident = E.rx_ident;
        } else return;
    } else {
        if (sess != E.session) return;
        if (fromb < MAXP && fromb != E.me) { slot = fromb; p = &E.pl[fromb]; }
        if (!p || !p->present) return;
        if (p->ident && p->ident != E.rx_ident) return; /* H5: another key at its address does not speak for it */
        if (!p->ident) p->ident = E.rx_ident;
        if (p->addr.ip != from.ip || p->addr.port != from.port) {
            /* H4: only the same console moves: the same virtual address (VLink), else the same public key (hdnet_auth) */
            if (p->addr.ip != 0 && !(E.cfg.transport == HDNET_TX_VLINK ? p->addr.ip == from.ip : p->ident && p->ident == E.rx_ident)) return;
            Peer* owner = peer_by_addr(from);
            if (owner && owner != p) return;
            mp5net_log("mp5net: console %d moved to a new address", slot);
            p->addr = from;
        }
    }
    if (type == P_REJOINREQ) {
        uint64_t prev_rx = p->last_rx;
        note_link(p, b, now);
        p->last_rx = prev_rx;
        on_rejoin_req(p, slot, b, n, now);
        return;
    }
    note_link(p, b, now);
    p->last_epoch = b[13];
    if (type == P_REJOINACK) { on_rejoin_ack(p, slot, b, n, now); return; }
    if (type == P_RS) {
        const bool asks = p->dropped && n > HDR && (b[HDR] & RS_REJOIN);
        if (asks || !p->dropped || E.state == MP5NET_REJOINING) { on_rs(p, slot, b, n, now); return; }
    }
    if (type == P_DROPPED) {
        if (n >= HDR + 1 && lockstep_on() && (b[HDR] >> E.me & 1)) {
            const uint8_t away = n >= HDR + 2 && b[HDR + 1] < 3 ? b[HDR + 1] : 0;
            if (p->dropped && others_alive() && away >= E.away) { /* it went on alone, this party has more consoles: tell it that it was dropped (rate limited) */
                if (now - p->last_dropnote > 1000000ull) { p->last_dropnote = now; send_dropped_note(p, (uint8_t)(1u << slot)); }
                return;
            }
            on_dropped_note(slot, now, away);
        }
        return;
    }
    if (E.state == MP5NET_REJOINING) return; /* the rest belongs to a lockstep that this console is not in */
    if (p->dropped) { /* a console we dropped is still talking: tell it (rate limited) */
        if (now - p->last_dropnote > 1000000ull) {
            p->last_dropnote = now;
            uint8_t m = 0;
            for (int i = 0; i < MAXP; i++) if (E.pl[i].dropped) m |= (uint8_t)(1u << i);
            send_dropped_note(p, m);
        }
        return;
    }
    uint16_t rack = rd16(b + 14);
    if (p->qn && (!lockstep_on() || b[13] == E.rs.epoch)) rel_acked(p, rack);
    if (p->reconnecting && !p->frozen) {
        p->reconnecting = false;
        event(MP5NET_EV_RECONNECTED, slot);
        if (E.state == MP5NET_RECONNECTING) {
            bool still = false;
            for (int i = 0; i < MAXP; i++) if (E.pl[i].reconnecting) still = true;
            if (!still) set_state(MP5NET_RUNNING);
        }
    }
    switch (type) {
    case P_INPUT:
        if (b[13] != E.rs.epoch) break; /* an older (or newer, not yet committed) resync epoch: its frame numbers mean something else */
        on_input(p, slot, b, n, now);
        break;
    case P_FWD: if (b[13] == E.rs.epoch) on_fwd(b, n); break;
    case P_FWDREQ: if (b[13] == E.rs.epoch) on_fwdreq(p, b, n); break;
    case P_REL: on_rel(p, slot, b, n, now); break;
    case P_PING: break;
    default: break;
    }
}

/* ---- pump ------------------------------------------------------------------------------------------------------------------- */
void send_beacon(uint64_t now) {
    if (!E.host || E.state != MP5NET_HOSTING || now - E.last_beacon < 1000000) return;
    E.last_beacon = now;
    uint8_t b[HDR + 4 + MP5NET_NAME_MAX + 4];
    int n = put_hdr(b, P_BEACON, NULL);
    wr32(b + 4, 0); /* H4: everybody on the network hears this */
    wr32(b + n, kBeaconMagic); n += 4;
    memcpy(b + n, E.my_name, MP5NET_NAME_MAX); n += MP5NET_NAME_MAX;
    b[n++] = (uint8_t)E.nconsoles; b[n++] = (uint8_t)E.max_consoles; b[n++] = (uint8_t)seats_used(); b[n++] = 0;
    if (E.tx) E.tx->broadcast(b, (size_t)n);
}

/* START + the session block to every console (host_start; a host that took over after START repeats it) */
void send_start_all() {
    uint8_t s[RELMAX];
    int k = 0;
    wr32(s, E.seed); k = 4;
    s[k++] = E.round;
    wr32(s + k, (uint32_t)E.epoch); wr32(s + k + 4, (uint32_t)(E.epoch >> 32)); k += 8;
    k += roster_put(s + k);
    wr16(s + k, (uint16_t)E.block_len); k += 2;
    memcpy(s + k, E.block_sha, 32); k += 32;
    rel_all(R_START, s, k);
    for (int off = 0; off < E.block_len; off += BLOCKCHUNK) {
        int l = E.block_len - off < BLOCKCHUNK ? E.block_len - off : BLOCKCHUNK;
        uint8_t c[2 + BLOCKCHUNK];
        wr16(c, (uint16_t)off);
        memcpy(c + 2, E.block + off, (size_t)l);
        rel_all(R_BLOCK, c, 2 + l);
    }
}

void resend_start_to_lobby_peers() {
    E.start_resend_until = now_us() + 40000000ull;
    E.start_resend_at = 0;
}

/* ---- a console lost before the party began (host migration in the lobby, drop at the begin barrier) ----------------------------------------- */
/* LOBBY / HOSTING: the lobby host is gone.  The lowest console still present becomes the host (every guest picks the same one from the same roster; guests
 * already hold each other's addresses).  New joiners can no longer reach the room (the engine only accepts joins at slot 0), the people in it play on. */
void lobby_host_lost(int gone, int reason) {
    Peer& g = E.pl[gone];
    if (!g.present) return;
    g.present = false; g.gone = true;
    if (E.nconsoles > 0) E.nconsoles--;
    event(MP5NET_EV_PEER_LEFT, gone);
    int nh = -1, others = 0;
    for (int i = 0; i < MAXP; i++) if (E.pl[i].present && !E.pl[i].gone) { if (nh < 0) nh = i; if (i != E.me) others++; }
    if (nh < 0 || others == 0) { end_session(reason == MP5NET_END_TIMEOUT ? MP5NET_END_TIMEOUT : MP5NET_END_HOSTLEFT); return; }
    E.hslot = nh;
    mp5net_log("mp5net: the host (console %d) left the lobby: console %d hosts now", gone, nh);
    for (int i = 0; i < MAXP; i++) if (E.pl[i].present) E.pl[i].last_rx = now_us();
    event(MP5NET_EV_HOST_CHANGED, nh);
    if (nh == E.me) {
        E.host = true;
        if (E.state == MP5NET_LOBBY) set_state(MP5NET_HOSTING);
        broadcast_roster();
    }
}

/* READY (START received, begin barrier pending or about to start): a console is gone before frame 0.  Every survivor treats it as dropped at frame -1: its seats
 * are CPUs from the first frame, the barrier no longer waits for it.  (Everybody sees the same silence / BYE; a digest mismatch catches the rare split view.) */
void lost_before_begin(int slot) {
    Peer& g = E.pl[slot];
    if (!g.present || g.dropped || slot == E.me) return;
    g.dropped = true; g.frozen = true; g.drop_frame = -1; g.gone = true; g.reconnecting = false;
    E.drop_log[slot] = -1;
    E.st.drops++;
    mp5net_log("mp5net: console %d (%s) left before the party began; its seats are CPUs from the first frame", slot, g.name);
    event(MP5NET_EV_PEER_DROPPED, slot);
    int others = 0, nh = -1;
    for (int i = 0; i < MAXP; i++) if (i != E.me && E.pl[i].present && !E.pl[i].dropped) others++;
    for (int i = 0; i < MAXP; i++) if (E.pl[i].present && !E.pl[i].dropped) { nh = i; break; }
    if (slot == E.hslot && nh >= 0) {
        E.hslot = nh;
        event(MP5NET_EV_HOST_CHANGED, nh);
        mp5net_log("mp5net: console %d is the host now", nh);
        if (nh == E.me) { E.host = true; resend_start_to_lobby_peers(); }
    }
    if (others == 0) end_session(MP5NET_END_LEFT);
}

/* rejoiner: ask every console of the party (the acting host answers) until the boundary; every 100 ms before the answer, 500 ms after */
void rejoin_service(uint64_t now) {
    if (now - E.rj.last_req < (E.rj.acked ? 500000ull : 100000ull)) return;
    E.rj.last_req = now;
    for (int i = 0; i < MAXP; i++) {
        Peer& p = E.pl[i];
        if (i == E.me || !p.present) continue;
        uint8_t b[HDR + 4];
        int n = put_hdr(b, P_REJOINREQ, &p);
        wr32(b + n, E.rj.nonce); n += 4;
        tx_to(&p, b, n);
    }
}

void service_peers(uint64_t now) {
    for (int slot = 0; slot < MAXP; slot++) {
        Peer* p = &E.pl[slot];
        if (slot == E.me || !p->present || (p->dropped && E.state != MP5NET_REJOINING)) continue;
        if (E.state != MP5NET_REJOINING) rel_flush(p, now);
        bool idle = now - p->last_tx > 250000;
        if (p->ack_dirty || idle) {
            if (E.state == MP5NET_RUNNING || E.state == MP5NET_RECONNECTING || E.state == MP5NET_READY || E.state == MP5NET_LOBBY ||
                E.state == MP5NET_HOSTING || E.state == MP5NET_REJOINING) {
                send_simple(p, P_PING);
                p->last_ping = now;
            }
        }
        if (E.state == MP5NET_READY) {
            if (now > p->last_rx && now - p->last_rx > 12000000ull && p->last_rx) lost_before_begin(slot);
        } else if (E.state == MP5NET_LOBBY || E.state == MP5NET_HOSTING) {
            if (now > p->last_rx && now - p->last_rx > 12000000ull && p->last_rx) {
                if (E.host && slot != E.me) {
                    mp5net_log("mp5net: lobby console %d timed out", slot);
                    p->present = false; E.nconsoles--;
                    event(MP5NET_EV_PEER_LEFT, slot);
                    broadcast_roster();
                } else if (!E.host && slot == E.hslot) lobby_host_lost(slot, MP5NET_END_TIMEOUT);
            }
        }
    }
}

void service(uint64_t now) {
    if (E.state == MP5NET_JOINING) {
        if (now - E.join_started > 10000000ull) { end_session(MP5NET_END_TIMEOUT); return; }
        if (now - E.pl[0].join_sent > 250000) {
            E.pl[0].join_sent = now;
            uint8_t b[HDR + 2 + MP5NET_NAME_MAX + MP5NET_VERSION_MAX + 4];
            int n = put_hdr(b, P_JOIN, NULL);
            b[n++] = (uint8_t)(E.want_slot >= 0 ? ((E.want_slot + 1) << 4) : 0);
            b[n++] = (uint8_t)E.my_seats;
            memcpy(b + n, E.my_name, MP5NET_NAME_MAX); n += MP5NET_NAME_MAX;
            memset(b + n, 0, MP5NET_VERSION_MAX);
            snprintf((char*)b + n, MP5NET_VERSION_MAX, "%s", E.cfg.version);
            n += MP5NET_VERSION_MAX;
            wr32(b + n, E.cfg.disc_id); n += 4;
            if (E.tx) E.tx->send(E.host_addr, b, (size_t)n);
        }
        return;
    }
    if (E.state == MP5NET_IDLE || E.state == MP5NET_ENDED) return;
    send_beacon(now);
    if (E.state == MP5NET_REJOINING) { rejoin_service(now); service_peers(now); return; }
    if (E.state == MP5NET_READY && E.host && E.start_resend_until && now < E.start_resend_until && now - E.start_resend_at > 1000000ull) {
        E.start_resend_at = now;
        send_start_all();
    }
    service_peers(now);
    if (lockstep_on()) { away_service(now); if (!lockstep_on()) return; }
    drop_service(now);
    fwd_service(now);
    lone_service(now);
}

static volatile int s_slept;   /* set by mp5net_note_sleep from any thread; consumed here on the thread that drives the engine */

void pump() {
    if (!E.tx) return;
    if (__atomic_exchange_n(&s_slept, 0, __ATOMIC_ACQ_REL)) {
        /* A sleep ends a lobby or a session (mp-design.md 4): the sockets died with the radio, the peers have been waiting on our inputs since the suspend and
         * may already be dropping our seats.  Tell them now (best effort) and end with a clear sentence; the save is untouched, rejoin is not in v1. */
        if (lone()) end_session(MP5NET_END_LEFT, false); /* nobody waits for this console: its own party goes on after the sleep, only a rejoin is not possible any more */
        if (E.state != MP5NET_IDLE && E.state != MP5NET_ENDED) {
            mp5net_log("mp5net: console slept in state %d: leaving", (int)E.state);
            send_bye_burst(MP5NET_END_LEFT);
            end_session(MP5NET_END_SLEEP, false);
        }
        return;
    }
    E.tx->service();
    HdnetAddr from;
    uint64_t now = now_us();
    E.pump_late = E.last_pump && now - E.last_pump > 40000;
    E.last_pump = now;
    for (int i = 0; i < 96; i++) {
        int n = E.tx->recv(&from, E.buf, sizeof E.buf);
        if (n < 0) {
            if (lone()) end_session(MP5NET_END_LEFT, false); /* the party of this console alone needs no network */
            else if (E.state == MP5NET_RUNNING || E.state == MP5NET_RECONNECTING || E.state == MP5NET_READY) {
                mp5net_log("mp5net: underlying transport link lost; ending session immediately");
                end_session(MP5NET_END_TIMEOUT, false);
            }
            break;
        }
        if (n == 0) break;
        handle_datagram(from, E.buf, n, now);
    }
    service(now_us());
}

/* ---- input send ------------------------------------------------------------------------------------------------------------- */
void send_inputs_to(Peer* p) {
    int32_t first = p->acked + 1;
    if (first < 0) first = 0;
    if (first > E.written) first = E.written;
    if (E.written < 0) return;
    int count = E.written - first + 1;
    int per = (MAXPKT - HDR - 10 - 12) / (E.my_seats * PADSZ + 1);
    if (count > WINDOW) count = WINDOW;
    if (count > per) count = per;
    if (count < 1) return;
    uint8_t b[MAXPKT + 64];
    int n = put_hdr(b, P_INPUT, p);
    wr32(b + n, (uint32_t)(E.frame < 0 ? 0 : E.frame)); n += 4;
    wr32(b + n, (uint32_t)first); n += 4;
    b[n++] = (uint8_t)count;
    b[n++] = (uint8_t)E.my_seats;
    const Mp5Pad(*ring)[SEATS] = E.pl[E.me].ring;
    for (int i = 0; i < count; i++)
        for (int s = 0; s < E.my_seats; s++) { pad_put(b + n, ring[(first + i) & (RING - 1)][s]); n += PADSZ; }
    wr32(b + n, (uint32_t)p->have); n += 4;
    wr32(b + n, (uint32_t)E.last_ck_frame); n += 4;
    wr32(b + n, E.last_ck); n += 4;
    for (int i = 0; i < count; i++) b[n++] = E.pl[E.me].ctl[(first + i) & (RING - 1)];
    if (p->tx_hi >= first) E.st.resent += (uint32_t)((p->tx_hi < first + count - 1 ? p->tx_hi : first + count - 1) - first + 1);
    if (first + count - 1 > p->tx_hi) p->tx_hi = first + count - 1;
    tx_to(p, b, n);
}

void send_inputs() {
    for (int i = 0; i < MAXP; i++)
        if (i != E.me && E.pl[i].present && !E.pl[i].dropped && !E.pl[i].leaving) send_inputs_to(&E.pl[i]);
}

/* ---- lockstep ----------------------------------------------------------------------------------------------------------------- */
bool avail(Peer* p, int32_t f) { return (f <= p->have && !(p->frozen && !p->dropped && f > p->cap)) || (p->dropped && f > p->drop_frame); }

bool stall_ui(uint64_t t0, uint64_t now) {
    int ms = (int)((now - t0) / 1000);
    E.stalled_ms_cur = ms;
    if (ms >= 40 && now - E.stall_cb_at > 16000 && E.cb.on_stall && !E.in_stall_cb) {
        E.stall_cb_at = now;
        E.in_stall_cb = true;
        E.cb.on_stall(ms, E.cb.ud);
        E.in_stall_cb = false;
        return true;
    }
    return false;
}

/* N10: everybody has waited for frame f for as long as a silent console is given.  Who holds the party up?  Consoles that send no input packets at all; else the one that is
 * furthest behind (of two that cannot hear each other: the higher one). */
void find_stuck(int32_t f, uint64_t now) {
    uint8_t mute = 0; int low = -1;
    for (int i = 0; i < MAXP; i++) {
        if (i == E.me || !alive(i) || avail(&E.pl[i], f)) continue;
        if (now - E.pl[i].last_input > 1500000ull) mute |= (uint8_t)(1u << i);
        if (low < 0 || E.pl[i].rframe <= E.pl[low].rframe) low = i;
    }
    const uint8_t m = mute ? mute : low >= 0 ? (uint8_t)(1u << low) : 0;
    if (m & ~E.stuck) mp5net_log("mp5net: console(s) %x are there but do not go on at frame %d: leaving them out", m, f);
    E.stuck |= m;
}

/* somebody is silent, or a drop is being agreed */
bool drop_near(uint64_t now) {
    if (E.q.active) return true;
    for (int i = 0; i < MAXP; i++) if (i != E.me && alive(i) && (E.pl[i].leaving || E.pl[i].frozen || silent(i, now))) return true;
    return false;
}

/* Wait (bounded) until every input of frame f is here. False: the session ended while waiting. */
bool wait_frame(int32_t f) {
    uint64_t t0 = now_us(), since = t0;
    uint32_t drops = E.st.drops;
    uint64_t last_send = 0;
    bool waited = false;
    int tr_loops = 0;
    const uint64_t drop_us = (uint64_t)E.drop_ms * 1000ull, limit = drop_us * 2 + 40000000ull;
    E.stuck = 0;
    for (;;) {
        pump();
        if (E.state == MP5NET_ENDED) return false;
        int missing = -1;
        for (int i = 0; i < MAXP; i++)
            if (i != E.me && E.pl[i].present && !avail(&E.pl[i], f)) { missing = i; break; }
        if (missing < 0) break;
        uint64_t now = now_us();
        E.wait_for = missing;
        if (!waited) { waited = true; E.st.stalls++; }
        if (now - last_send > 8000) {
            last_send = now;
            send_inputs();
        }
        Peer* mp = &E.pl[missing];
        if (mp->finished && now - t0 > 1500000ull) { /* it ended its session cleanly: the party is over there */
            /* for everybody?  One console's word does not end the party of the others: alone with it, it left */
            bool all = true;
            for (int i = 0; i < MAXP; i++) if (i != E.me && alive(i)) all = false;
            if (all) {   /* (they are gone: this console is the acting host of what is left, N14) */
                for (int i = 0; i < MAXP; i++) if (i != E.me) E.pl[i].gone = true;
                end_session(MP5NET_END_FINISHED, false); return false;
            }
            mp->finished = false; mp->leaving = true;
        }
        /* A console was just dropped, or is about to be: the others may lack its last frames (they are fetched from who has them once it is out) and stand still for
         * that reason, not their own.  Without this a console that died took another one with it. */
        if (E.st.drops != drops) { drops = E.st.drops; since = now; }
        if (now - since >= drop_us && !silent(missing, now) && !drop_near(now)) find_stuck(f, now);
        uint64_t quiet = now - (mp->last_rx ? mp->last_rx : t0);
        if (quiet > 1500000ull && !mp->reconnecting && !mp->dropped) {
            mp->reconnecting = true;
            mp5net_log("mp5net: console %d silent for %d ms, waiting (it becomes a CPU after %d ms)", missing, (int)(quiet / 1000), E.drop_ms);
            event(MP5NET_EV_RECONNECTING, missing);
            if (E.state == MP5NET_RUNNING) set_state(MP5NET_RECONNECTING);
        }
        if (now - t0 > limit) {
            mp5net_log("mp5net: gave up waiting for console %d at frame %d (%d ms)", missing, f, (int)((now - t0) / 1000));
            end_session(MP5NET_END_TIMEOUT, true);
            return false;
        }
        stall_ui(t0, now);
        hdnet_sleep_us(400);
        tr_loops++;
    }
    E.wait_for = -1; E.stuck = 0;
    if (waited) {
        uint64_t now = now_us();
        uint32_t ms = (uint32_t)((now - t0) / 1000);
        { static int tr = -1; static uint64_t tr_at; if (tr < 0) { const char* e = MP5_TEST_ENV("MP5_NET_TRACE"); tr = e && *e == '1'; }
          if (tr && ms > 30 && now - tr_at > 900000ull) { tr_at = now; for (int i = 0; i < MAXP; i++) if (i != E.me && E.pl[i].present) mp5net_log("mp5net: [stall] frame %d for %u ms, %d rounds, delay %d; from %d: packets %u, has up to %d, it has ours up to %d, we wrote %d, last heard %u us ago", f, ms, tr_loops, E.delay, i, E.pl[i].pk_total, E.pl[i].have, E.pl[i].acked, E.written, (unsigned)(now - E.pl[i].last_rx)); } }
        E.st.stall_ms += ms;
        if (ms > E.st.max_stall_ms) E.st.max_stall_ms = ms;
        if (ms > 500) E.last_stall_end = now;
    }
    return true;
}

bool pads_idle(const Mp5Pad* p, int n) {
    for (int i = 0; i < n; i++)
        if (p[i].button || p[i].sx || p[i].sy || p[i].cx || p[i].cy || p[i].lt || p[i].rt) return false;
    return true;
}

void adapt_delay(const Mp5Pad* cur) {
    int want;
    int s = E.cfg.delay;
    if (s > 0) want = setting_to_delay(s);
    else want = auto_delay();
    if (want > E.delay) {
        E.delay = want;
        E.delay_stable = 0;
        mp5net_log("mp5net: input delay up to %d (rtt %.0f ms, jitter %.1f ms)", E.delay, worst_rtt(), worst_jit());
        event(MP5NET_EV_DELAY, E.delay);
        if (E.delay_hist_n < 8) E.delay_hist[E.delay_hist_n++] = (E.frame << 4) | E.delay;
    } else if (want < E.delay) {
        if (++E.delay_stable >= (s > 0 ? 1 : want <= E.delay - 3 ? 60 : 300) && pads_idle(cur, E.my_seats)) {
            E.delay--;
            E.delay_stable = 0;
            mp5net_log("mp5net: input delay down to %d", E.delay);
            event(MP5NET_EV_DELAY, E.delay);
            if (E.delay_hist_n < 8) E.delay_hist[E.delay_hist_n++] = (E.frame << 4) | E.delay;
        }
    } else E.delay_stable = 0;
}

void reset_peer(Peer* p) { new (p) Peer(); }

void reset_session() {
    for (int i = 0; i < MAXP; i++) reset_peer(&E.pl[i]);
    E.me = -1; E.host = false; E.hslot = 0; E.nconsoles = 0; E.seed = 0; E.epoch = 0; E.session = 0; E.end_reason = 0; E.end_text[0] = 0;
    E.start_resend_until = 0; E.start_resend_at = 0;
    E.app_n = 0;
    { bool en = E.rs.enabled; E.rs.~Resync(); new (&E.rs) Resync(); E.rs.enabled = en; }
    E.wait_for = -1;
    E.rj = Rejoin();
    E.block_len = E.block_got = 0; E.block_ok = false;
    for (int k = 0; k < SEATS; k++) E.seat_console[k] = -1;
    stream_reset();
    memset(&E.st, 0, sizeof E.st);
    E.delay_hist_n = 0;
    E.delay = 3;
    E.delay_stable = 0;
    E.stall_cb_at = 0; E.last_stall_end = 0;
}

uint32_t random_session() {
    uint32_t v = 0;
    if (NpNet::SystemRandom(0, &v, sizeof v) && v != 0) return v;
    uint64_t t = now_us();
    v = (uint32_t)(t ^ (t >> 32) ^ ((uintptr_t)&E >> 4) * 2654435761u);
    v ^= v << 13; v ^= v >> 17; v ^= v << 5;
    return v ? v : 1;
}

void hex8(char* o, uint32_t v) { static const char h[] = "0123456789abcdef"; for (int i = 7; i >= 0; i--) { o[i] = h[v & 15]; v >>= 4; } o[8] = 0; }

} // namespace

/* ======================================================================================================================== */
/* for the link watch (vendor/vlink/vlink_vita.cpp): a party is being played */
extern "C" int mp5net_party_running(void) { return E.up && (E.state == MP5NET_RUNNING || E.state == MP5NET_RECONNECTING); }

extern "C" {

int mp5net_init(const Mp5netConfig* cfg, const Mp5netCallbacks* cb) {
    if (E.up) mp5net_shutdown();
    __atomic_store_n(&s_slept, 0, __ATOMIC_RELEASE);   /* A5: a sleep before this session says nothing about it (pump() only looks at the flag while the link is open) */
    E.cfg = *cfg;
    if (cb) E.cb = *cb; else memset(&E.cb, 0, sizeof E.cb);
    memset(E.my_name, 0, sizeof E.my_name);
    { char nm[MP5NET_NAME_MAX]; memset(nm, 0, sizeof nm); snprintf(nm, sizeof nm, "%s", cfg->name && cfg->name[0] ? cfg->name : "Player"); clean_name(E.my_name, nm); }
    E.cfg.version[MP5NET_VERSION_MAX - 1] = 0;
    E.port = cfg->port ? cfg->port : (uint16_t)MP5NET_PORT;
    E.tx = cfg->transport == HDNET_TX_VLINK ? hdnet_tx_vlink_create() : hdnet_tx_udp_create();
    if (!E.tx) return -2;
    if (!cfg->no_auth && !E.tx->authenticated() && !MP5_TEST_ENV("MP5NET_NOAUTH")) E.tx = hdnet_tx_auth_wrap(E.tx);
    E.tx->set_fingerprint(cfg->fingerprint);
    if (!E.tx->open(E.port)) { delete E.tx; E.tx = NULL; return -1; }
    E.port = E.tx->local_port();
    E.max_consoles = cfg->max_consoles >= 2 && cfg->max_consoles <= MAXP ? cfg->max_consoles : 2;
    E.my_seats = cfg->local_seats >= 1 && cfg->local_seats <= SEATS ? cfg->local_seats : 1;
    E.drop_ms = cfg->drop_ms > 0 ? cfg->drop_ms : 20000;
    reset_session();
#ifdef MP5NET_TESTHOOKS
    if (const char* dv = getenv("MP5NET_TEST_DEAF")) { int a = -1, b = 0; if (sscanf(dv, "%d:%d", &a, &b) == 2) { E.deaf_slot = a; E.deaf_from = b; } }
#endif
    E.state = MP5NET_IDLE;
    E.up = true;
    mp5net_log("mp5net: up on %s port %u as '%s' (%d seat%s, fingerprint %08x, version %s)", E.tx->name(), E.port, E.my_name, E.my_seats,
               E.my_seats == 1 ? "" : "s", cfg->fingerprint, E.cfg.version);
    return 0;
}

void mp5net_shutdown(void) {
    if (!E.up) return;
    if (E.state != MP5NET_IDLE && E.state != MP5NET_ENDED) mp5net_leave();
    if (E.tx) { E.tx->close(); delete E.tx; E.tx = NULL; }
    E.up = false;
}

void mp5net_poll(void) {
    if (!E.up) return;
    pump();
}

void mp5net_set_passcode(const char* code) { hdnet_set_passcode(code); }

int mp5net_host(void) {
    if (!E.up) return -1;
    reset_session();
    E.host = true; E.me = 0;
    E.session = random_session();
    E.state = MP5NET_HOSTING;
    Peer& h = E.pl[0];
    h.present = true;
    h.nseats = E.my_seats;
    snprintf(h.name, MP5NET_NAME_MAX, "%s", E.my_name);
    h.addr.ip = 0; h.addr.port = E.port;
    E.nconsoles = 1;
    event(MP5NET_EV_STATE, (int)E.state);
    mp5net_log("mp5net: hosting (session %08x, up to %d consoles)", E.session, E.max_consoles);
    return 0;
}

int mp5net_join_slot(const HdnetAddr* host, int want_slot) {
    if (!E.up || !host) return -1;
    reset_session();
    E.want_slot = want_slot >= 1 && want_slot < MAXP ? want_slot : -1;
    E.host = false;
    E.host_addr = *host;
    E.pl[0].addr = *host;
    E.state = MP5NET_JOINING;
    E.join_started = now_us();
    E.pl[0].join_sent = 0;
    event(MP5NET_EV_STATE, (int)E.state);
    mp5net_log("mp5net: joining %u.%u.%u.%u:%u", host->ip >> 24, (host->ip >> 16) & 255, (host->ip >> 8) & 255, host->ip & 255, host->port);
    pump();
    return 0;
}

int mp5net_join(const HdnetAddr* host) { return mp5net_join_slot(host, -1); }

int mp5net_host_start(uint32_t seed, uint64_t epoch, const void* block, int block_len) {
    if (!E.up || !E.host || E.state != MP5NET_HOSTING) return -1;
    if (block_len < 0 || block_len > MP5NET_BLOCK_MAX || (block_len > 0 && !block)) return -3;
    int n = 0;
    for (int i = 0; i < MAXP; i++) if (E.pl[i].present) n++;
    if (n < 2) return -2;
    E.nconsoles = n;
    E.seed = seed;
    E.epoch = epoch;
    stream_reset();
    compute_seats();
    E.round++;
    if (block_len) memcpy(E.block, block, (size_t)block_len);
    E.block_len = block_len; E.block_got = block_len; E.block_ok = true;
    Sha256 sh; sh.init(); sh.update(E.block, (size_t)block_len); sh.final(E.block_sha);
    send_start_all();
    set_state(MP5NET_READY);
    event(MP5NET_EV_START, 0);
    mp5net_log("mp5net: START sent (seed %08x, %d consoles, block %d bytes)", seed, n, block_len);
    pump();
    return 0;
}

int mp5net_begin(void) {
    if (!E.up || E.state != MP5NET_READY) return -1;
    uint64_t t0 = now_us();
    E.delay = E.cfg.delay > 0 ? setting_to_delay(E.cfg.delay) : auto_delay();
    E.delay_stable = 0;
    Mp5Pad neutral;
    memset(&neutral, 0, sizeof neutral);
    Peer& self = E.pl[E.me];
    for (int w = 0; w < E.delay; w++) { self.ctl[w] = 0; for (int s = 0; s < SEATS; s++) self.ring[w][s] = neutral; }
    E.written = E.delay - 1;
    self.begin_round = E.round;
    uint8_t br = E.round;
    rel_all(R_BEGIN, &br, 1);
    uint64_t last = 0;
    for (;;) {
        pump();
        if (E.state == MP5NET_ENDED) return -2;
        bool all = true;
        for (int i = 0; i < MAXP; i++)
            if (E.pl[i].present && !E.pl[i].gone && E.pl[i].begin_round != E.round) all = false;
        if (all) break;
        uint64_t now = now_us();
        if (now - t0 > 40000000ull) {
            for (int i = 0; i < MAXP; i++)
                if (E.pl[i].present) mp5net_log("mp5net: begin barrier: console %d begin_round=%d queued=%d tx_seq=%u rx_expect=%u last_rx %d ms ago", i,
                    E.pl[i].begin_round, E.pl[i].qn, E.pl[i].tx_seq, E.pl[i].rx_expect, (int)((now - E.pl[i].last_rx) / 1000));
            end_session(MP5NET_END_TIMEOUT, true);
            return -3;
        }
        if (now - last > 8000) { last = now; for (int i = 0; i < MAXP; i++) if (i != E.me && E.pl[i].present) rel_flush(&E.pl[i], now); }
        stall_ui(t0, now);
        hdnet_sleep_us(500);
    }
    E.frame = 0;
    E.begin_us = now_us();
    E.last_ck_frame = -1;
    for (int i = 0; i < MAXP; i++) if (E.pl[i].present) E.pl[i].last_rx = E.pl[i].last_input = E.begin_us; /* silence is counted from here */
    E.acting_prev = acting_host();
    set_state(MP5NET_RUNNING);
    mp5net_log("mp5net: lockstep begins (delay %d, %d consoles, seed %08x, I am console %d, seats %d-%d)", E.delay, E.nconsoles, E.seed, E.me,
               self.first_seat, self.first_seat + self.nseats - 1);
    return 0;
}

void mp5net_finish(void) {
    if (!E.up || !lockstep_on()) return;
    uint64_t t0 = now_us();
    for (;;) {
        pump();
        if (E.state == MP5NET_ENDED) return;
        bool all = true;
        for (int i = 0; i < MAXP; i++) {
            Peer& p = E.pl[i];
            if (i == E.me || !p.present || p.dropped || p.leaving || p.finished) continue;
            if (p.acked < E.frame - 1 && now_us() - p.last_rx < 1500000ull) all = false;
        }
        if (all || now_us() - t0 > 1500000ull) break;
        send_inputs();
        stall_ui(t0, now_us());
        hdnet_sleep_us(500);
    }
    send_bye_burst(MP5NET_END_FINISHED);
    E.end_reason = MP5NET_END_FINISHED;
    set_end_text(MP5NET_END_FINISHED);
    set_state(MP5NET_ENDED);
}

void mp5net_note_sleep(void) { __atomic_store_n(&s_slept, 1, __ATOMIC_RELEASE); }

void mp5net_leave(void) {
    if (!E.up) return;
    if (E.state == MP5NET_IDLE || E.state == MP5NET_ENDED) return;
    send_bye_burst(MP5NET_END_LEFT);
    end_session(MP5NET_END_CANCELLED, false);
}

void mp5net_kick(int slot) {
    if (!E.up || !E.host || E.state != MP5NET_HOSTING) return;
    if (!is_console(slot) || slot == 0 || !E.pl[slot].present) return;
    Peer* p = &E.pl[slot];
    rel_send(p, R_KICK, NULL, 0);
    rel_flush(p, now_us());
    p->present = false;
    E.nconsoles--;
    broadcast_roster();
    event(MP5NET_EV_PEER_LEFT, slot);
}

void mp5net_reset(void) {
    if (!E.up) return;
    reset_session();
    E.state = MP5NET_IDLE;
}

Mp5netState mp5net_state(void) { return E.state; }
int mp5net_end_reason(void) { return E.end_reason; }
const char* mp5net_end_text(void) { return E.end_text; }
int mp5net_my_slot(void) { return E.me; }
int mp5net_console_count(void) {
    int n = 0;
    for (int i = 0; i < MAXP; i++) if (E.pl[i].present) n++;
    return n;
}
int mp5net_acting_host(void) { return acting_host(); }
bool mp5net_is_acting_host(void) { return E.me >= 0 && acting_host() == E.me; }
uint32_t mp5net_seed(void) { return E.seed; }
uint64_t mp5net_epoch(void) { return E.epoch; }
const uint8_t* mp5net_block(int* len) {
    if (len) *len = E.block_ok ? E.block_len : 0;
    return E.block_ok ? E.block : NULL;
}
int32_t mp5net_frame(void) { return lockstep_on() ? E.frame : -1; }
int mp5net_local_seats(void) { return E.my_seats; }
int mp5net_local_first_seat(void) { return E.me >= 0 ? E.pl[E.me].first_seat : -1; }
int mp5net_seat_console(int seat) { return seat >= 0 && seat < SEATS ? E.seat_console[seat] : -1; }
int32_t mp5net_drop_frame(int c) { return is_console(c) && E.pl[c].dropped ? E.pl[c].drop_frame : -1; }

int mp5net_console_info(int slot, Mp5netConsoleInfo* out) {
    memset(out, 0, sizeof *out);
    out->first_seat = -1;
    if (!is_console(slot) || !E.pl[slot].present) return 0;
    Peer* p = &E.pl[slot];
    out->present = 1; out->slot = slot;
    out->connected = (slot == E.me) || (now_us() - p->last_rx < 1000000ull);
    out->dropped = p->dropped; out->leaving = p->leaving;
    out->nseats = p->nseats; out->first_seat = p->first_seat;
    memcpy(out->name, p->name, MP5NET_NAME_MAX);
    out->addr = p->addr;
    out->rtt_ms = p->rtt < 0 ? -1 : (int)(p->rtt + 0.5);
    out->jitter_ms = (int)(p->jit + 0.5);
    out->loss_permille = p->loss_permille;
    out->path_kind = E.tx ? E.tx->path_kind(p->addr) : 0;
    return 1;
}

void mp5net_stats(Mp5netStats* o) {
    Mp5netStats s = E.st;
    s.delay_setting = E.cfg.delay;
    s.delay_frames = E.delay;
    double r = worst_rtt();
    s.rtt_ms = r < 0 ? -1 : (int)(r + 0.5);
    s.jitter_ms = (int)(worst_jit() + 0.5);
    s.loss_permille = worst_loss();
    s.frame = lockstep_on() ? E.frame : -1;
    uint64_t now = now_us();
    int q = 0;
    if (E.state == MP5NET_RECONNECTING) q = 3;
    else if (E.last_stall_end && now - E.last_stall_end < 2000000ull) q = 2;
    else if (s.loss_permille > 20 || s.jitter_ms > 30 || (E.stalled_ms_cur > 100 && now - E.stall_cb_at < 1000000ull)) q = 1;
    s.quality = q;
    s.lead_x100 = (int)(lead_max() * 100.0);
    *o = s;
}

void mp5net_set_delay(int setting) { E.cfg.delay = setting; }

bool mp5net_lockstep(void) { return E.up && lockstep_on(); }

bool mp5net_tick_begin(const Mp5Pad local[4], Mp5Pad out[4], uint8_t seat_state[4]) {
    Mp5Pad neutral;
    memset(&neutral, 0, sizeof neutral);
    for (int i = 0; i < SEATS; i++) { out[i] = neutral; seat_state[i] = MP5NET_SEAT_CPU; }
    if (!mp5net_lockstep()) return false;
    int32_t f = E.frame;
    pump();
    if (E.state == MP5NET_ENDED) return false;
    adapt_delay(local);
    Peer& self = E.pl[E.me];
    for (int32_t w = E.written + 1; w <= f + E.delay; w++) {
        for (int s = 0; s < SEATS; s++) self.ring[w & (RING - 1)][s] = s < E.my_seats ? local[s] : neutral;
        self.ctl[w & (RING - 1)] = host_order(w, now_us());
        E.written = w;
    }
    send_inputs();
    if (!wait_frame(f)) return false;
    apply_order(f);
    for (int s = 0; s < SEATS; s++) {
        int c = E.seat_console[s];
        if (c < 0) continue;
        Peer& p = E.pl[c];
        int local_idx = s - p.first_seat;
        if (c == E.me || !p.dropped || f <= p.drop_frame) {
            out[s] = p.ring[f & (RING - 1)][local_idx];
            seat_state[s] = MP5NET_SEAT_HUMAN;
        } else {
            seat_state[s] = f == p.drop_frame + 1 ? MP5NET_SEAT_TAKEOVER : MP5NET_SEAT_CPU;
        }
    }
    return true;
}

void mp5net_tick_checksum(int32_t frame, uint32_t ck) {
    int idx = frame & (CKN - 1);
    E.my_ck[idx] = ck; E.my_ckf[idx] = frame;
    E.last_ck_frame = frame; E.last_ck = ck;
    mp5net_ck_log(frame, ck);   /* before the comparison: the log has the frame that differs too */
    ck_compare(E.me, frame, ck);
    /* No turn boundary (Mini-Game mode): nothing can be repaired.  After a second, when every console's digests are in, the wrong side leaves; the others play on. */
    if (!E.rs.enabled && E.desync_frame >= 0 && frame - E.desync_frame >= 60 && lockstep_on() && !on_right_side()) end_session(MP5NET_END_DESYNC, true);
}

void mp5net_tick_end(void) {
    if (!mp5net_lockstep()) return;
    E.frame++;
}


/* ---- the turn boundary: the wait ------------------------------------------------------------------------------------------------------------ */
void mp5net_resync_enable(bool on) { E.rs.enabled = on; }
void mp5net_resync_set_check(int (*check)(const void*, int)) { E.check = check; }
bool mp5net_resync_pending(void) { return E.up && lockstep_on() && E.rs.enabled && (E.rs.heal || rejoin_mask()); }
bool mp5net_resync_waiting(void) { return E.rs.waiting; }
int mp5net_resync_count(void) { return E.rs.count; }
int mp5net_resync_fails(void) { return E.rs.fails; }
int mp5net_waiting_for(void) { return E.wait_for; }
void mp5net_resync_give_up(void) { end_session(MP5NET_END_DESYNC, true); }
void mp5net_resync_request(void) { if (E.up && E.rs.enabled && lockstep_on()) E.rs.heal = true; }   /* tests only: this console alone */

namespace {
/* keep the other consoles' lockstep moving while this console waits at the boundary: neutral pads for frames they still need from us */
void rs_ghost_feed(uint64_t now) {
    static uint64_t last;
    if (E.state == MP5NET_REJOINING || rs_deciding() || (now - last < 4000 && now >= last)) return;
    last = now;
    int32_t want = E.written;
    for (int i = 0; i < MAXP; i++)
        if (i != E.me && E.pl[i].present && !E.pl[i].dropped && E.pl[i].rframe + E.delay + 4 > want) want = E.pl[i].rframe + E.delay + 4;
    /* no further than the ring holds of what somebody still has to receive (not from this console's own frame on: it stands still here) */
    int32_t floor = INT32_MAX;
    for (int i = 0; i < MAXP; i++)
        if (i != E.me && alive(i) && !rs_ready(i, now) && E.pl[i].acked < floor) floor = E.pl[i].acked;
    if (floor == INT32_MAX || floor < E.frame) floor = E.frame;
    if (want > floor + RING - 32) want = floor + RING - 32;
    Mp5Pad neutral;
    memset(&neutral, 0, sizeof neutral);
    Peer& self = E.pl[E.me];
    for (int32_t w = E.written + 1; w <= want; w++) {
        for (int s = 0; s < SEATS; s++) self.ring[w & (RING - 1)][s] = neutral;
        self.ctl[w & (RING - 1)] = 0;
        E.written = w;
    }
    send_inputs();
}

/* May console `s` decide here?  Everybody below it is out, silent, or has stood in the way for more than half a minute (one after the other, so that never two lead). */
bool rs_leads(int s, uint64_t now) {
    int rank = 0;
    for (int j = 0; j < s; j++) {
        if (!E.pl[j].present || E.pl[j].dropped || E.pl[j].finished || E.pl[j].leaving || E.pl[j].gone) continue;
        if (j != E.me && silent(j, now)) continue;
        if (now - E.rs.since < 35000000ull + 15000000ull * (uint64_t)rank++) return false;
    }
    return true;
}
/* the console that made decision `num` cannot speak for it any more */
bool rs_maker_quiet(uint8_t num, uint64_t now) { const int o = num & 3; return o == E.me || !alive(o) || E.pl[o].leaving || silent(o, now); }
bool rs_usable(const uint8_t* d, int len) { return !E.check || E.check(d, len) == 0; }

void rs_new_number() {
    uint8_t n = (uint8_t)(E.rs.top + 1);
    while ((n & 3) != E.me) n++;
    if (rs_rel(n) > 100) { mp5net_log("mp5net: no decision at the turn boundary after %d numbers", (int)rs_rel(n)); end_session(MP5NET_END_TIMEOUT, true); return; }
    E.rs.top = n;
    E.rs.lead = n; E.rs.lead_ok = true; E.rs.proposed = false;
    E.rs.prom = n; E.rs.prom_ok = true; E.rs.prom_to = E.me;
    E.rs.lead_at = now_us(); E.rs.kick = true;
}

/* the board data of the new epoch: what most of the consoles that finished their turn have; the leader's when no other has more votes.  Only when nobody finished it (they
 * dropped out meanwhile): the state of one that did not. */
int rs_source() {
    for (int skipped = 0; skipped < 2; skipped++) {
        int best = -1, votes = 0;
        for (int k = 0; k < MAXP; k++) {
            const int i = (E.me + k) % MAXP;   /* the leader first */
            auto has = [&](int c) { return c == E.me ? E.rs.mine.len > 0 && E.rs.skip == (skipped != 0) : rs_survivor(c) && E.rs.p[c].d.len > 0 && !(E.rs.p[c].flags & RS_LEAD) && !(E.rs.p[c].flags & RS_SKIP) == !skipped; };
            auto data = [&](int c) -> const RsDecision& { return c == E.me ? E.rs.mine : E.rs.p[c].d; };
            if (!has(i) || !rs_usable(data(i).data, data(i).len)) continue;
            int v = 0;
            for (int c = 0; c < MAXP; c++) if (has(c) && data(c).len == data(i).len && !memcmp(data(c).data, data(i).data, (size_t)data(i).len)) v++;
            if (v > votes) { votes = v; best = i; }
        }
        if (best >= 0) return best;
    }
    return -1;
}

/* Console `s` says that decision `num` was carried out, and this console does not hold it.  Can that be?  (docs/REVIEW-NET-1224.md A1: one guest's word was enough to give
 * everybody its board data.)  A decision that does not drop a console is made only after that console promised its number.  A console that comes back promises nothing: for it
 * every other console it hears must have gone on to that number too (the epoch in their packets). */
bool rs_can_be_done(int s, uint8_t num, uint64_t now) {
    if (E.state != MP5NET_REJOINING) return E.rs.promised[num >> 3] >> (num & 7) & 1;
    for (int i = 0; i < MAXP; i++) if (i != E.me && i != s && alive(i) && !silent(i, now) && E.pl[i].last_epoch != num) return false;
    return true;
}
void rs_hold(const RsDecision& d) { E.rs.ack = d; E.rs.ack.valid = true; E.rs.kick = true; }

/* One step of the wait.  The decision to carry out now, or NULL. */
const RsDecision* rs_step(uint64_t now) {
    const bool back = E.state == MP5NET_REJOINING;
    const uint8_t mebit = (uint8_t)(1u << E.me);
    /* carried out elsewhere: it is final.  Taken from the console that made it; from another one only when that one cannot tell any more. */
    for (int s = 0; s < MAXP; s++) {
        const RsPeer& r = E.rs.p[s];
        if (s == E.me || !rs_fresh(s, now) || !(r.flags & RS_DONE) || !r.d.valid || (r.d.drop & mebit) || (back && !(r.d.back & mebit))) continue;
        if (s != (r.d.num & 3) && !rs_maker_quiet(r.d.num, now)) continue;
        if (E.rs.ack.valid && E.rs.ack.num == r.d.num) return &E.rs.ack;
        if (!rs_can_be_done(s, r.d.num, now)) continue;
        if (rs_usable(r.d.data, r.d.len)) return &r.d;
    }
    /* somebody leads */
    for (int s = 0; s < MAXP; s++) {
        const RsPeer& r = E.rs.p[s];
        if (s == E.me || !rs_fresh(s, now) || !(r.flags & RS_LEAD) || (r.lead & 3) != s) continue;
        if (back) {   /* (this console knows little of the others: the lowest one that leads) */
            if ((r.flags & RS_PROP) && r.d.valid && (r.d.back & mebit) && !(E.rs.ack.valid && E.rs.ack.num == r.d.num) && rs_usable(r.d.data, r.d.len)) rs_hold(r.d);
            break;
        }
        if (!rs_leads(s, now)) continue;
        if (!E.rs.prom_ok || rs_rel(r.lead) > rs_rel(E.rs.prom)) { E.rs.prom = r.lead; E.rs.prom_ok = true; E.rs.prom_to = s; E.rs.lead_ok = false; E.rs.kick = true; E.rs.promised[r.lead >> 3] |= (uint8_t)(1u << (r.lead & 7)); }
        if ((r.flags & RS_PROP) && r.d.valid && r.d.num == r.lead && r.lead == E.rs.prom && E.rs.prom_to == s && !(r.d.drop & mebit)
            && !(E.rs.ack.valid && E.rs.ack.num == r.d.num) && rs_usable(r.d.data, r.d.len)) rs_hold(r.d);
        break;
    }
    if (back) return NULL;
    if (!rs_leads(E.me, now)) { E.rs.lead_ok = false; return NULL; }

    /* this console leads: is everybody there? */
    const uint64_t drop_us = (uint64_t)E.drop_ms * 1000ull;
    bool all = true;
    for (int i = 0; i < MAXP; i++) {
        if (!rs_survivor(i) || rs_ready(i, now) || (E.rs.prom_ok && silent(i, now))) continue;
        if (now - E.rs.since > drop_us + 2000000ull) { mp5net_log("mp5net: console %d did not reach the turn boundary: going on without it", i); E.rs.out |= (uint8_t)(1u << i); E.rs.lead_ok = false; continue; }
        E.wait_for = i; all = false;
    }
    if (!all) return NULL;
    for (int i = 0; i < MAXP; i++) if (rs_survivor(i) && silent(i, now, drop_us)) { E.rs.out |= (uint8_t)(1u << i); E.rs.lead_ok = false; }
    if (!E.rs.all_at) E.rs.all_at = now;
    /* the consoles that want back in: ordered ones get ten seconds, three when they stopped asking */
    if (!E.rs.proposed)
        for (int x = 0; x < MAXP; x++) {
            Peer& p = E.pl[x];
            if (x == E.me || !p.rejoin || (E.rs.late >> x & 1)) continue;
            bool in = rs_ready(x, now) && (E.rs.p[x].flags & RS_REJOIN);
            for (int i = 0; in && i < MAXP; i++) if (rs_survivor(i) && !(E.rs.p[i].heard >> x & 1)) in = false;   /* everybody has to reach it */
            if (in) continue;
            if (now - E.rs.all_at < (now - p.ask_at > 3000000ull ? 3000000ull : 10000000ull)) { E.wait_for = x; return NULL; }
            E.rs.late |= (uint8_t)(1u << x);
        }
    if (!E.rs.lead_ok) { rs_new_number(); return NULL; }
    for (int i = 0; i < MAXP; i++)   /* somebody follows a higher number (it did not hear this console for a while): take a higher one */
        if (rs_survivor(i) && rs_fresh(i, now) && (E.rs.p[i].flags & RS_PROM) && rs_rel(E.rs.p[i].prom) > rs_rel(E.rs.lead)) { rs_new_number(); return NULL; }

    if (!E.rs.proposed) {
        /* promises */
        bool heard_all = true, quiet = false;
        for (int i = 0; i < MAXP; i++) {
            if (!rs_survivor(i)) continue;
            if (silent(i, now)) { quiet = true; continue; }
            if (rs_fresh(i, now) && (E.rs.p[i].flags & RS_PROM) && E.rs.p[i].prom == E.rs.lead) continue;
            if (now - E.rs.lead_at > 10000000ull) { mp5net_log("mp5net: console %d does not follow at the turn boundary: going on without it", i); E.rs.out |= (uint8_t)(1u << i); E.rs.lead_ok = false; return NULL; }
            E.wait_for = i; heard_all = false;
        }
        if (!heard_all) return NULL;
        /* a decision that everybody here holds may have been carried out by a console that is gone: it stands */
        if (E.rs.ack.valid) {
            bool held = true;
            for (int i = 0; i < MAXP; i++) if (rs_survivor(i) && !silent(i, now) && !((E.rs.p[i].flags & RS_ACK) && E.rs.p[i].ack == E.rs.ack.num)) held = false;
            if (held && !(E.rs.ack.drop & mebit)) return &E.rs.ack;
        }
        if (quiet) { for (int i = 0; i < MAXP; i++) if (rs_survivor(i) && silent(i, now)) E.wait_for = i; return NULL; }   /* it comes back, or it is out after drop_ms */
        const int src = rs_source();
        if (src < 0) {
            if (now - E.rs.lead_at > 10000000ull) { mp5net_log("mp5net: nobody has board data to go on with"); end_session(MP5NET_END_DESYNC, true); }
            return NULL;
        }
        RsDecision d;
        d.num = E.rs.lead;
        for (int x = 0; x < MAXP; x++) {
            if (x == E.me || !E.pl[x].present || rs_survivor(x)) continue;
            bool in = E.pl[x].dropped && !(E.rs.late >> x & 1) && rs_ready(x, now) && (E.rs.p[x].flags & RS_REJOIN);
            for (int i = 0; in && i < MAXP; i++) if (rs_survivor(i) && !(E.rs.p[i].heard >> x & 1)) in = false;
            if (in) d.back |= (uint8_t)(1u << x); else d.drop |= (uint8_t)(1u << x);
        }
        d.seed = (E.seed * 2654435761u) ^ (uint32_t)d.num * 0x9E3779B9u ^ 0x5253594Eu;
        const RsDecision& from = src == E.me ? E.rs.mine : E.rs.p[src].d;
        d.len = from.len; memcpy(d.data, from.data, (size_t)from.len);
        mp5net_log("mp5net: turn boundary: decision %d: board data of console %d (%d bytes), out %x, back %x", d.num, src, d.len, d.drop, d.back);
        E.rs.proposed = true; E.rs.prop_at = now;
        rs_hold(d);
        return NULL;
    }
    /* everybody holds it? */
    for (int i = 0; i < MAXP; i++) {
        const bool comes = E.rs.ack.back >> i & 1;
        if (i == E.me || !(comes || rs_survivor(i))) continue;
        if (rs_fresh(i, now) && (E.rs.p[i].flags & RS_ACK) && E.rs.p[i].ack == E.rs.ack.num) continue;
        if (silent(i, now, 3000000ull)) {
            if (!comes) continue;   /* it is at the boundary: it hears of the decision when it is back, or is dropped like any silent console */
        } else if (now - E.rs.prop_at < 10000000ull) { E.wait_for = i; return NULL; }
        mp5net_log("mp5net: console %d did not confirm: a new decision without it", i);
        if (comes) E.rs.late |= (uint8_t)(1u << i); else E.rs.out |= (uint8_t)(1u << i);
        E.rs.fails++;
        rs_new_number();
        return NULL;
    }
#ifdef MP5NET_TESTHOOKS
    { static int fail_left = -2; /* MP5NET_TEST_RSFAIL=<n>: the first n decisions of this console are thrown away when everybody holds them */
      if (fail_left == -2) { const char* e = getenv("MP5NET_TEST_RSFAIL"); fail_left = e ? atoi(e) : 0; }
      if (fail_left > 0) { fail_left--; E.rs.fails++; E.rs.ack.valid = false; rs_new_number(); return NULL; } }
#endif
    return &E.rs.ack;
}

/* carry the decision out: a new input epoch, frame 0 on every console */
void rs_carry_out(const RsDecision& dec) {
    const bool rejoiner = E.state == MP5NET_REJOINING;
    const uint64_t now = now_us();
    const RsDecision d = dec;
    uint8_t skipped = E.rs.skip ? (uint8_t)(1u << E.me) : 0, news = 0;
    for (int i = 0; i < MAXP; i++) if (i != E.me && rs_fresh(i, now) && (E.rs.p[i].flags & RS_SKIP)) skipped |= (uint8_t)(1u << i);
    E.rs.done = d; E.rs.done.valid = true; E.rs.done_from = E.rs.epoch;
    E.rs.epoch = E.rs.top = d.num;
    memset(E.rs.climb, 0, sizeof E.rs.climb);
    E.rs.last_skip = skipped;
    E.rj.last_mask = d.back;
    for (int i = 0; i < MAXP; i++) {
        Peer& p = E.pl[i];
        const bool out = d.drop >> i & 1;
        if (p.present && i != E.me) {
            if (out && !p.dropped && !rejoiner) { news |= (uint8_t)(1u << i); E.st.drops++; E.drop_log[i] = 0; }
            if (d.back >> i & 1) { p.leaving = p.gone = p.finished = false; E.drop_log[i] = -1; p.last_rx = now; p.rj_missed = 0; }
            p.dropped = out;
            if (E.rs.late >> i & 1) { p.rj_missed++; p.rj_block = now + 60000000ull * (uint64_t)(p.rj_missed > 10 ? 10 : p.rj_missed - 1); }   /* it asked and did not come: once is bad luck, more often it has to wait */
        }
        if (i == E.me) p.dropped = false;
        p.rejoin = false; p.ord_frame = -1; p.diff = 0;
        p.have = p.acked = p.tx_hi = p.rframe = p.drop_frame = -1; p.cap = -1;
        p.lead_n = p.lead_i = 0; p.reconnecting = false; p.frozen = p.dropped;
        p.last_input = now;
        memset(p.ctl, 0, sizeof p.ctl);
        for (int k = 0; k < CKN; k++) p.ckf[k] = -1;
        rel_reset(&p, d.seed ^ (uint32_t)d.num << 20);
    }
    for (int k = 0; k < CKN; k++) E.my_ckf[k] = -1;
    query_reset();
    Mp5Pad neutral;
    memset(&neutral, 0, sizeof neutral);
    Peer& self = E.pl[E.me];
    for (int w = 0; w < E.delay; w++) for (int s = 0; s < SEATS; s++) self.ring[w][s] = neutral;
    E.written = E.delay - 1;
    E.frame = 0;
    E.last_ck_frame = -1;
    E.desync_frame = -1;
    E.begin_us = now;
    E.seed = d.seed;
    E.rs.heal = E.rs.heal_sent = E.rs.waiting = E.rs.skip = false;
    E.rs.prom_ok = E.rs.lead_ok = E.rs.proposed = false; E.rs.ack.valid = false;
    E.rs.fails = 0;   /* N7: what went wrong before a success does not count any more */
    E.rs.count++;
    for (int i = 0; i < MAXP; i++) { E.rs.p[i].at = 0; E.rs.p[i].flags = 0; }
    set_state(MP5NET_RUNNING);
    for (int k = 0; k < 2; k++) for (int i = 0; i < MAXP; i++) if (i != E.me && E.pl[i].present && !E.pl[i].dropped) rs_send(&E.pl[i]);
    if (!others_alive()) E.lone_at = now;
    for (int i = 0; i < MAXP; i++) if (news >> i & 1) event(MP5NET_EV_PEER_DROPPED, i);
    for (int i = 0; i < MAXP; i++) if (d.back >> i & 1) event(MP5NET_EV_PEER_REJOINED, i);
    if (rejoiner) E.acting_prev = acting_host(); else note_acting_host();
    mp5net_log("mp5net: %s #%d done: %d bytes of board data, epoch %d, frame 0 again, out %x, back %x", rejoiner ? "rejoin" : "resync", E.rs.count, d.len, d.num, d.drop, d.back);
}

/* The wait of every console: the survivors' (repair and/or rejoin) and the rejoiner's half (state REJOINING).  1 carried out, 0 nothing to do, -1 the session is over. */
int rs_exchange(const void* mine, int mine_len, void* out, int out_max, int* out_len, uint32_t* new_seed, bool skip) {
    const bool rejoiner = E.state == MP5NET_REJOINING;
    if (out_len) *out_len = 0;
    pump();
    if (E.state == MP5NET_ENDED) return -1;
    if (mine_len < 0 || mine_len > RS_BLOB_MAX || (mine_len > 0 && !mine) || !out || out_max < RS_BLOB_MAX) { mp5net_log("mp5net: turn boundary: %d bytes of board data cannot be sent", mine_len); return -1; }
    if (!rejoiner && !mp5net_resync_pending()) return 0;
    const uint64_t t0 = now_us();
    E.rs.skip = skip || rejoiner;
    E.rs.mine.len = mine_len; if (mine_len) memcpy(E.rs.mine.data, mine, (size_t)mine_len);
    E.rs.since = t0; E.rs.all_at = 0; E.rs.out = E.rs.late = 0; E.rs.fails = 0; E.rs.sent_at = 0; E.rs.kick = true;
    E.rs.prom_ok = E.rs.lead_ok = E.rs.proposed = false; E.rs.ack.valid = false;
    memset(E.rs.promised, 0, sizeof E.rs.promised);
    if (rejoiner) for (int i = 0; i < MAXP; i++) E.rs.p[i].at = 0;
    E.rs.waiting = true;
    mp5net_log("mp5net: at the turn boundary: waiting for everybody before the %s%s", rejoiner ? "rejoin" : rejoin_mask() ? "resync / rejoin" : "resync", skip ? " (this console left its own turn)" : "");
    auto stop = [&](int rc) { E.rs.waiting = false; E.rs.prom_ok = E.rs.lead_ok = E.rs.proposed = false; E.rs.ack.valid = false; E.wait_for = -1; return rc; };
    for (;;) {
        pump();
        if (E.state == MP5NET_ENDED) return stop(-1);
        const uint64_t now = now_us();
        E.wait_for = -1;
        if (rejoiner) {
            uint8_t others = 0;
            for (int i = 0; i < MAXP; i++) if (i != E.me && E.pl[i].present) others |= (uint8_t)(1u << i);
            if (E.rj.refused == others) { end_session(MP5NET_END_REJOIN_REFUSED, false); return stop(-1); }
            if (now - E.rj.last_any > (E.rj.refused ? 15000000ull : 60000000ull)) { end_session(MP5NET_END_UNREACHABLE, false); return stop(-1); }
            if (now - t0 > 1800000000ull) { end_session(MP5NET_END_UNREACHABLE, false); return stop(-1); }
        } else {
            if (!others_alive()) {
                bool comes = false;
                for (int i = 0; i < MAXP; i++) if (E.pl[i].rejoin && !(E.rs.late >> i & 1)) comes = true;
                if (!comes) {   /* alone, and nobody comes: nothing to agree on */
                    for (int i = 0; i < MAXP; i++) if (E.pl[i].rejoin) { E.pl[i].rejoin = false; E.pl[i].rj_block = now + 60000000ull; }
                    E.rs.heal = E.rs.heal_sent = false;
                    return stop(0);
                }
            }
            if (!E.rs.skip && !rs_deciding() && !on_right_side()) {   /* the wrong side does not wait here: its game goes on until the right side is at the end of the turn */
                bool there = false;
                const uint8_t right = right_side();
                for (int i = 0; i < MAXP; i++) if ((right >> i & 1) && i != E.me && rs_ready(i, now) && !(E.rs.p[i].flags & RS_SKIP)) there = true;
                if (!there) return stop(0);
                E.rs.skip = true; E.rs.kick = true;
            }
            if (now - t0 > 120000000ull) { end_session(MP5NET_END_TIMEOUT, true); return stop(-1); }
        }
        const RsDecision* d = rs_step(now);
        if (E.state == MP5NET_ENDED) return stop(-1);
        if (d) {
            const int len = d->len;
            memcpy(out, d->data, (size_t)len);
            rs_carry_out(*d);
            E.wait_for = -1;
            if (out_len) *out_len = len;
            if (new_seed) *new_seed = E.seed;
            return 1;
        }
        if (now - E.rs.sent_at > 40000 || (E.rs.kick && now - E.rs.sent_at > 2000)) {
            E.rs.sent_at = now; E.rs.kick = false;
            for (int i = 0; i < MAXP; i++)
                if (i != E.me && E.pl[i].present && !E.pl[i].finished && (rejoiner || !E.pl[i].dropped || now - E.pl[i].ask_at < 3000000ull)) rs_send(&E.pl[i]);
        }
        rs_ghost_feed(now);
        stall_ui(t0, now);
        hdnet_sleep_us(500);
    }
}
} // namespace

int mp5net_resync_boundary(const void* mine, int mine_len, void* out, int out_max, int* out_len, uint32_t* new_seed) {
    if (out_len) *out_len = 0;
    if (!E.up || !lockstep_on() || !E.rs.enabled) return 0;
    return rs_exchange(mine, mine_len, out, out_max, out_len, new_seed, false);
}

/* How long the right side has been waiting at the end of the turn for this console, which is on the wrong one.  -1: nobody is. */
int mp5net_resync_behind_ms(void) {
    if (!E.up || !lockstep_on() || !E.rs.enabled || !E.rs.heal || E.rs.waiting) return -1;
    const uint8_t right = right_side();
    if (right >> E.me & 1) return -1;
    const uint64_t now = now_us();
    int ms = -1;
    for (int i = 0; i < MAXP; i++)
        if (i != E.me && (right >> i & 1) && rs_ready(i, now) && !(E.rs.p[i].flags & RS_SKIP)) { const int m = (int)((now - E.rs.p[i].ready_since) / 1000); if (m > ms) ms = m; }
    return ms;
}

static uint8_t s_offer[RS_BLOB_MAX];
static int s_offer_len;
void mp5net_resync_offer(const void* mine, int len) { s_offer_len = len > 0 && len <= RS_BLOB_MAX && mine ? len : 0; if (s_offer_len) memcpy(s_offer, mine, (size_t)s_offer_len); }

int mp5net_resync_skip(void* out, int out_max, int* out_len, uint32_t* new_seed) {
    if (out_len) *out_len = 0;
    if (mp5net_resync_behind_ms() < 0) return 0;
    const int len = s_offer_len;
    s_offer_len = 0;
    return rs_exchange(s_offer, len, out, out_max, out_len, new_seed, true);
}

unsigned mp5net_resync_last_skip(void) { return E.rs.last_skip; }

bool mp5net_rejoin_possible(void) {
    return E.up && E.tx && E.state == MP5NET_ENDED && (E.end_reason == MP5NET_END_DROPPED || E.end_reason == MP5NET_END_UNREACHABLE) && E.session && E.me >= 0 && E.rs.enabled;
}

int mp5net_rejoin_begin(void) {
    if (!mp5net_rejoin_possible()) return -1;
    uint64_t now = now_us();
    E.rj = Rejoin();
    E.rj.nonce = random_session();
    if (!E.rj.nonce) E.rj.nonce = 1;
    E.rj.t0 = now; E.rj.last_any = now;
    for (int i = 0; i < MAXP; i++) {
        Peer& p = E.pl[i];
        p.gone = false; p.leaving = false; p.finished = false; p.frozen = false; p.dropped = false; p.reconnecting = false; p.rejoin = false;
        p.drop_frame = -1; p.have = -1; p.acked = -1; p.tx_hi = -1; p.diff = 0;
        rel_reset(&p, E.rj.nonce);
        if (p.present) p.last_rx = now;
    }
    E.end_reason = 0; E.end_text[0] = 0;
    E.rs.heal = E.rs.heal_sent = E.rs.waiting = false; E.rs.done.valid = false;
    query_reset();
    mp5net_log("mp5net: asking to rejoin the party (request %08x)", E.rj.nonce);
    set_state(MP5NET_REJOINING);
    return 0;
}

int mp5net_rejoin_boundary(void* out, int out_max, int* out_len, uint32_t* new_seed) {
    if (out_len) *out_len = 0;
    if (!E.up || E.state != MP5NET_REJOINING) return -1;
    return rs_exchange(NULL, 0, out, out_max, out_len, new_seed, true);
}

unsigned mp5net_rejoin_last_mask(void) { return E.rj.last_mask; }
bool mp5net_rejoin_waiting(void) { return E.up && lockstep_on() && rejoin_mask() != 0; }

uint64_t mp5net_pace_adjust_ns(void) {
    if (!mp5net_lockstep()) return 0;
    double lead = lead_max();
    if (lead <= 0.6) return 0;
    double ns = (lead - 0.5) * 1.0e6;
    if (ns > 2.0e6) ns = 2.0e6;
    return (uint64_t)ns;
}

bool mp5net_app_send(uint8_t type, const void* payload, int len) {
    if (!E.up || type < R_APP || type >= R_APP_END || len < 0 || len > RELMAX) return false;
    if (!lockstep_on() && E.state != MP5NET_READY && E.state != MP5NET_LOBBY && E.state != MP5NET_HOSTING) return false;
    for (int i = 0; i < MAXP; i++)
        if (i != E.me && E.pl[i].present && E.pl[i].qn >= RELQ - 2) return false;
    rel_all(type, payload, len);
    return true;
}

int mp5net_app_recv_from(uint8_t* type, void* payload, int max, int* from_slot) {
    if (E.app_n == 0 || !type || !payload || max < 0) return -1;
    Engine::App a = E.app[0];
    memmove(&E.app[0], &E.app[1], sizeof(Engine::App) * (size_t)(E.app_n - 1));
    E.app_n--;
    *type = a.type;
    if (from_slot) *from_slot = a.from;
    int l = (int)a.len > (int)RELMAX ? (int)RELMAX : (int)a.len;
    if (l > max) l = max;
    if (l > 0) memcpy(payload, a.data, (size_t)l);
    return l;
}

int mp5net_app_recv(uint8_t* type, void* payload, int max) { return mp5net_app_recv_from(type, payload, max, NULL); }

int mp5net_lan_listen(int on) {
    E.lan_on = on != 0;
    if (!on) memset(E.lan, 0, sizeof E.lan);
    return 0;
}

int mp5net_lan_list(Mp5netLanEntry* out, int max) {
    if (!E.up) return 0;
    pump();
    uint64_t now = now_us();
    int n = 0;
    for (int i = 0; i < 8; i++) {
        if (!E.lan[i].used) continue;
        if (now - E.lan[i].at > 4000000ull) { E.lan[i].used = false; continue; }
        if (n < max) { out[n] = E.lan[i].e; out[n].age_ms = (int)((now - E.lan[i].at) / 1000); n++; }
    }
    return n;
}

size_t mp5net_report_json(char* buf, size_t cap) {
    if (!E.up || !buf || cap < 64) return 0;
    char fp[9];
    hex8(fp, E.cfg.fingerprint);
    Mp5netStats s;
    mp5net_stats(&s);
    size_t n = 0;
    auto append = [&](const char* fmt, ...) -> bool {
        if (n >= cap) return false;
        va_list ap;
        va_start(ap, fmt);
        int w = vsnprintf(buf + n, cap - n, fmt, ap);
        va_end(ap);
        if (w < 0 || (size_t)w >= cap - n) return false;
        n += (size_t)w;
        return true;
    };
    if (!append("{\"v\":1,\"game\":\"" MP5NET_GAME_HEADER "\",\"proto\":%d,\"fp\":\"%s\",\"ver\":\"%s\",\"frame\":%d,\"delay\":%d,\"rtt\":%d,\"jitter\":%d,\"loss\":%d,"
                "\"stalls\":%u,\"stall_ms\":%u,\"max_stall_ms\":%u,\"resent\":%u,\"desyncs\":%u,\"desync_frame\":%d,\"end\":%d,"
                "\"consoles\":%d,\"drops\":[",
                MP5NET_PROTO, fp, E.cfg.version, s.frame, s.delay_frames, s.rtt_ms, s.jitter_ms, s.loss_permille, s.stalls, s.stall_ms,
                s.max_stall_ms, s.resent, s.desyncs, E.desync_frame, E.end_reason, E.nconsoles)) return 0;
    bool first = true;
    for (int i = 0; i < MAXP; i++) {
        if (E.drop_log[i] < 0) continue;
        if (!append("%s[%d,%d]", first ? "" : ",", i, E.drop_log[i])) return 0;
        first = false;
    }
    if (!append("],\"delays\":[")) return 0;
    for (int i = 0; i < E.delay_hist_n; i++) {
        if (n + 40 >= cap) break;
        if (!append("%s[%d,%d]", i ? "," : "", E.delay_hist[i] >> 4, E.delay_hist[i] & 15)) return 0;
    }
    if (!append("],\"ck\":[")) return 0;
    first = true;
    for (int k = 0; k < CKN; k++) {
        if (E.my_ckf[k] < 0) continue;
        if (n + 40 >= cap) break;
        char h[9];
        hex8(h, E.my_ck[k]);
        if (!append("%s[%d,\"%s\"]", first ? "" : ",", E.my_ckf[k], h)) return 0;
        first = false;
    }
    if (!append("]}")) return 0;
    return n;
}

} // extern "C"

extern "C" void mp5net_ck_log(int32_t frame, uint32_t ck) {
    static FILE* f;
    static int init;
    if (!init) {
        init = 1;
        const char* p = MP5_TEST_ENV("MP5NET_CK_LOG");
        if (p && p[0]) f = fopen(p, "w");
    }
    if (!f) return;
    fprintf(f, "%d %08x\n", frame, ck);
    if ((frame & 31) == 0) fflush(f);
}
