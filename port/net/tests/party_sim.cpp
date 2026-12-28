/* A party of 2 to 4 consoles in ONE process and in made-up time (docs/REVIEW-NET-1223.md).  Every console is the real engine (mp5net_core.cpp as a shared object,
 * loaded once per console) under a small model of what mp5net_game.c does with it: one frame per retrace, turns of real length, the turn boundary with its
 * "two failures end the party", behind_run after 3 s, the wait for the party menu, the rejoin window.  A fault can be put at any microsecond, and the same
 * scenario always runs the same way.  Nothing is sent anywhere.
 *   party_sim one  <consoles> <seed> <turn frames> <turns> [fault ...]       one scenario with the log       fault = kind:console:ms[:ms long][:other]
 *   party_sim sweep <what> <runs> <first seed> [jobs]                         many, one line for each kind of bad end
 * kinds: kill freeze(the game thread stands still) sleep(radio off, the engine is told on waking) cut(no packets both ways; other: only with that console)
 *        diverge(this console's game state changes) leave(the player chooses Leave) */
#include "mp5net.h"
#include "hdnet_tx.h"
#include <algorithm>
#include <deque>
#include <ctime>
#include <dlfcn.h>
#include <map>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/mman.h>
#include <sys/wait.h>
#include <ucontext.h>
#include <unistd.h>
#include <vector>
typedef uint64_t u64; typedef uint32_t u32;

enum { FR = 16667 };
struct Fault { std::string kind; int c; u64 at, len; int other; };
struct Scn { int n = 2; u32 seed = 1; int turn = 7200, turns = 3; int lat = 3000, jit = 3000, loss = 0; int rjwait = 1500; u64 limit = 0; std::vector<Fault> f; };
struct Res { char st[4][40]; int gap[4], gapmute[4]; int split, unexpl, conflict, resyncs, fails; u64 end; int nb; u64 b[64]; int rc; int ne; u64 e[64], ask; };
static Res* R; static Scn S; static bool verbose; static u64 now_ = 1000000;

struct Api {
#define A(n) decltype(&::n) n;
#define ALL A(mp5net_init) A(mp5net_poll) A(mp5net_host) A(mp5net_join_slot) A(mp5net_host_start) A(mp5net_begin) A(mp5net_finish) A(mp5net_leave) A(mp5net_state) \
    A(mp5net_end_reason) A(mp5net_console_count) A(mp5net_seed) A(mp5net_frame) A(mp5net_seat_console) A(mp5net_console_info) A(mp5net_tick_begin) A(mp5net_tick_checksum) \
    A(mp5net_tick_end) A(mp5net_resync_enable) A(mp5net_resync_pending) A(mp5net_resync_boundary) A(mp5net_resync_behind_ms) A(mp5net_resync_skip) A(mp5net_resync_fails) \
    A(mp5net_resync_give_up) A(mp5net_resync_count) A(mp5net_resync_waiting) A(mp5net_resync_offer) A(mp5net_rejoin_possible) A(mp5net_rejoin_begin) A(mp5net_rejoin_boundary) A(mp5net_note_sleep) A(mp5net_lockstep)
    ALL
#undef A
};
struct St { u32 rng; int t, len, turn; int coins[4]; char pad[380]; };   /* about the size of the board data */
struct Pkt { u64 at; HdnetAddr from; std::vector<uint8_t> b; };
struct Con { int id; Api a; ucontext_t ctx; char* stack; u64 wake = 0; bool dead = false, done = false; std::multimap<u64, Pkt> in; u32 rnd; const char* st = "lobby"; char out[40] = "";
    u64 last_frame = 0; int alone = 0; u64 off = 0, tell = 0; /* off: a console's process clock stands still while it sleeps; tell: when the power thread tells the engine */ };
static std::vector<Con*> C; static Con* cur; static ucontext_t sched;
static u32 g_r = 1; static u32 rnd() { g_r ^= g_r << 13; g_r ^= g_r >> 17; g_r ^= g_r << 5; return g_r; }

