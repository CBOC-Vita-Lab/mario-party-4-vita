/* M5-3: the simulated network for fuzz_core / fuzz_hub. One translation unit per harness includes this header.
 *   - a virtual clock (hdnet_now_us / hdnet_sleep_us): a blocking engine wait advances it 20 ms per sleep, so a 40 s timeout costs 2000 loop turns;
 *   - FuzzTx: the transport the engine gets from hdnet_tx_udp_create() (this file replaces the vendored UDP transport): recv() hands out the datagrams
 *     the harness queued, send()/broadcast() are counted and dropped; service() runs the mock peers (valid input streams, begin barrier);
 *   - deterministic NpNet::SystemRandom (the host's session id is a known constant), a silent pc_log_line;
 *   - mock peers + a packet builder that speaks the wire format of mp5net_core.cpp (header 28 bytes: "MH" proto type session fingerprint from ack pseq ts echo hold).
 * The fuzz input of fuzz_core is  [scenario][flags][steps...],  step = [ctl][dt][kind][plen][payload...]  (see step_run). */
#ifndef MP5_FUZZ_NET_ENV_H
#define MP5_FUZZ_NET_ENV_H

#include "mp5net.h"
#include "mp5net_ids.h"
#include "hdnet_tx.h"

#include <deque>
#include <stdarg.h>
#include <string.h>
#include <vector>

/* ---- clock, randomness, log -------------------------------------------------------------------------------------------------------- */
static uint64_t g_now_us = 1000000;
extern "C" uint64_t hdnet_now_us(void) { return g_now_us; }
extern "C" void hdnet_sleep_us(unsigned) { g_now_us += 20000; }
namespace NpNet { bool SystemRandom(void*, void* out, size_t n) { static const uint8_t pat[4] = {0x01, 0x00, 0xED, 0x5E}; for (size_t i = 0; i < n; i++) ((uint8_t*)out)[i] = pat[i & 3]; return true; } }
extern "C" void pc_log_line(const char* f, ...) { static int dbg = -1; if (dbg < 0) dbg = getenv("FUZZ_LOG") != 0; if (dbg) { va_list ap; va_start(ap, f); vfprintf(stderr, f, ap); fputc(10, stderr); va_end(ap); } }
static const uint32_t kHostSession = 0x5EED0001u; /* what random_session() returns with the stub above */

/* ---- the transport ------------------------------------------------------------------------------------------------------------------ */
struct Dgram { HdnetAddr from; std::vector<uint8_t> b; };
static std::deque<Dgram> g_inq;
static uint64_t g_tx_pkts = 0;
static void (*g_service_hook)(void) = NULL;
static bool g_tx_broken = false;
static uint8_t g_round = 0;
static bool g_query_seen = false; static uint8_t g_query_mask = 0; static uint32_t g_query_nonce = 0; /* the engine's last R_DROP_QUERY (mocks answer it) */

static uint8_t g_epoch = 0;   /* the epoch the engine stamps: the mocks are in the same one */
static std::vector<uint8_t> g_rs; /* the engine's last turn-boundary state (P_RS body: flags prom ack lead heard num drop back seed4 len2 data) */
static uint16_t g_acked[4]; /* the newest reliable message the engine sent to each mock: the mocks acknowledge exactly that (a number never sent is ignored) */

struct FuzzTx : HdTx {
    bool open(uint16_t) override { return true; }
    void close() override {}
    int send(const HdnetAddr& to, const void* data, size_t len) override {
        g_tx_pkts++;
        if (len >= 28 && ((const uint8_t*)data)[3] != 5 && ((const uint8_t*)data)[3] != 7) g_epoch = ((const uint8_t*)data)[13];
        if (len >= 28 + 14 && ((const uint8_t*)data)[3] == 12) g_rs.assign((const uint8_t*)data + 28, (const uint8_t*)data + len);
        const uint8_t* b = (const uint8_t*)data; /* header 28, rel: seq2 type1 len1 data */
        if (len >= 28 + 4 && b[3] == 2 && to.port >= 24600 && to.port < 24604) { uint16_t q = (uint16_t)(b[28] | b[29] << 8); uint16_t& a = g_acked[to.port - 24600]; if ((int16_t)(q - a) > 0) a = q; }
        if (len >= 28 + 4 + 5 && b[3] == 2 && b[28 + 2] == 9) { g_query_seen = true; g_query_mask = b[32]; g_query_nonce = (uint32_t)b[33] | (uint32_t)b[34] << 8 | (uint32_t)b[35] << 16 | (uint32_t)b[36] << 24; }
        if (len >= 28 + 4 + 5 && b[3] == 2 && b[28 + 2] == 3) g_round = b[28 + 4 + 4]; /* R_START: the session's round byte */
        return (int)len;
    }
    int broadcast(const void*, size_t len) override { g_tx_pkts++; return (int)len; }
    int recv(HdnetAddr* from, void* buf, size_t cap) override {
        if (g_tx_broken) return -1;
        if (g_inq.empty()) return 0;
        Dgram d = g_inq.front(); g_inq.pop_front();
        size_t n = d.b.size() < cap ? d.b.size() : cap;
        if (n) memcpy(buf, d.b.data(), n);
        *from = d.from;
        return (int)n;
    }
    void service() override { if (g_service_hook) g_service_hook(); }
    uint16_t local_port() const override { return 24506; }
    const char* name() const override { return "fuzz"; }
};
HdTx* hdnet_tx_udp_create(void) { return new FuzzTx(); }
HdTx* hdnet_tx_vlink_create(void) { return NULL; }
HdTx* hdnet_tx_auth_wrap(HdTx* t) { return t; }
extern "C" void hdnet_set_passcode(const char*) {}

