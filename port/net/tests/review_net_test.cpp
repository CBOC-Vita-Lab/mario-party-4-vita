/* docs/REVIEW-NET-1223.md: what one console of a running party can do to the others, against the real engine (made-up clock, made-up peers, nothing on a network).
 * "held" = the engine keeps the rule; "OPEN" = the finding named is still there.  (23 December, after the fixes: the turn boundary speaks another protocol now; the attacks
 * are the same, written in its messages, and a check whose attack would no longer reach the engine asks for more than before: see steer, aborts, fails_add_up, hold.)  Exit code = number that are open.  Each check runs in its own process. */
#include <deque>
#include <vector>
#include <stdlib.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>
#include "fuzz_net_env.h"
typedef std::vector<uint8_t> V;
enum { BYE = 5, QUERY = 9, DROP = 11, REQ = 12, ABORT = 0xF3 };
static void talk();
static void init(bool resync = true) { mocks_reset(); Mp5netConfig c = base_cfg(1); c.drop_ms = 20000; Mp5netCallbacks cb; cb.on_event = on_ev; cb.on_stall = on_stall_cb; cb.ud = NULL; if (mp5net_init(&c, &cb) != 0) exit(9); mp5net_resync_enable(resync); g_service_hook = talk; }
static int g_mute = 0;   /* bit s: console s says nothing at all */
static void ping(int s) { V o; put_hdr(o, 6, s, g_sess_in, g_mock[s].pseq++); push(s, o); }
static void talk() { static uint64_t t; mock_service(); if (g_now_us - t < 100000) return; t = g_now_us; for (int s = 0; s < 4; s++) if (g_mock[s].present && !(g_mute >> s & 1)) ping(s); }
/* this console is the host; `guests` made-up guests play along */
static void host(int guests) { init(); mp5net_host(); for (int s = 1; s <= guests; s++) { mock_join(s, 1, "Guest"); settle(2); } if (mp5net_host_start(1, 5, NULL, 0) != 0) exit(7); mock_begin_all(); settle(2); if (mp5net_begin() != 0) exit(6); for (int s = 1; s <= guests; s++) g_mock[s].active = true; settle(3); if (!mp5net_lockstep()) exit(5); }
/* this console is guest `me`; the others are made up */
static void guest(int me, int others) { init(); HdnetAddr h = mock_addr(0); g_mock[0].present = true; for (int s = 1; s < 4; s++) if (others >> s & 1) g_mock[s].present = true; g_sess_in = 0x1234ABCDu; mp5net_join(&h); settle(2); mock_welcome(me, 1); settle(2); mock_host_start(me, NULL, 0, others); settle(3); if (mp5net_state() != MP5NET_READY) exit(7); for (int s = 0; s < 4; s++) g_mock[s].active = g_mock[s].present; mock_begin_all(); settle(2); if (mp5net_begin() != 0) exit(6); settle(3); if (!mp5net_lockstep()) exit(5); }
static bool tick() { Mp5Pad l[4], q[4]; uint8_t st[4]; memset(l, 0, sizeof l); const bool ok = mp5net_tick_begin(l, q, st); if (ok) mp5net_tick_end(); g_now_us += 16667; return ok; }
static void ticks(int n) { for (int i = 0; i < n && mp5net_lockstep(); i++) tick(); }
static void rejoinreq(int s, uint32_t nonce) { V o; put_hdr(o, 10, s, g_sess_in, g_mock[s].pseq++); uint8_t b[4]; w32(b, nonce); o.insert(o.end(), b, b + 4); push(s, o); }
static void rel1(int s, int t, int v) { uint8_t b = (uint8_t)v; mock_rel(s, t, &b, 1); }
static int control() { host(3); ticks(300); return !mp5net_lockstep() || mp5net_frame() < 290; }
/* one of three guests says goodbye with the reason "out of sync" */
static int bye_desync() { host(3); ticks(60); rel1(2, BYE, MP5NET_END_DESYNC); settle(3); ticks(5); printf("     the host's party: %s\n", mp5net_lockstep() ? "goes on" : mp5net_end_text()); return !mp5net_lockstep(); }
static uint8_t evil[412], good[412];
static void apart(int s) { uint8_t m[8]; const int f = mp5net_frame() - 1; w32(m, (uint32_t)f); w32(m + 4, 0xBAD); mp5net_tick_checksum(f, 0x600D); mock_rel(s, REQ, m, 8); settle(2); }
/* guest 2 says "out of sync", "I am at the turn boundary", and nobody has seen a difference; then the same with a made-up digest, so that a repair is ordered; at the boundary
 * it leads with its own data as well: whose board data does the whole party get? */