extern "C" uint64_t hdnet_now_us(void) { return now_ - (cur ? cur->off : 0); }
extern "C" void hdnet_sleep_us(unsigned us) { cur->wake = now_ + (us ? us : 1); swapcontext(&cur->ctx, &sched); }
namespace NpNet { bool SystemRandom(void*, void* o, size_t n) { for (size_t i = 0; i < n; i++) ((uint8_t*)o)[i] = (uint8_t)(rnd() >> 11); return true; } }
extern "C" void pc_log_line(const char* f, ...) { char s[600]; va_list ap; va_start(ap, f); vsnprintf(s, sizeof s, f, ap); va_end(ap);
    if (strstr(s, "DROP CONFLICT")) R->conflict++;
    if (strstr(s, "at the turn boundary") && R->nb < 64) R->b[R->nb++] = now_;
    if (strstr(s, "asking to rejoin") && !R->ask) R->ask = now_;
    if (verbose) printf("%9.3f c%d %s\n", now_ / 1e6 - 1, cur ? cur->id : -1, s); }
static bool in(const Fault& f, u64 t) { return t >= f.at && t < f.at + f.len; }
static bool cut(int a, int b) { for (auto& f : S.f) if (in(f, now_)) { if (f.kind == "cut" && ((f.c == a && (f.other < 0 || f.other == b)) || (f.c == b && (f.other < 0 || f.other == a)))) return true;
        if (f.kind == "sleep" && (f.c == a || f.c == b)) return true; } return false; }
struct SimTx : HdTx { Con* c; explicit SimTx(Con* x) : c(x) {}
    bool open(uint16_t) override { return true; } void close() override {}
    int send(const HdnetAddr& to, const void* d, size_t n) override { int j = (int)(to.ip - 0x0A000001u); if (j < 0 || j >= (int)C.size() || j == c->id || C[j]->dead || cut(c->id, j)) return (int)n;
        if (S.loss && (int)(rnd() % 1000) < S.loss) return (int)n;
        if (C[j]->in.size() > 400) return (int)n;   /* a full socket buffer */
        Pkt p; p.from.ip = 0x0A000001u + (u32)c->id; p.from.port = 24600; p.b.assign((const uint8_t*)d, (const uint8_t*)d + n); p.at = now_ + S.lat + (S.jit ? rnd() % S.jit : 0); C[j]->in.emplace(p.at, p); return (int)n; }
    int broadcast(const void*, size_t n) override { return (int)n; }
    int recv(HdnetAddr* f, void* b, size_t cap) override { if (c->in.empty() || c->in.begin()->first > now_) return 0; Pkt p = c->in.begin()->second; c->in.erase(c->in.begin()); size_t n = std::min(cap, p.b.size()); memcpy(b, p.b.data(), n); *f = p.from; return (int)n; }
    uint16_t local_port() const override { return 24600; } const char* name() const override { return "sim"; } };
HdTx* hdnet_tx_udp_create(void) { return new SimTx(cur); }
HdTx* hdnet_tx_vlink_create(void) { return NULL; }
HdTx* hdnet_tx_auth_wrap(HdTx* t) { return t; }
extern "C" void hdnet_set_passcode(const char*) {}

struct Rec { u32 h[4]; u64 at[4]; int mask; };   /* (an attempt that failed leaves frames of the same seed behind: only recent ones are compared) */
 static std::map<u64, Rec> rec; static int badrun[4][4]; static bool injected;