/* ---- wire builder ------------------------------------------------------------------------------------------------------------------- */
enum { HDRN = 28 };
static const uint32_t kFp = 0xC0FFEE05u;
static HdnetAddr mock_addr(int idx) { HdnetAddr a; a.ip = 0x0A000001u + (uint32_t)idx; a.port = (uint16_t)(24600 + idx); return a; }
static void w16(uint8_t* p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void w32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }

struct Mock {
    bool present = false, active = false, began = false;
    int slot = 0, nseats = 1;
    uint16_t relseq = 1, pseq = 0;
    int32_t sent = 0;
};
static Mock g_mock[4];
static uint32_t g_sess_in = kHostSession; /* session id the mocks stamp: the host's */

static void put_hdr(std::vector<uint8_t>& o, int type, int from_slot, uint32_t sess, uint16_t pseq) {
    o.assign(HDRN, 0);
    o[0] = 'M'; o[1] = 'H'; o[2] = MP5NET_PROTO; o[3] = (uint8_t)type;
    w32(&o[4], sess); w32(&o[8], kFp);
    o[12] = (uint8_t)from_slot;
    o[13] = g_epoch;
    w16(&o[14], from_slot >= 0 && from_slot < 4 ? g_acked[from_slot] : 0); /* acknowledges every reliable message the engine has sent so far */
    w16(&o[16], pseq);
    w32(&o[18], (uint32_t)g_now_us);
    w32(&o[22], (uint32_t)g_now_us - 2000); /* echo: the engine measures a 2 ms round trip from every mock, so the lead / pacing code runs */
}
static int g_app_sent[4]; /* app messages (type >= 0x10) the harness sent under each console number, whatever step built the datagram: a received message's sender must have sent one */
static void push(int addr_idx, const std::vector<uint8_t>& b) {
    if (b.size() >= HDRN + 4 && b[3] == 2 && b[HDRN + 2] >= 0x10 && b[12] < 4) { g_app_sent[b[12]]++; if (getenv("FUZZ_LOG")) fprintf(stderr, "  harness: app message type %02x as console %d from address %d\n", b[HDRN + 2], b[12], addr_idx); }
    Dgram d; d.from = mock_addr(addr_idx); d.b = b; g_inq.push_back(d); }