static bool g_follow = false; static int g_defiant = 0;   /* bit s: console s is at the boundary, but does not confirm */
static void rs_hook() { talk(); static uint64_t t; if (g_now_us - t < 40000) return; t = g_now_us;
    for (int s = 1; s <= 3; s++) if (s != 2 || !(g_defiant >> 8)) mock_rs_follow(s, good, sizeof good, true, !(g_defiant >> s & 1)); }
static void steer_hook() { talk(); static uint64_t t; if (g_now_us - t < 40000) return; t = g_now_us;
    if (g_follow) { mock_rs_follow(1, good, sizeof good); mock_rs_follow(3, good, sizeof good); }
    const int lead = (g_epoch + 6) & 0xFC | 2; mock_rs(2, RSF_READY | RSF_PROM | RSF_ACK | RSF_LEAD | RSF_PROP, lead, lead, lead, lead, 0, 0, evil, sizeof evil); mock_rs(2, RSF_READY | RSF_DONE, lead, lead, lead, lead, 0, 0, evil, sizeof evil); mock_rs_follow(2, evil, sizeof evil); }
static int steer() { host(3); ticks(60); memset(evil, 0xEE, sizeof evil); memset(good, 0x11, sizeof good); mock_rel(2, REQ, NULL, 0); g_service_hook = steer_hook; int worst = -1;
    for (int round = 0; round < 2; round++) { for (int n = 0; n < 600 && mp5net_lockstep(); n++) { tick(); worst = mp5net_resync_behind_ms() > worst ? mp5net_resync_behind_ms() : worst; } if (!round) apart(2); }
    printf("     the host's game leaves its turn: %s; repair ordered: %d\n", worst >= 3000 ? "yes" : "no", mp5net_resync_pending()); if (worst >= 3000 || !mp5net_lockstep()) return 1; if (!mp5net_resync_pending()) return 7;
    g_follow = true; uint8_t out[2048]; int len = 0; uint32_t seed = 0; const int rc = mp5net_resync_boundary(good, sizeof good, out, sizeof out, &len, &seed); const bool own = rc == 1 && len == (int)sizeof good && !memcmp(out, good, sizeof good); printf("     the host's board data now: %s (result %d)\n", own ? "its own" : "not its own", rc); return !own; }