static u32 mix(u32 h, u32 v) { h = (h ^ v) * 16777619u; return h ^ h >> 15; }
static u32 hash(const St& s) { return mix(mix(mix(mix(mix(mix(mix(2166136261u, s.rng), s.t), s.turn), s.coins[0]), s.coins[1]), s.coins[2]), s.coins[3]); }
static void note(Con& c, const St& s, int frame) {
    const u32 h = hash(s); Rec& r = rec[(u64)c.a.mp5net_seed() << 32 | (u32)frame]; r.h[c.id] = h; r.at[c.id] = now_;
    for (int j = 0; j < S.n; j++) { if (j == c.id || !(r.mask >> j & 1) || now_ - r.at[j] > 2000000 || C[j]->dead || C[j]->alone) continue; Mp5netConsoleInfo a, b; c.a.mp5net_console_info(j, &a); C[j]->a.mp5net_console_info(c.id, &b);
        if (a.dropped || b.dropped || a.leaving || b.leaving) { badrun[c.id][j] = 0; continue; }
        if (r.h[j] != h) { if (!injected && !R->unexpl) { R->unexpl = 1; if (verbose) printf("%9.3f APART without a cause: consoles %d %d frame %d\n", now_ / 1e6 - 1, c.id, j, frame); }
            if (!c.a.mp5net_resync_pending() || !C[j]->a.mp5net_resync_pending()) { if (++badrun[c.id][j] == 240 && !R->split) { R->split = 1; if (verbose) printf("%9.3f SPLIT not noticed by both: %d %d frame %d\n", now_ / 1e6 - 1, c.id, j, frame); } } }
        else badrun[c.id][j] = 0; }
    r.mask |= 1 << c.id; }
static u32 srnd(St& s) { s.rng ^= s.rng << 13; s.rng ^= s.rng >> 17; s.rng ^= s.rng << 5; return s.rng; }
static void newturn(St& s) { s.t = 0; s.turn++; s.len = S.turn + (int)(srnd(s) % (u32)(S.turn / 4 + 1)); }
static void step(St& s, const Mp5Pad p[4], const uint8_t st[4]) { s.t++; for (int i = 0; i < 4; i++) { u32 r = srnd(s); if (st[i] == MP5NET_SEAT_HUMAN) s.coins[i] += (p[i].button & 3) * (int)(r % 5); else s.coins[i] += (int)(r % 7); } }

