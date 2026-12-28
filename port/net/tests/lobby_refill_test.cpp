/* A place in the lobby that is filled again: a guest leaves, another one gets its slot.  The two guests that talk to each other have to start their message channel at 1 on
 * both sides.  Before, the one that stayed waited for the old guest's next number: "ready" and BEGIN of the new one never arrived and the party could not begin.
 * The real engine, made-up clock and peers (fuzz_net_env.h).  Run by review_net.sh. */
#include <stdlib.h>
#include <deque>
#include <vector>
#include "fuzz_net_env.h"
static int g_bad;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); g_bad++; } } while (0)
/* the host's roster: consoles 0 and 1 (this one), and 2 when `two` */
static void roster(bool two) {
    std::vector<uint8_t> r(1 + 4 * (1 + MP5NET_NAME_MAX + 4 + 2 + 1 + 8), 0);
    r[0] = two ? 3 : 2;
    for (int i = 0; i < 4; i++) {
        uint8_t* e = &r[1 + (size_t)i * (1 + MP5NET_NAME_MAX + 15)];
        e[0] = i < 2 || (i == 2 && two); snprintf((char*)e + 1, MP5NET_NAME_MAX, "P%d", i);
        w32(e + 1 + MP5NET_NAME_MAX, mock_addr(i).ip); w16(e + 5 + MP5NET_NAME_MAX, mock_addr(i).port); e[7 + MP5NET_NAME_MAX] = 1;
    }
    mock_rel(0, 2 /*R_ROSTER*/, r.data(), (int)r.size()); settle(2);
}
static int heard_from() { uint8_t t, b[64]; int from = -1; return mp5net_app_recv_from(&t, b, sizeof b, &from) >= 0 ? from : -1; }
static void say(uint8_t v) { mock_rel(2, 0x10, &v, 1); settle(1); }
int main() {
    mocks_reset(); Mp5netConfig c = base_cfg(1); Mp5netCallbacks cb; cb.on_event = on_ev; cb.on_stall = on_stall_cb; cb.ud = NULL;
    if (mp5net_init(&c, &cb) != 0) return 9;
    HdnetAddr h = mock_addr(0); g_sess_in = 0x1234ABCDu; g_mock[0].present = g_mock[2].present = true;
    mp5net_join(&h); settle(2); mock_welcome(1, 1); settle(2);
    roster(true); CHECK(mp5net_console_count() == 3);
    for (int i = 0; i < 5; i++) { say((uint8_t)i); CHECK(heard_from() == 2); }
    roster(false); CHECK(mp5net_console_count() == 2);
    g_mock[2].relseq = 1; roster(true); CHECK(mp5net_console_count() == 3);
    say(9); CHECK(heard_from() == 2);
    mp5net_shutdown(); printf("lobby_refill_test: %s\n", g_bad ? "FAILED" : "passed"); return g_bad != 0;
}