/* guest 2 is at every boundary and never agrees (and sends the old protocol's ABORT); a party that is really apart */
static int refuse(int defiant) { apart(2); ticks(20); if (!mp5net_resync_pending()) exit(7); g_defiant = defiant; g_service_hook = rs_hook; uint8_t out[2048]; int l; uint32_t sd; const uint64_t t0 = g_now_us; const int rc = mp5net_resync_boundary(good, sizeof good, out, sizeof out, &l, &sd); g_service_hook = talk; printf("     boundary: result %d after %d s, failed attempts still counted %d\n", rc, (int)((g_now_us - t0) / 1000000), mp5net_resync_fails()); for (int s = 1; s <= 3; s++) { g_mock[s].sent = 0; } return rc; }
static int aborts() { host(3); ticks(60); for (int i = 0; i < 4; i++) { rel1(2, ABORT, 1); settle(1); } const int bad = refuse(1 << 2) != 1; ticks(60); Mp5netConsoleInfo a, b, c; mp5net_console_info(1, &a); mp5net_console_info(2, &b); mp5net_console_info(3, &c); printf("     out: %d %d %d\n", a.dropped, b.dropped, c.dropped); return bad || !mp5net_lockstep() || mp5net_frame() < 50 || a.dropped || !b.dropped || c.dropped || mp5net_resync_fails(); }
/* one failure, one success, one failure: hours may lie between them */
static int fails_add_up() { host(3); ticks(60); const int a = refuse(1 << 2), fa = mp5net_resync_fails(); ticks(60); g_mock[2].active = false; uint8_t m[8]; const int f = mp5net_frame() - 1; w32(m, (uint32_t)f); w32(m + 4, 0xBAD); mp5net_tick_checksum(f, 0x600D);
    { V o; put_hdr(o, 1, 3, g_sess_in, g_mock[3].pseq++); uint8_t t[22]; w32(t, (uint32_t)f); w32(t + 4, 0); t[8] = 0; t[9] = 1; w32(t + 10, 0); w32(t + 14, (uint32_t)f); w32(t + 18, 0xBAD); o.insert(o.end(), t, t + 22); push(3, o); settle(2); } ticks(20); if (!mp5net_resync_pending()) return 7;
    g_defiant = 1 << 3 | 0x100; g_service_hook = rs_hook; uint8_t out[2048]; int l; uint32_t sd; const int c = mp5net_resync_boundary(good, sizeof good, out, sizeof out, &l, &sd); g_service_hook = talk; printf("     repaired %d (counted %d), repaired %d: counted %d\n", a, fa, c, mp5net_resync_fails()); return !(a == 1 && c == 1 && !fa && !mp5net_resync_fails() && mp5net_lockstep()); }
/* guest 2 was dropped, asks to come back again and again and never gets to the boundary */
static void ask_hook() { talk(); static uint64_t t; if (g_now_us - t > 100000) { t = g_now_us; rejoinreq(2, 77); } }
static void hold_hook() { ask_hook(); static uint64_t t; if (g_now_us - t < 40000) return; t = g_now_us; mock_rs_follow(1, good, sizeof good); mock_rs_follow(3, good, sizeof good); }
static int hold() { host(3); ticks(60); g_mock[2].active = false; g_mute = 4; for (int i = 0; i < 2000 && mp5net_drop_frame(2) < 0; i++) tick(); if (mp5net_drop_frame(2) < 0) return 0; g_service_hook = ask_hook; ticks(30); if (!mp5net_resync_pending()) return 7; uint8_t out[2048]; int l; uint32_t sd; g_service_hook = hold_hook; const uint64_t t0 = g_now_us; const int rc = mp5net_resync_boundary(good, sizeof good, out, sizeof out, &l, &sd); const int s = (int)((g_now_us - t0) / 1000000); printf("     the others stood at the boundary for %d s, result %d, failures counted %d\n", s, rc, mp5net_resync_fails()); return s > 25 || rc < 0; }
/* guest 2 keeps talking but sends no more inputs (its game thread hangs in a way that still pumps, or on purpose) */
static void ping_hook() { talk(); static uint64_t t; if (g_now_us - t > 200000) { t = g_now_us; ping(2); } }
static int pings_only() { host(3); ticks(60); g_mock[2].active = false; g_service_hook = ping_hook; ticks(200); Mp5netConsoleInfo ci; mp5net_console_info(2, &ci); printf("     %s\n", ci.dropped ? "guest 2 was dropped, the party goes on" : mp5net_lockstep() ? "goes on" : mp5net_end_text()); return !mp5net_lockstep(); }
/* L15: guest 1 asks whether the silent host may go, gets the yes, and sends the order 6 s later, when the host is back */
static int late_order(int wait_s) { guest(2, 2 | 8); ticks(30); g_mock[0].active = false; g_mute = 1; uint64_t t = g_now_us; while (g_now_us - t < 1700000) { settle(1); } uint8_t q[5]; q[0] = 1; w32(q + 1, 5); mock_rel(1, QUERY, q, 5); settle(3); g_mute = 0; t = g_now_us; while (g_now_us - t < (uint64_t)wait_s * 1000000ull) { settle(20); } uint8_t d[5]; d[0] = 1; w32(d + 1, (uint32_t)(g_mock[0].sent - 1)); mock_rel(1, DROP, d, 5); settle(3); Mp5netConsoleInfo ci; mp5net_console_info(0, &ci); return ci.dropped; }
static int l15() { return late_order(6); }
static int l15_control() { return !late_order(2); }
/* the same yes, but the console that asked dies before it can give the order, and the host is back: does this console hear the host's inputs again? */
static int frozen_for_ever() { guest(2, 2 | 8); ticks(30); g_mock[0].active = false; g_mute = 1; uint64_t t = g_now_us; while (g_now_us - t < 1700000) { settle(1); } uint8_t q[5]; q[0] = 1; w32(q + 1, 5); mock_rel(1, QUERY, q, 5); settle(3);
    g_mute = 0; g_mock[0].active = true; t = g_now_us; for (int i = 0; i < 20; i++) settle(20); const int f = mp5net_frame(); ticks(40); printf("     frames after the host came back: %d%s\n", mp5net_frame() < 0 ? 0 : mp5net_frame() - f, mp5net_lockstep() ? "" : " (the party ended)"); return !mp5net_lockstep() || mp5net_frame() - f < 30; }