static void onstall(int ms, void*) { if (cur->a.mp5net_resync_waiting() && cur->a.mp5net_state() != MP5NET_REJOINING && ms > R->gapmute[cur->id]) R->gapmute[cur->id] = ms; }
static void onev(int, int, void*) {}
static void bye(Con& c, const char* f, int r) { snprintf(c.out, sizeof c.out, f, r); }
static void game(Con& c) {
    Api& a = c.a; Mp5netConfig g; memset(&g, 0, sizeof g); g.fingerprint = 7; strcpy(g.version, "1"); g.name = "P"; g.max_consoles = 4; g.local_seats = 1; g.drop_ms = 20000; g.no_auth = 1;
    Mp5netCallbacks cb; memset(&cb, 0, sizeof cb); cb.on_event = onev; cb.on_stall = onstall; a.mp5net_init(&g, &cb);
    if (c.id == 0) { a.mp5net_host(); while (a.mp5net_console_count() < S.n) { a.mp5net_poll(); hdnet_sleep_us(FR); } for (int i = 0; i < 60; i++) { a.mp5net_poll(); hdnet_sleep_us(FR); } a.mp5net_host_start(S.seed * 7919u + 1, 5, "x", 1); }
    else { for (int i = 0; i < c.id * 30; i++) hdnet_sleep_us(FR); HdnetAddr h; h.ip = 0x0A000001u; h.port = 24600; a.mp5net_join_slot(&h, c.id); while (a.mp5net_state() != MP5NET_READY) { a.mp5net_poll(); hdnet_sleep_us(FR); if (a.mp5net_state() == MP5NET_ENDED) { bye(c, "OUT at start %d", a.mp5net_end_reason()); return; } } }
    if (a.mp5net_begin() < 0) { bye(c, "OUT at begin %d", a.mp5net_end_reason()); return; }
    a.mp5net_resync_enable(true);
    St s; memset(&s, 0, sizeof s); s.rng = a.mp5net_seed() | 1; newturn(s);
    bool open = false, lock = true; int frame = 0, wait = 0, again = 0; u64 next = now_; Mp5Pad lp[4], out[4]; uint8_t st[4]; std::vector<uint8_t> dv(S.f.size(), 0); c.last_frame = now_;
    auto restart = [&](const uint8_t* b, u32 seed) { memcpy(&s, b, sizeof s); s.rng ^= seed | 1; newturn(s); open = false; wait = 40 + (int)(rnd() % 60); };
    for (;;) {
        next += FR; if (next < now_) next = now_; hdnet_sleep_us((unsigned)(next - now_));
        for (size_t i = 0; i < S.f.size(); i++) if (S.f[i].c == c.id && now_ >= S.f[i].at && !dv[i]) { if (S.f[i].kind == "diverge" && lock && !wait) { dv[i] = 1; injected = true; s.coins[1] += 5; s.len += (int)S.f[i].len; if (verbose) printf("%9.3f c%d diverges\n", now_ / 1e6 - 1, c.id); }
            if (S.f[i].kind == "leave") { dv[i] = 1; a.mp5net_leave(); bye(c, "left%.0d", 0); return; } }
        uint8_t blob[2048]; int bl = 0; u32 seed = 0;
        memset(lp, 0, sizeof lp); c.rnd = c.rnd * 1103515245u + 12345u; lp[0].button = (uint16_t)(c.rnd >> 16);
        if (wait) { a.mp5net_poll(); if (--wait == 0 && !a.mp5net_lockstep()) {} if (wait) { c.last_frame = now_; continue; } }
        if (lock) {
            if (open) { note(c, s, frame); a.mp5net_tick_checksum(frame, hash(s)); a.mp5net_tick_end(); open = false; }
            const int ms = a.mp5net_resync_behind_ms(); if (ms < 0) again = 0;
            else if (ms >= 3000 + again) { a.mp5net_resync_offer(&s, (int)sizeof s); int rc = a.mp5net_resync_skip(blob, sizeof blob, &bl, &seed); if (rc > 0) { restart(blob, seed); continue; } again += 10000; }
            if (a.mp5net_tick_begin(lp, out, st)) { frame = a.mp5net_frame(); open = true; }
            else {
                const int why = a.mp5net_end_reason(); if (verbose) printf("%9.3f c%d ENDED reason %d\n", now_ / 1e6 - 1, c.id, why);
                if (why == MP5NET_END_LEFT) { lock = false; c.alone = 1; }
                else if (why == MP5NET_END_FINISHED) { lock = false; c.alone = 2; }   /* the others are through; the game goes on with CPUs in their seats (N14) */
                else if (why == MP5NET_END_DROPPED && a.mp5net_rejoin_possible()) {
                    for (int w = 0; w < S.rjwait * 1000; w += FR) { a.mp5net_poll(); hdnet_sleep_us(FR); }
                    int rc = 0;   /* (the game offers it again after a failure that is not a refusal) */
                    for (int again = 0; rc <= 0 && again < 5 && a.mp5net_rejoin_possible(); again++) { if (a.mp5net_rejoin_begin() != 0) { bye(c, "OUT rejoin not possible", 0); return; } rc = a.mp5net_rejoin_boundary(blob, sizeof blob, &bl, &seed); }
                    if (rc <= 0) { bye(c, "OUT rejoin failed %d", a.mp5net_end_reason()); return; }
                    restart(blob, seed); c.last_frame = now_; continue;
                } else { bye(c, "OUT %d", why); return; }
            }
        }
        if (!lock) for (int i = 0; i < 4; i++) { out[i] = lp[0]; st[i] = i == c.id ? MP5NET_SEAT_HUMAN : MP5NET_SEAT_CPU; }
        const int gap = (int)((now_ - c.last_frame) / 1000); if (gap > R->gap[c.id]) R->gap[c.id] = gap; c.last_frame = now_;
        step(s, out, st);
        if (s.t >= s.len) {
            if (R->ne < 64) R->e[R->ne++] = now_;
            if (s.turn >= S.turns) { if (lock && open) { note(c, s, frame); a.mp5net_tick_checksum(frame, hash(s)); a.mp5net_tick_end(); } if (lock) a.mp5net_finish(); bye(c, c.alone == 2 ? "finished after the others" : c.alone ? "finished alone" : "finished", 0); return; }
            if (lock && a.mp5net_resync_pending()) {
                int rc = a.mp5net_resync_boundary(&s, (int)sizeof s, blob, sizeof blob, &bl, &seed);
                if (rc > 0) { restart(blob, seed); continue; }
                if (rc < 0 && a.mp5net_state() != MP5NET_ENDED && a.mp5net_resync_fails() >= 2) { if (verbose) printf("%9.3f c%d failed twice: ends the party\n", now_ / 1e6 - 1, c.id); a.mp5net_resync_give_up(); }
            }
            newturn(s);
        }
    }
}
static void entry() { game(*cur); cur->done = true; cur->wake = ~0ull; swapcontext(&cur->ctx, &sched); }

