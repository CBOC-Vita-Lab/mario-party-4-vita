/* M5-3 wire fuzzing of the lockstep engine (port/net/mp5net_core.cpp): every datagram parser (join, START + block chunks, reliable messages,
 * pad frames, forwards, drop agreement, beacons, rejects, digests) in 8 session states, host and client side. See fuzz_common.h for the driver.
 * Input = [scenario][flags][steps...]; step = [ctl][dt][kind][plen][payload]: ctl bits 0-3 mock peers that send valid input this step, bit4 run a
 * frame (tick_begin/checksum/tick_end), bit5 call every query function, bit6 a rare API call (dt&7 picks it), bit7 dt is in 100 ms units.
 * kind: 0 raw datagram, 1 framed (type,from,addr,body), 2 REL (valid seq), 3 REL (explicit seq/len), 4 INPUT, 5 JOIN, 6 BEACON, 7 REJECT/FWD/FWDREQ/PING/DROPPED/REJOINREQ/REJOINACK/P_RS. */
#include "fuzz_common.h"
#include "fuzz_net_env.h"
#include "fuzz_net_steps.h"

/* scenario byte bits 4 and 5 (docs/REVIEW-NET-1223.md): the rest of the input reaches the engine WHILE it waits inside a turn boundary, where most of the exchange's
 * messages count at all.  0 as before; 1 the boundary of a console at the end of its turn; 2 of one that leaves its own turn (skip); 3 of one that was dropped and comes
 * back.  A packet every second wait step; the wait has to end by itself, and what it hands out has to fit. */
static const uint8_t* f_d; static size_t f_n, f_pos; static bool f_in; static int f_scen; static uint64_t f_stat[4][2], f_skips;
static void feed_hook(void) {
    mock_service();
    static unsigned k; if (f_in || (++k & 1) || f_pos + 4 > f_n) return;
    f_in = true;   /* only the packet of the step: no clock, no frame, no other call from inside the engine */
    uint8_t one[4 + 255]; const int plen = f_d[f_pos + 3]; size_t len = 4 + (size_t)plen; if (len > f_n - f_pos) len = f_n - f_pos;
    memcpy(one, f_d + f_pos, len); one[0] &= 0x0F; one[1] = 0; feed_only = true; size_t pos = 0; step_run(one, len, &pos, f_scen); feed_only = false; f_pos += len;
    f_in = false;
}
static void boundary(const uint8_t* d, size_t n, size_t* pos, int scen, int mode) {
    static uint8_t mine[472], out[2048]; int ol = -7; uint32_t ns = 0; int rc;
    f_d = d; f_n = n; f_pos = *pos; f_scen = scen;
    if (!mp5net_lockstep()) return;
    if (mode == 3) {   /* everybody says that this console was dropped */
        for (int s = 0; s < 4; s++) if (g_mock[s].present) { std::vector<uint8_t> o; put_hdr(o, 9, s, g_sess_in, g_mock[s].pseq++); o.push_back((uint8_t)(1 << mp5net_my_slot())); push(s, o); }
        settle(2);
        if (mp5net_rejoin_begin() != 0) return;
        for (int s = 0; s < 4; s++) { const uint32_t v = 0x5EED0001u; g_mock[s].relseq = (uint16_t)(0x4000u | ((v ^ v >> 16) & 0x3FFFu)); g_acked[s] = (uint16_t)(g_mock[s].relseq - 1); }
    } else mp5net_resync_request();
    const uint64_t t0 = g_now_us; g_service_hook = feed_hook;
    if (mode == 3) rc = mp5net_rejoin_boundary(out, sizeof out, &ol, &ns);
    else if (mode == 2) {   /* the others have another digest than this console and stand at the end of their turn: this one leaves its own */
        uint8_t m[8]; const int f = mp5net_frame() > 0 ? mp5net_frame() - 1 : 0; w32(m, (uint32_t)f); w32(m + 4, 0xBAD); mp5net_tick_checksum(f, 0x600D);
        for (int s = 0; s < 4; s++) if (g_mock[s].present) { mock_rel(s, 12, m, 8); mock_rs(s, RSF_READY, 0, 0, 0, 0, 0, 0, mine, sizeof mine); }
        settle(1); if (mp5net_resync_behind_ms() >= 0) f_skips++; mp5net_resync_offer(mine, sizeof mine); rc = mp5net_resync_skip(out, sizeof out, &ol, &ns); }
    else rc = mp5net_resync_boundary(mine, sizeof mine, out, sizeof out, &ol, &ns);
    g_service_hook = mock_service; *pos = f_pos; f_stat[mode][rc > 0]++;
    if (rc > 0 && (ol < 0 || ol > (int)sizeof out || !mp5net_lockstep() || mp5net_frame() != 0 || mp5net_resync_waiting())) abort();
    if (rc <= 0 && mp5net_resync_waiting()) abort();
    if (g_now_us - t0 > 2100000000ull) abort();   /* 30 minutes is the longest wait there is (a rejoiner, turn of the others) */
}