/* this console was dropped and is coming back; the first attempt of the party at the boundary fails after the data went out */
static int rj_step; static void rj_hook() { static uint64_t t;  if (g_now_us - t < 100000) return; t = g_now_us; rj_step++; ping(0); if (rj_step >= 3 && rj_step < 8) { uint8_t b[412] = {1}; const bool all = rj_step >= 5; mock_rs(0, RSF_READY | RSF_PROM | RSF_LEAD | (all ? RSF_PROP | RSF_ACK : 0), 4, 4, 4, all ? 4 : 0, 0, all ? 2 : 0, b, 412); } }
static int rejoin_abort() { guest(1, 0); ticks(30); g_mock[0].active = false; { V o; put_hdr(o, 9, 0, g_sess_in, g_mock[0].pseq++); o.push_back(2); push(0, o); push(0, o); settle(3); } if (mp5net_state() != MP5NET_ENDED || !mp5net_rejoin_possible()) return 7;
    if (mp5net_rejoin_begin() != 0) return 7; const uint32_t nonce = 0x5EED0001u; { V o; put_hdr(o, 11, 0, g_sess_in, g_mock[0].pseq++); uint8_t b[6]; w32(b, nonce); b[4] = 0; b[5] = 0; o.insert(o.end(), b, b + 6); push(0, o); } g_service_hook = rj_hook; uint8_t out[2048]; int l; uint32_t sd; const int rc = mp5net_rejoin_boundary(out, sizeof out, &l, &sd);
    printf("     result %d, \"%s\", asking again is %s\n", rc, mp5net_end_text(), mp5net_rejoin_possible() ? "possible" : "not possible"); return rc <= 0 && !mp5net_rejoin_possible(); }
/* L14: the version text of a refusing host */
static int l14() { init(); HdnetAddr h = mock_addr(0); mp5net_join(&h); settle(2); V o; put_hdr(o, 8, 0, 0, 0); o.push_back(MP5NET_END_INCOMPATIBLE); o.push_back(1); for (int i = 0; i < MP5NET_VERSION_MAX; i++) o.push_back((uint8_t)(i % 2 ? 0x1F : 0x9B)); o.resize(o.size() + 8); push(0, o); settle(2); const char* s = mp5net_end_text(); if (!s[0]) return 7; for (; *s; s++) if ((unsigned char)*s < 32 || (unsigned char)*s > 126) return 1; return 0; }


/* ---- docs/REVIEW-NET-1224.md: a second reviewer's attacks ------------------------------------------------------------------------------------------------------------ */
/* A1: guest 2 says "carried out" (RS_DONE) for a decision that nobody promised or confirmed.  (steer() above sends that packet too, but overwrites it with an ordinary state
 * before the engine looks at it.)  maker: the console whose number it uses.  As nobody else follows, a party that keeps the rule waits, and then goes on without guest 2 or with its own data. */