static void run(const char* so) {
    g_r = S.seed * 2654435761u | 1; memset(R, 0, sizeof *R);
    for (int i = 0; i < S.n; i++) { Con* c = new Con; c->id = i; c->rnd = S.seed + 77u * (u32)i; char p[300]; snprintf(p, sizeof p, "%s.%d", so, i); void* h = dlopen(p, RTLD_NOW | RTLD_LOCAL); if (!h) { fprintf(stderr, "%s\n", dlerror()); _exit(3); }
#define A(n) c->a.n = (decltype(&::n))dlsym(h, #n); if (!c->a.n) { fprintf(stderr, "no %s\n", #n); _exit(3); }
        ALL
        c->stack = (char*)malloc(1 << 20); getcontext(&c->ctx); c->ctx.uc_stack.ss_sp = c->stack; c->ctx.uc_stack.ss_size = 1 << 20; makecontext(&c->ctx, entry, 0); C.push_back(c); }
    const u64 lim = S.limit ? S.limit : (u64)S.turn * FR * (u64)(S.turns + 3) * 5 / 4 + 400000000ull;
    for (;;) {
        Con* m = NULL; for (Con* c : C) { if (c->done || c->dead) continue; if (!m || c->wake < m->wake) m = c; } if (!m) break;
        if (m->wake > now_) now_ = m->wake;
        if (now_ > lim) break;
        bool held = false;
        for (auto& f : S.f) { if (f.c != m->id) continue; if (f.kind == "kill" && now_ >= f.at) { m->dead = true; held = true; if (verbose) printf("%9.3f c%d KILLED\n", now_ / 1e6 - 1, m->id); }
            if ((f.kind == "freeze" || f.kind == "sleep") && in(f, now_)) { m->wake = f.at + f.len; held = true; if (f.kind == "sleep") { m->off += f.at + f.len - now_; m->tell = f.at + f.len + rnd() % 100000; m->in.clear(); } if (verbose) printf("%9.3f c%d %s for %d ms\n", now_ / 1e6 - 1, m->id, f.kind.c_str(), (int)(f.len / 1000)); m->last_frame = m->wake; } }
        if (held) continue;
        cur = m; if (m->tell && now_ >= m->tell) { m->tell = 0; m->a.mp5net_note_sleep(); }
        swapcontext(&sched, &m->ctx); }
    R->end = now_; int same = 0;
    for (Con* c : C) { char* o = R->st[c->id]; if (c->dead) strcpy(o, "killed"); else if (c->done) snprintf(o, 40, "%s", c->out); else { snprintf(o, 40, "STUCK state %d", c->a.mp5net_state()); }
        R->resyncs = std::max(R->resyncs, c->a.mp5net_resync_count()); R->fails = std::max(R->fails, c->a.mp5net_resync_fails()); } (void)same;
    fflush(stdout); }