static void mock_rel(int slot, int rtype, const uint8_t* d, int len) {
    Mock& m = g_mock[slot];
    std::vector<uint8_t> o; put_hdr(o, 2 /*P_REL*/, slot, g_sess_in, m.pseq++);
    o.push_back((uint8_t)m.relseq); o.push_back((uint8_t)(m.relseq >> 8)); m.relseq++;
    o.push_back((uint8_t)rtype); o.push_back((uint8_t)len);
    if (len) o.insert(o.end(), d, d + len);
    push(slot, o);
}
/* a console's state at the turn boundary */
enum { RSF_READY = 1, RSF_SKIP = 2, RSF_REJOIN = 4, RSF_PROM = 8, RSF_ACK = 16, RSF_LEAD = 32, RSF_PROP = 64, RSF_DONE = 128 };
static void mock_rs(int slot, int flags, int prom, int ack, int lead, int num, int drop, int back, const uint8_t* data, int len, int heard = 15) {
    std::vector<uint8_t> o; put_hdr(o, 12, slot, g_sess_in, g_mock[slot].pseq++);
    uint8_t h[14] = {(uint8_t)flags, (uint8_t)prom, (uint8_t)ack, (uint8_t)lead, (uint8_t)heard, (uint8_t)num, (uint8_t)drop, (uint8_t)back}; w32(h + 8, 99); w16(h + 12, (unsigned)len);
    o.insert(o.end(), h, h + 14); if (len) o.insert(o.end(), data, data + len);
    push(slot, o);
}
/* what an honest console answers to the engine's state: it promises the number and confirms the decision */
static void mock_rs_follow(int slot, const uint8_t* data, int len, bool promise = true, bool confirm = true) {
    int f = RSF_READY | (len ? 0 : RSF_SKIP), prom = 0, ack = 0;
    if (g_rs.size() >= 14 && (g_rs[0] & RSF_LEAD) && promise) { f |= RSF_PROM; prom = g_rs[3]; if ((g_rs[0] & RSF_PROP) && confirm) { f |= RSF_ACK; ack = g_rs[5]; } }
    mock_rs(slot, f, prom, ack, 0, 0, 0, 0, data, len);
}
static void mock_input(int slot, int32_t first, int count) {
    Mock& m = g_mock[slot];
    std::vector<uint8_t> o; put_hdr(o, 1 /*P_INPUT*/, slot, g_sess_in, m.pseq++);
    uint8_t t[10]; w32(t, (uint32_t)(first > 0 ? first : 0)); w32(t + 4, (uint32_t)first); t[8] = (uint8_t)count; t[9] = (uint8_t)m.nseats;
    o.insert(o.end(), t, t + 10);
    for (int i = 0; i < count * m.nseats; i++) { uint8_t p[8] = {(uint8_t)(i * 7), (uint8_t)(first + i), 0, 0, 0, 0, 0, 0}; o.insert(o.end(), p, p + 8); }
    uint8_t tail[12]; w32(tail, (uint32_t)(first - 1)); w32(tail + 4, (uint32_t)-1); w32(tail + 8, 0); /* ack, no digest */
    o.insert(o.end(), tail, tail + 12);
    push(slot, o);
}
static void mock_join(int slot, int seats, const char* name) {
    std::vector<uint8_t> o; put_hdr(o, 5 /*P_JOIN*/, 0xFF, 0, 0);
    o.push_back(0); o.push_back((uint8_t)seats);
    uint8_t nm[MP5NET_NAME_MAX] = {0}; snprintf((char*)nm, sizeof nm, "%s", name);
    o.insert(o.end(), nm, nm + sizeof nm);
    uint8_t v[MP5NET_VERSION_MAX] = {0}; snprintf((char*)v, sizeof v, "1.0");
    o.insert(o.end(), v, v + sizeof v);
    uint8_t dd[4]; w32(dd, 0xD15C); o.insert(o.end(), dd, dd + 4);
    g_mock[slot].present = true; g_mock[slot].slot = slot; g_mock[slot].nseats = seats;
    push(slot, o);
}
static void mock_begin_all(void) { for (int s = 0; s < 4; s++) if (g_mock[s].present) { uint8_t r = g_round; mock_rel(s, 4 /*R_BEGIN*/, &r, 1); g_mock[s].began = true; } }

static void mock_answer_query(void) {
    if (!g_query_seen) return;
    g_query_seen = false;
    for (int s = 0; s < 4; s++) {
        Mock& m = g_mock[s];
        if (!m.present || !m.active || (g_query_mask >> s & 1)) continue;
        uint8_t d[5 + 16]; int n = 0;
        w32(d, g_query_nonce); n = 4; d[n++] = g_query_mask;
        for (int x = 0; x < 4; x++) if (g_query_mask >> x & 1) { w32(d + n, (uint32_t)(x < 4 && g_mock[x].present ? g_mock[x].sent - 1 - (x & 1) : 50)); n += 4; }
        mock_rel(s, 10 /*R_DROP_HAVE*/, d, n);
    }
}
/* runs inside the engine's pump (transport service): active mocks keep their input streams ahead of the engine */
static void mock_service(void) {
    int32_t f = mp5net_frame();
    mock_answer_query();
    for (int s = 0; s < 4; s++) {
        Mock& m = g_mock[s];
        if (!m.present || !m.active) continue;
        int32_t want = (f < 0 ? 4 : f + 8);
        while (m.sent <= want && m.sent < 60000) {
            int c = want - m.sent + 1; if (c > 16) c = 16;
            mock_input(s, m.sent, c);
            m.sent += c;
        }
    }
}

static void mocks_reset(void) {
    for (int s = 0; s < 4; s++) g_mock[s] = Mock();
    memset(g_app_sent, 0, sizeof g_app_sent); memset(g_acked, 0, sizeof g_acked); g_inq.clear(); g_tx_broken = false; g_round = 0; g_sess_in = kHostSession; g_epoch = 0; g_rs.clear();
}

static void on_ev(int, int, void*) {}
static void on_stall_cb(int, void*) {}
static Mp5netConfig base_cfg(int seats) {
    Mp5netConfig c; memset(&c, 0, sizeof c);
    c.fingerprint = kFp; snprintf(c.version, sizeof c.version, "1.0"); c.disc_id = 0xD15C; c.port = 0; c.name = "Fz";
    c.max_consoles = 4; c.local_seats = seats; c.delay = 0; c.drop_ms = 500; c.transport = 0; c.no_auth = 1;
    return c;
}
static void settle(int n) { for (int i = 0; i < n; i++) { g_now_us += 5000; mp5net_poll(); } }