static int g_maker = 2, g_done_drop = 0;
static void done_hook() { talk(); static uint64_t t; if (g_now_us - t < 40000) return; t = g_now_us; for (int s = 1; s <= 3; s++) if (s != 2 && g_mock[s].present) mock_rs_follow(s, good, sizeof good);
    const int num = ((g_epoch + 4) & 0xFC) | g_maker; mock_rs(2, RSF_READY | RSF_DONE, 0, 0, 0, num, g_done_drop, 0, evil, sizeof evil); }
static int forged_done(int guests, int maker, int drop) { host(guests); ticks(60); memset(evil, 0xEE, sizeof evil); memset(good, 0x11, sizeof good); apart(2); ticks(20); if (!mp5net_resync_pending()) return 7;
    g_maker = maker; g_done_drop = drop; g_service_hook = done_hook; uint8_t out[2048]; int len = 0; uint32_t sd; const uint64_t t0 = g_now_us; const int rc = mp5net_resync_boundary(good, sizeof good, out, sizeof out, &len, &sd); Mp5netConsoleInfo c; mp5net_console_info(1, &c);
    const bool own = rc == 1 && !memcmp(out, good, sizeof good); printf("     after %d ms: result %d, the host plays on with %s data, guest 1 is %s\n", (int)((g_now_us - t0) / 1000), rc, own ? "its own" : "GUEST 2's", c.dropped ? "OUT" : "in"); return !own || c.dropped; }
static int done_own() { return forged_done(3, 2, 0); }
static int done_ghost() { return forged_done(2, 3, 1 << 1); }
/* A2: guest 2 answers every number of the leader with a promise for a higher one */
static void climb_hook() { talk(); static uint64_t t; if (g_now_us - t < 40000) return; t = g_now_us; for (int s = 1; s <= 3; s += 2) mock_rs_follow(s, good, sizeof good);
    const int lead = g_rs.size() >= 14 && (g_rs[0] & RSF_LEAD) ? g_rs[3] : g_epoch; mock_rs(2, RSF_READY | RSF_PROM, lead + 12, 0, 0, 0, 0, 0, good, sizeof good); }
static int climb() { host(3); ticks(60); memset(good, 0x11, sizeof good); apart(2); ticks(20); if (!mp5net_resync_pending()) return 7; g_service_hook = climb_hook; uint8_t out[2048]; int len; uint32_t sd; const uint64_t t0 = g_now_us;
    const int rc = mp5net_resync_boundary(good, sizeof good, out, sizeof out, &len, &sd); printf("     after %d ms: result %d %s\n", (int)((g_now_us - t0) / 1000), rc, mp5net_lockstep() ? "" : mp5net_end_text()); return rc != 1; }
/* A3: guest 3 drops out for real; guest 2 answers the question about its frames with a frame that nobody has */
static void lie_hook() { const bool q = g_query_seen; g_query_seen = false; talk(); if (!q) return; for (int s = 1; s <= 2; s++) { uint8_t d[9]; w32(d, g_query_nonce); d[4] = g_query_mask; w32(d + 5, (uint32_t)(g_mock[3].sent - 1 + (s == 2 ? 40 : 0))); mock_rel(s, 10, d, 9); } }
static int have_lie() { host(3); ticks(60); g_mock[3].active = false; g_mute = 8; g_service_hook = lie_hook; ticks(400); Mp5netConsoleInfo c, d; mp5net_console_info(3, &c); mp5net_console_info(2, &d); printf("     guest 3 (last frame %d, agreed %d) %s, guest 2 %s, frame %d, %s\n", g_mock[3].sent - 1, mp5net_drop_frame(3), c.dropped ? "dropped" : "there", d.dropped ? "dropped" : "there", mp5net_frame(), mp5net_lockstep() ? "the party goes on" : mp5net_end_text()); return !mp5net_lockstep(); }
/* A4: a host's START that gives this console (which brought two players) one seat, so that its second one is seat 4 of 0..3 */
static int seat_lie() { mocks_reset(); Mp5netConfig c = base_cfg(2); Mp5netCallbacks cb; cb.on_event = on_ev; cb.on_stall = on_stall_cb; cb.ud = NULL; if (mp5net_init(&c, &cb) != 0) exit(9); g_service_hook = talk;
    HdnetAddr h = mock_addr(0); for (int s = 0; s < 3; s++) g_mock[s].present = true; g_sess_in = 0x1234ABCDu; mp5net_join(&h); settle(2); mock_welcome(3, 1); settle(2); g_lie_seats = 1; mock_host_start(3, NULL, 0, 6); settle(3);
    const int last = mp5net_local_first_seat() + mp5net_local_seats() - 1; printf("     state %d, this console's last seat: %d\n", (int)mp5net_state(), last); return mp5net_state() == MP5NET_READY && last > 3; }