static int child(const char* so) { fflush(NULL); pid_t p = fork(); if (!p) { alarm(100); run(so); _exit(0); } int st = 0; waitpid(p, &st, 0); return R->rc = WIFEXITED(st) ? WEXITSTATUS(st) : 100 + WTERMSIG(st); }
static Fault mk(const char* k, int c, u64 ms, u64 len = 0, int o = -1) { Fault f; f.kind = k; f.c = c; f.at = 1000000 + ms * 1000; f.len = strcmp(k, "diverge") ? len * 1000 : len; f.other = o; return f; }
static std::string text() { char b[300]; snprintf(b, sizeof b, "%d %u %d %d", S.n, S.seed, S.turn, S.turns); std::string s = b; for (auto& f : S.f) { snprintf(b, sizeof b, " %s:%d:%llu:%llu:%d", f.kind.c_str(), f.c, (unsigned long long)(f.at / 1000 - 1000), (unsigned long long)(f.kind == "diverge" ? f.len : f.len / 1000), f.other); s += b; } return s; }

/* what is wrong with the end of this run ("" = nothing): faulty consoles may be out only when their player was away for good */
static std::string judge() {
    std::string e; char b[100]; if (R->rc) { snprintf(b, sizeof b, "crash or hang of the run (%d); ", R->rc); return b; }
    if (R->conflict) e += "drop frames differ; "; if (R->split) e += "apart, not noticed; "; if (R->unexpl) e += "apart without a cause; ";
    for (int i = 0; i < S.n; i++) { bool faulty = false, slept = false, dead = false; for (auto& f : S.f) if (f.c == i || f.other == i) { if (f.kind != "diverge") faulty = true; if (f.kind == "sleep") slept = true; if (f.kind == "kill" || f.kind == "leave") dead = true; }
        if (dead) continue; const char* s = R->st[i];
        if (!strncmp(s, "STUCK", 5)) e += "STUCK; "; else if (!strncmp(s, "orphan", 6)) e += "orphan (others finished, this one plays on without them); ";
        else if (!strncmp(s, "OUT", 3)) { int gone = 0; for (auto& f : S.f) if (f.kind == "leave" || f.kind == "kill" || f.kind == "sleep") gone++; if (S.n - gone < 2) continue; if (slept && !strcmp(s, "OUT 12")) continue; e += faulty ? "faulty console could not come back: " : "INNOCENT console thrown out: "; e += s; e += "; "; }
        else if (!strcmp(s, "finished alone") && S.n > 2) { int d = 0; for (auto& f : S.f) if (f.kind == "kill" || f.kind == "leave" || f.kind == "sleep") d++; if (d < S.n - 1) e += "ends alone though others are there; "; }
        if (!faulty && R->gapmute[i] > 25000) e += "innocent player waits over 25 s at the boundary, no Leave; "; }
    return e; }