static void fuzz_one(const uint8_t* d, size_t n) {
    if (n < 2) return;
    int scen = d[0] & 7, seats = (d[1] & 3) + 1, blen = (d[1] >> 4) * 256;
    mocks_reset();
    mp5net_shutdown();
    Mp5netConfig cfg = base_cfg(seats);
    Mp5netCallbacks cb; cb.on_event = on_ev; cb.on_stall = on_stall_cb; cb.ud = NULL;
    if (mp5net_init(&cfg, &cb) != 0) abort();
    mp5net_lan_listen(1);
    mp5net_resync_enable((d[0] >> 3 & 1) != 0 || (d[0] >> 4 & 3));   /* M5-2: half of the runs heal a mismatch at a turn boundary instead of ending */
    g_service_hook = mock_service;
    std::vector<uint8_t> blk((size_t)blen); for (int i = 0; i < blen; i++) blk[(size_t)i] = (uint8_t)(i * 7 + d[1]);
    switch (scen) {
    case 0: mp5net_host(); break;
    case 1: mp5net_host(); mock_join(1, 1, "Ann"); settle(3); break;
    case 2: case 6:
        mp5net_host(); mock_join(1, 1, "Ann"); if (scen == 2) mock_join(2, 1, "Bob"); else g_mock[1].nseats = 1;
        settle(3);
        if (getenv("FUZZ_DEBUG")) fprintf(stderr, "  pre-start: state %d consoles %d seats_ok\n", (int)mp5net_state(), mp5net_console_count());
        if (mp5net_host_start(0xABCD, 5, blen ? blk.data() : NULL, blen) == 0) { mock_begin_all(); settle(2); mp5net_begin(); }
        break;
    case 3: { HdnetAddr h = mock_addr(0); g_mock[0].present = true; g_sess_in = 0x1234ABCDu; mp5net_join(&h); settle(2); break; }
    case 4: case 7: { HdnetAddr h = mock_addr(0); g_mock[0].present = true; g_sess_in = 0x1234ABCDu; mp5net_join(&h); settle(2); mock_welcome(1, 1); settle(2);
            if (scen == 7) { g_mock[2].present = true; mock_host_start(1, blk.data(), blen, 4); settle(3); } break; }
    default: { HdnetAddr h = mock_addr(0); g_mock[0].present = true; g_mock[2].present = true; g_sess_in = 0x1234ABCDu; mp5net_join(&h); settle(2); mock_welcome(1, 1); settle(2);
            mock_host_start(1, blk.data(), blen, 4); settle(3);
            if (mp5net_state() == MP5NET_READY) { g_mock[0].active = g_mock[2].active = true; mock_begin_all(); settle(2); mp5net_begin(); }
            break; }
    }
    if (getenv("FUZZ_DEBUG")) fprintf(stderr, "scenario %d: state %d consoles %d me %d\n", scen, (int)mp5net_state(), mp5net_console_count(), mp5net_my_slot());
    if (getenv("FUZZ_DEBUG")) for (int i = 0; i < 4; i++) { Mp5netConsoleInfo ci; if (mp5net_console_info(i, &ci)) fprintf(stderr, "   console %d seats %d first %d dropped %d\n", i, ci.nseats, ci.first_seat, ci.dropped); }
    size_t pos = 2;
    if (d[0] >> 4 & 3) { for (int i = 0; i < 4; i++) g_mock[i].active = g_mock[i].present; boundary(d, n, &pos, scen, d[0] >> 4 & 3); }
    int guard = 0;
    while (pos < n && guard++ < 600) step_run(d, n, &pos, scen);
    if (getenv("FUZZ_DEBUG")) for (int i = 0; i < 4; i++) { Mp5netConsoleInfo ci; if (mp5net_console_info(i, &ci)) fprintf(stderr, "   end: console %d rtt %d dropped %d frame %d state %d\n", i, ci.rtt_ms, ci.dropped, mp5net_frame(), (int)mp5net_state()); }
    poke();
    mp5net_shutdown();
}