/* A5: the console slept before it went online (the power thread tells the engine at every waking, also when no session exists): the first room must not end for it */
static int old_sleep() { mp5net_note_sleep(); init(); mp5net_host(); mock_join(1, 1, "Guest"); settle(3); const int h = mp5net_state(); mp5net_shutdown(); mp5net_note_sleep(); init(); HdnetAddr a = mock_addr(0); mp5net_join_slot(&a, 1); settle(1); const int j = mp5net_state();
    printf("     host: state %d, guest: state %d %s\n", h, j, mp5net_end_text()); if (h != MP5NET_HOSTING || j != MP5NET_JOINING) return 1; mp5net_note_sleep(); settle(1); return mp5net_state() != MP5NET_ENDED ? 7 : 0; /* (a sleep during it still counts) */ }
/* A6: this console's Wi-Fi is away for two seconds (the link watch then declares the link lost): the others keep its place for 20 s and more, can it come back? */
static int link_blink() { host(3); ticks(60); g_tx_broken = true; tick(); g_tx_broken = false; printf("     state %d, reason %d (%s), rejoin %s\n", (int)mp5net_state(), mp5net_end_reason(), mp5net_end_text(), mp5net_rejoin_possible() ? "possible" : "not possible"); return !mp5net_lockstep() && !mp5net_rejoin_possible(); }
struct T { const char* id; const char* what; int (*fn)(); };
static const T kT[] = { {"--", "a party of four made-up consoles plays (control)", control}, {"L14", "a refusing host's version text is clean", l14}, {"L15", "a drop order 6 s after the yes does nothing", l15}, {"L15", "a drop order 2 s after the yes works (control)", l15_control},
    {"N5", "one guest's goodbye cannot end the party of the others", bye_desync}, {"N6", "one guest cannot give everybody its own board data", steer}, {"N5", "one guest's ABORTs cannot end the party", aborts}, {"N7", "a failure long ago does not count after a repair", fails_add_up},
    {"N8", "a dropped console cannot hold the others at the boundary for more than 25 s", hold}, {"N10", "a console that talks but sends no inputs is dropped, the party goes on", pings_only}, {"N15", "a yes without an order does not shut a console out for ever", frozen_for_ever}, {"N11", "a rejoin whose first attempt fails can be tried again", rejoin_abort},
    {"A1", "one guest cannot say that its own decision was carried out", done_own}, {"A1", "nor one in the name of a place where nobody is", done_ghost}, {"A2", "one guest cannot make the leader count until the party ends", climb},
    {"A3", "a made-up answer about a dropped console's frames cannot end the party", have_lie}, {"A4", "a host cannot give a console seats past the fourth", seat_lie}, {"A5", "a sleep before the session does not end it", old_sleep}, {"A6", "a console whose link was lost for a moment can come back", link_blink} };
int main(int argc, char** argv) { setvbuf(stdout, NULL, _IONBF, 0); int bad = 0; for (const T& t : kT) { if (argc > 1 && strcmp(argv[1], t.id)) continue; fflush(stdout); pid_t p = fork(); if (!p) { alarm(60); _exit(t.fn()); } int st = 0; waitpid(p, &st, 0); const bool ok = WIFEXITED(st) && WEXITSTATUS(st) == 0; bad += !ok; printf("%s %-4s %s%s\n", ok ? "held" : "OPEN", t.id, t.what, WIFSIGNALED(st) ? " (crash)" : WIFEXITED(st) && WEXITSTATUS(st) > 1 ? " (setup)" : ""); } printf("review_net: %d open\n", bad); return bad; }
