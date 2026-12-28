/* Rules a console must keep whatever another console sends (docs/NETSEC.md).  Each check runs in its own process; exit code = number that failed.
 * A check that fails names the finding it belongs to; it must pass once that finding is fixed. */
#include <deque>
#include <vector>
#include <stdlib.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>
#define hdnet_tx_udp_create unused_udp_create
#include "../fuzz_net_env.h"
#undef hdnet_tx_udp_create
static std::vector<uint8_t> g_bcast;
struct TapTx : FuzzTx { int broadcast(const void* d, size_t n) override { g_bcast.assign((const uint8_t*)d, (const uint8_t*)d + n); return (int)n; } };
HdTx* hdnet_tx_udp_create(void) { return new TapTx(); }

static void host(int guests, bool run) {
    mocks_reset(); Mp5netConfig c = base_cfg(1); Mp5netCallbacks cb; cb.on_event = on_ev; cb.on_stall = on_stall_cb; cb.ud = NULL;
    if (mp5net_init(&c, &cb) != 0) exit(9);
    mp5net_lan_listen(1); mp5net_resync_enable(true); g_service_hook = mock_service; mp5net_host();
    for (int s = 1; s <= guests; s++) { mock_join(s, 1, "Guest"); settle(2); }
    if (mp5net_console_count() != guests + 1) exit(8);
    if (run) { if (mp5net_host_start(1, 5, NULL, 0) != 0) exit(7); mock_begin_all(); settle(2); if (mp5net_begin() != 0) exit(6); for (int s = 1; s <= guests; s++) g_mock[s].active = true; settle(3); if (!mp5net_lockstep()) exit(5); }
}
static bool plain(const char* s) { if (!s[0]) return false; for (; *s; s++) if ((unsigned char)*s < 32 || (unsigned char)*s > 126) return false; return true; }
static const char kBad[] = "\x0f\x0f\x1f\xff\x0e\x1e" "A";

static int t_join_name() { host(0, false); mock_join(1, 1, kBad); settle(3); Mp5netConsoleInfo ci; if (!mp5net_console_info(1, &ci)) return 0; return !plain(ci.name); }
static int t_beacon_name() {
    host(0, false); std::vector<uint8_t> o; put_hdr(o, 7, 0, 0, 0); uint8_t m[4 + MP5NET_NAME_MAX + 4]; memset(m, 0, sizeof m); w32(m, MP5NET_BEACON_MAGIC); snprintf((char*)m + 4, MP5NET_NAME_MAX, "%s", kBad);
    o.insert(o.end(), m, m + sizeof m); push(3, o); settle(2); Mp5netLanEntry e[8]; int n = mp5net_lan_list(e, 8); if (n == 0) return 0; return !plain(e[0].name);
}
static int t_take_over() { /* another machine that knows the session id names itself console 1 */
    host(2, false); Mp5netConsoleInfo a, b; mp5net_console_info(1, &a); std::vector<uint8_t> o; put_hdr(o, 6, 1, g_sess_in, 9); push(6, o); settle(2); mp5net_console_info(1, &b); return a.addr.ip != b.addr.ip || a.addr.port != b.addr.port; }
static int t_beacon_session() { host(0, false); g_bcast.clear(); for (int i = 0; i < 400 && g_bcast.empty(); i++) settle(1); if (g_bcast.size() < 8) return 2; uint32_t s = (uint32_t)g_bcast[4] | (uint32_t)g_bcast[5] << 8 | (uint32_t)g_bcast[6] << 16 | (uint32_t)g_bcast[7] << 24; return s == kHostSession; }
static int t_drop_host() { /* the last guest says that the talking host (this console) and guest 1 are gone */
    host(2, true); uint8_t d[9]; d[0] = 3; w32(d + 1, 5); w32(d + 5, 5); mock_rel(2, 11, d, 9); settle(3); return mp5net_state() == MP5NET_ENDED; }
static int t_drop_order_me() { /* the next console in line says, alone, that the host (this console) is dropped; the other guest says nothing of the kind */
    host(2, true); uint8_t d[5]; d[0] = 1; w32(d + 1, 5); mock_rel(1, 11, d, 5); settle(3); return mp5net_state() == MP5NET_ENDED; }
static int t_dropped_note() { host(2, true); std::vector<uint8_t> o; put_hdr(o, 9, 2, g_sess_in, 50); o.push_back(1); push(2, o); settle(3); return mp5net_state() == MP5NET_ENDED; }
static int t_real_drop() { /* control: a guest that really is silent is still dropped */
    host(2, true); g_mock[2].active = false; for (int i = 0; i < 400 && mp5net_drop_frame(2) < 0; i++) { Mp5Pad l[4], q[4]; uint8_t st[4]; memset(l, 0, sizeof l); if (mp5net_tick_begin(l, q, st)) mp5net_tick_end(); g_now_us += 16667; }
    Mp5netConsoleInfo ci; mp5net_console_info(2, &ci); return !(ci.dropped && mp5net_lockstep()); }
static int t_rframe() { /* a guest's frame number of INT_MAX, then the turn boundary (UBSan stops on the overflow) */
    host(1, true); g_mock[1].active = false; std::vector<uint8_t> o; put_hdr(o, 1, 1, g_sess_in, 60); uint8_t t[10]; w32(t, 0x7FFFFFFFu); w32(t + 4, 0); t[8] = 0; t[9] = 1; o.insert(o.end(), t, t + 10); uint8_t z[12]; w32(z, 0xFFFFFFFFu); w32(z + 4, 0xFFFFFFFFu); w32(z + 8, 0); o.insert(o.end(), z, z + 12); push(1, o); settle(2);
    mp5net_resync_request(); uint8_t mine[16] = {0}, out[64]; int ol = 0; uint32_t s = 0; (void)mp5net_resync_boundary(mine, 16, out, sizeof out, &ol, &s); return 0; }

struct T { const char* id; const char* what; int (*fn)(); };
static const T kT[] = {
    {"H1", "a joining player's name has no control codes", t_join_name}, {"H1", "a beacon's name has no control codes", t_beacon_name},
    {"H4", "an unknown machine cannot become console 1", t_take_over}, {"H4", "a beacon does not show the session id", t_beacon_session},
    {"M5", "a guest cannot drop the host that is talking", t_drop_host}, {"M5", "one guest's drop order for this console alone cannot end its party", t_drop_order_me}, {"M5", "one guest's note cannot end this console's party", t_dropped_note},
    {"--", "a silent guest is still dropped (control)", t_real_drop}, {"L11", "a huge frame number does not overflow", t_rframe}};
int main() {
    int bad = 0;
    for (const T& t : kT) {
        fflush(stdout); pid_t p = fork();
        if (!p) { alarm(60); _exit(t.fn()); }
        int st = 0; waitpid(p, &st, 0); const bool ok = WIFEXITED(st) && WEXITSTATUS(st) == 0; bad += !ok;
        printf("%s %-4s %s (%s %d)\n", ok ? "PASS" : "FAIL", t.id, t.what, WIFEXITED(st) ? "exit" : "signal", WIFEXITED(st) ? WEXITSTATUS(st) : WTERMSIG(st));
    }
    printf("identity: %d of %zu failed\n", bad, sizeof kT / sizeof kT[0]); return bad;
}