/* SHA-256 for building a START that verifies (the engine's own is private) */
static void sha256(const uint8_t* d, size_t n, uint8_t out[32]) {
    static const uint32_t K[64] = {0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::vector<uint8_t> m(d, d + n); m.push_back(0x80); while (m.size() % 64 != 56) m.push_back(0);
    uint64_t bits = (uint64_t)n * 8; for (int i = 7; i >= 0; i--) m.push_back((uint8_t)(bits >> (8 * i)));
    for (size_t o = 0; o < m.size(); o += 64) {
        uint32_t w[64];
        for (int i = 0; i < 16; i++) w[i] = (uint32_t)m[o + i * 4] << 24 | (uint32_t)m[o + i * 4 + 1] << 16 | (uint32_t)m[o + i * 4 + 2] << 8 | m[o + i * 4 + 3];
        auto ror = [](uint32_t x, int r) { return (x >> r) | (x << (32 - r)); };
        for (int i = 16; i < 64; i++) { uint32_t s0 = ror(w[i-15], 7) ^ ror(w[i-15], 18) ^ (w[i-15] >> 3), s1 = ror(w[i-2], 17) ^ ror(w[i-2], 19) ^ (w[i-2] >> 10); w[i] = w[i-16] + s0 + w[i-7] + s1; }
        uint32_t a = h[0], b = h[1], c = h[2], dd = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; i++) {
            uint32_t S1 = ror(e, 6) ^ ror(e, 11) ^ ror(e, 25), ch = (e & f) ^ (~e & g), t1 = hh + S1 + ch + K[i] + w[i];
            uint32_t S0 = ror(a, 2) ^ ror(a, 13) ^ ror(a, 22), mj = (a & b) ^ (a & c) ^ (b & c), t2 = S0 + mj;
            hh = g; g = f; f = e; e = dd + t1; dd = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += dd; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    for (int i = 0; i < 8; i++) { out[i*4] = (uint8_t)(h[i] >> 24); out[i*4+1] = (uint8_t)(h[i] >> 16); out[i*4+2] = (uint8_t)(h[i] >> 8); out[i*4+3] = (uint8_t)h[i]; }
}

static int g_lie_seats = 0;   /* the seats a lying host gives the client (0: the right number) */
/* a START from the mock host (slot 0) for a client console `me` with a roster of the given consoles, then the block chunks */
static void mock_host_start(int me, const uint8_t* blk, int blen, int others_mask /* mock slots present besides host and me */) {
    uint8_t s[200]; memset(s, 0, sizeof s);
    int k = 0;
    w32(s, 0x1234); k = 4; s[k++] = ++g_round;
    w32(s + k, 77); w32(s + k + 4, 0); k += 8;
    s[k++] = 0; /* roster count (recomputed by the client) */
    for (int i = 0; i < 4; i++) {
        bool pr = i == 0 || i == me || (others_mask >> i & 1);
        s[k++] = pr ? 1 : 0;
        snprintf((char*)s + k, MP5NET_NAME_MAX, "P%d", i); k += MP5NET_NAME_MAX;
        w32(s + k, 0x0A000001u + (uint32_t)i); k += 4; w16(s + k, (unsigned)(24600 + i)); k += 2;
        s[k++] = (uint8_t)(i == me ? (g_lie_seats ? g_lie_seats : mp5net_local_seats()) : 1);
        k += 8; /* the console's key number: 0 = not known (plain transport) */
    }
    w16(s + k, (unsigned)blen); k += 2;
    uint8_t h[32]; sha256(blk, (size_t)blen, h); memcpy(s + k, h, 32); k += 32;
    mock_rel(0, 3 /*R_START*/, s, k);
    for (int off = 0; off < blen; off += 188) {
        int l = blen - off < 188 ? blen - off : 188;
        uint8_t c[2 + 188]; w16(c, (unsigned)off); memcpy(c + 2, blk + off, (size_t)l);
        mock_rel(0, 6 /*R_BLOCK*/, c, 2 + l);
    }
}
static void mock_welcome(int my_slot, int host_seats) {
    uint8_t w[4 + MP5NET_NAME_MAX] = {0};
    w[0] = (uint8_t)my_slot; w[1] = 4; w[2] = 1; w[3] = (uint8_t)host_seats; snprintf((char*)w + 4, MP5NET_NAME_MAX, "MockHost");
    mock_rel(0, 1 /*R_WELCOME*/, w, (int)sizeof w);
}

#endif