int main(int argc, char** argv) {
    R = (Res*)mmap(NULL, sizeof(Res), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0); const char* so = getenv("ENGINE_SO"); if (!so) return 2;
    if (getenv("LAT")) S.lat = atoi(getenv("LAT")); if (getenv("JIT")) S.jit = atoi(getenv("JIT")); if (getenv("LOSS")) S.loss = atoi(getenv("LOSS")); if (getenv("RJWAIT")) S.rjwait = atoi(getenv("RJWAIT"));
    if (argc > 5 && !strcmp(argv[1], "one")) { S.n = atoi(argv[2]); S.seed = (u32)strtoul(argv[3], 0, 0); S.turn = atoi(argv[4]); S.turns = atoi(argv[5]);
        for (int i = 6; i < argc; i++) { char k[20]; int c = 0, o = -1; unsigned long long at = 0, len = 0; sscanf(argv[i], "%19[^:]:%d:%llu:%llu:%d", k, &c, &at, &len, &o); S.f.push_back(mk(k, c, at, len, o)); }
        verbose = !getenv("QUIET"); child(so); std::string e = judge(); for (int i = 0; i < S.n; i++) printf("console %d: %s, longest standstill %d ms, longest wait at the boundary %d ms\n", i, R->st[i], R->gap[i], R->gapmute[i]);
        printf("resyncs %d fails %d -> %s\n", R->resyncs, R->fails, e.empty() ? "fine" : e.c_str()); return !e.empty(); }
    if (argc < 5 || strcmp(argv[1], "sweep")) return 2;
    const std::string what = argv[2]; const int runs = atoi(argv[3]); const u32 s0 = (u32)atoi(argv[4]); const u64 sec = argc > 5 ? strtoull(argv[5], 0, 0) : 280; std::map<std::string, std::pair<int, std::string>> bad; int done = 0; const time_t t0 = time(NULL);
    for (int k = 0; k < runs && (u64)(time(NULL) - t0) < sec; k++) {
        const u32 sd = s0 + (u32)k; if (what == "race") S.rjwait = 200; srand(sd); auto rr = [&](int n) { return (int)(((u64)rand() * 2654435761u >> 7) % (u64)n); };
        S.f.clear(); S.seed = sd; S.n = 2 + rr(3); if (getenv("CONSOLES")) S.n = atoi(getenv("CONSOLES")); S.turn = 2400 + rr(3) * 2400; S.turns = 4; const int T = S.turn * FR / 1000; int v = rr(S.n), w = (v + 1 + rr(S.n - 1)) % S.n;
        if (!getenv("LOSS")) S.loss = rr(3) * 20; if (!getenv("LAT")) S.lat = 2000 + rr(4) * 15000; if (!getenv("JIT")) S.jit = 2000 + rr(3) * 10000;
        /* the first fault: something that needs the turn boundary */
        if (what == "none") {} else if (what == "slow") S.f.push_back(mk("freeze", v, 3000 + rr(2 * T), 1000 + rr(40000)));
        else if (what == "asleep") S.f.push_back(mk("sleep", v, 3000 + rr(2 * T), 1000 + rr(40000)));
        else if (what == "link") S.f.push_back(mk("cut", v, 3000 + rr(2 * T), 1000 + rr(40000), S.n > 2 && rr(2) ? w : -1));
        else if (what == "diverge" || what == "diverge2") S.f.push_back(mk("diverge", v, 3000 + rr(2 * T), rr(4) * 1800));
        else if (what == "rejoin2" || what == "rejoin" || what == "race") S.f.push_back(mk(rr(2) ? "freeze" : "cut", v, 3000 + rr(T), 21000 + rr(9000)));
        else return 2;
        if (what == "diverge2" || what == "rejoin2") {   /* the second one near a boundary of the first run */
            child(so); if (R->nb) { static const char* const K[] = { "kill", "freeze", "cut", "sleep", "leave" }; const char* q = K[rr(5)]; const long long at = (long long)(R->b[rr(R->nb)] / 1000) - 1000 - 60 + rr(rr(2) ? 200 : 4000); S.f.push_back(mk(q, rr(3) ? w : v, (u64)std::max(3000ll, at), !strcmp(q, "kill") || !strcmp(q, "leave") ? 0 : 500 + rr(35000))); } }
        if (what == "race") {   /* the request to come back arrives just as the party ends its turn */
            S.rjwait = 200; child(so); u64 e = 0; for (int i = 0; i < R->ne; i++) if (R->e[i] > R->ask && (!e || R->e[i] < e)) e = R->e[i]; if (!R->ask || !e) continue; S.rjwait = 200 + (int)((e - R->ask) / 1000) - 110 + rr(120); }
        child(so); done++; const std::string e = judge(); if (!e.empty()) { auto& b = bad[e]; if (!b.first++) { char x[80]; snprintf(x, sizeof x, "LAT=%d JIT=%d LOSS=%d RJWAIT=%d one ", S.lat, S.jit, S.loss, S.rjwait); b.second = x + text(); } }
    }
    printf("%s: %d runs", what.c_str(), done); int nb = 0; for (auto& b : bad) nb += b.second.first; printf(", %d bad\n", nb); for (auto& b : bad) printf("  %4d  %s\n        %s\n", b.second.first, b.first.c_str(), b.second.second.c_str()); return nb != 0; }