/* ---- seeds: every parser reached once with a valid message ------------------------------------------------------------------------ */
static std::vector<Bytes> make_seeds(void) {
    std::vector<Bytes> seeds;
    /* a whole boundary of protocol 0x54, for a guest (scenario 5: this console is 1), the host (2) and one that comes back; the wrong side is mode 2 */
    auto rs = [](int slot, int how, int flags, int n, int drop, int back, const Bytes& data) { return cat(B({7, slot, how, flags, n, n, n, 15, n, drop, back}), data); };
    for (int mode = 1; mode <= 3; mode++) for (int scen = 2; scen <= 5; scen += 3) for (int big = 0; big <= 8; big += 8) {
        const int me = scen == 2 ? 0 : 1, lead = scen == 2 ? 1 : 0, n = 4 | lead, back = mode == 3 ? 1 << me : 0; const Bytes data(40, 'S'); Bytes in = B({scen | 8 | mode << 4, 0x10});
        if (mode == 3) put_step(in, 7, 0, 7, cat(B({6, lead}), cat(le32(0x5EED0001u), B({0, 0}))));   /* REJOINACK */
        if (scen == 2 && mode != 3) for (int k = 0; k < 10; k++) for (int s = 1; s < 3; s++) put_step(in, 7, 0, 7, rs(s, 6 | big, RSF_READY, 0, 0, 0, data));   /* everybody follows this console */
        for (int s = 0; s < 3; s++) if (s != me) put_step(in, 7, 0, 7, rs(s, 5 | big, RSF_READY, 0, 0, 0, data));
        for (int k = 0; k < 2; k++) put_step(in, 7, 0, 7, rs(lead, 5 | big, RSF_READY | RSF_PROM | RSF_LEAD, n, 0, 0, data));
        for (int k = 0; k < 2; k++) { put_step(in, 7, 0, 7, rs(lead, 5 | big, RSF_READY | RSF_PROM | RSF_LEAD | RSF_PROP | RSF_ACK, n, 0, back, data)); put_step(in, 7, 0, 7, rs(2, 5 | big, RSF_READY | RSF_PROM | RSF_ACK, n, 0, 0, data)); }
        for (int k = 0; k < 2; k++) put_step(in, 7, 0, 7, rs(lead, 5 | big, RSF_DONE, n, 0, back, data));
        for (int s = 0; s < 4; s++) put_step(in, 0x1F, 1, 7, B({2, 2}));
        seeds.push_back(in);
    }
    Bytes rosterbody(97, 0); rosterbody[0] = 2; rosterbody[1] = 1; rosterbody[1 + 21] = 1; rosterbody[1 + 21 + 20] = 1;
    Bytes input = cat(cat(le32(5), le32(3)), cat(B({2, 1}), Bytes(16, 7)));  /* rframe first count ns pads */
    input = cat(input, cat(cat(le32(2), le32(0xFFFFFFFFu)), le32(0)));
    Bytes joinb(46, 0); joinb[1] = 1; joinb[2] = 'Z';
    Bytes beac = cat(le32(MP5NET_BEACON_MAGIC), cat(Bytes(16, 'B'), B({2, 4, 3, 0})));
    Bytes rej = cat(B({4, 1}), Bytes(24 + 8, 0));
    for (int scen = 0; scen < 8; scen++) {
        Bytes in = B({scen, 0x10 | (scen == 2 ? 0 : scen & 3)});
        for (int s = 1; s <= 3; s++) put_step(in, 0x1F, 1, 4, cat(B({s}), input));
        put_step(in, 0x1F, 1, 2, cat(B({1, 2}), rosterbody));                 /* ROSTER */
        put_step(in, 0x1F, 1, 2, cat(B({0, 2}), rosterbody));
        put_step(in, 0x1F, 2, 2, B({1, 0x10, 1, 2, 3}));                      /* APP */
        put_step(in, 0x1F, 2, 2, B({1, 5, 4}));                               /* BYE reason 4 */
        put_step(in, 0x1F, 2, 2, B({2, 9, 0x06, 0x78, 0x56, 0x34, 0x12}));   /* DROP_QUERY mask 6 nonce */
        put_step(in, 0x1F, 2, 2, B({1, 11, 0x04, 5, 0, 0, 0}));              /* DROP mask 4 F=5 */
        put_step(in, 0x1F, 2, 2, B({1, 10, 0x78, 0x56, 0x34, 0x12, 0x04, 9, 0, 0, 0}));
        put_step(in, 0x1F, 2, 2, B({1, 8}));                                  /* KICK */
        put_step(in, 0x1F, 2, 2, B({0, 4, 5}));                               /* BEGIN */
        put_step(in, 0x1F, 2, 2, cat(B({1, 12}), cat(le32(1), le32(0xBAD))));  /* R_RS_REQ: a digest that differs */
        put_step(in, 0x1F, 2, 7, cat(B({5, 1}), le32(77)));                    /* REJOINREQ */
        put_step(in, 0x1F, 2, 7, rs(1, 5, RSF_READY, 0, 0, 0, Bytes(40, 'S'))); /* P_RS outside of a boundary */
        put_step(in, 0x1F, 2, 7, rs(1, 5, RSF_READY | RSF_REJOIN, 0, 0, 0, B({1})));
        put_step(in, 0x48, 12, 0, B({0}));                                    /* rare: resync enable */
        put_step(in, 0x4D, 13, 0, B({0}));                                    /* rare: resync request */
        put_step(in, 0x1F, 2, 7, B({0, 1, 2, 3, 4, 5, 6, 7}));                /* FWD / FWDREQ / PING / REJECT / DROPPED shapes */
        put_step(in, 0x1F, 2, 7, B({1, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13}));
        put_step(in, 0x1F, 2, 7, B({2, 1, 1, 0, 0, 0, 0}));
        put_step(in, 0x1F, 2, 7, cat(B({3, 0}), rej));
        put_step(in, 0x1F, 2, 7, B({4, 1, 0xF}));
        put_step(in, 0x1F, 2, 5, cat(B({3}), joinb));
        put_step(in, 0x1F, 2, 6, cat(B({3}), beac));
        put_step(in, 0x7F, 90, 0, B({0}));                                    /* silence for a while: reconnect / drop agreement */
        put_step(in, 0x10, 250, 0, B({0}));
        put_step(in, 0x30, 250, 0, B({0}));
        put_step(in, 0x70, 1, 0, B({4, 0}));
        seeds.push_back(in);
    }
    return seeds;
}

int main(int argc, char** argv) { const int rc = fuzz_main(argc, argv, "core", fuzz_one, make_seeds()); for (int m = 1; m < 4; m++) printf("core: boundary kind %d: %llu ended without, %llu with board data\n", m, (unsigned long long)f_stat[m][0], (unsigned long long)f_stat[m][1]); printf("core: %llu times on the wrong side\n", (unsigned long long)f_skips); return rc; }
