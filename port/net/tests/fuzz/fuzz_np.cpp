/* Fuzzing of the online transport's parsers (vendor/vlink/online): STUN, TURN, hole punching + sealed packets, UPnP / SSDP text, NAT-PMP / PCP.
 * Driver: ../fuzz_common.h.  Input = [mode][data...]:
 *   0 STUN answer   1 TURN client: a scripted server whose answers come from the input   2 two real Peers, packets flipped / replayed / forged in flight
 *   3 UPnP: HTTP answer, device description, SOAP error, SSDP answer, URL   4 NAT-PMP / PCP reply, "a.b.c.d:port" text
 * Checked besides the sanitizers: a Peer never hands up a frame its partner did not send, nor the same one twice; parsed strings are terminated. */
#include "../fuzz_common.h"
#include "vlink/online/np_natpmp.h"
#include "vlink/online/np_net.h"
#include "vlink/online/np_peer.h"
#include "vlink/online/np_stun.h"
#include "vlink/online/np_turn.h"
#include "vlink/online/np_upnp.h"
#include <memory>
#include <set>
using namespace NpNet;

struct Pk { Addr a; Bytes b; };
struct FakeUdp : Udp {
    std::vector<Pk> out;
    bool Open(uint16_t) override { return true; }
    void Close() override {}
    bool IsOpen() const override { return true; }
    int SendTo(const Addr& to, const void* d, size_t n) override { if (out.size() < 256) out.push_back({to, Bytes((const uint8_t*)d, (const uint8_t*)d + n)}); return (int)n; }
    int RecvFrom(Addr*, void*, size_t) override { return 0; }
    uint32_t LocalIp() override { return 0xC0A80102u; }
    uint16_t LocalPort() override { return 24506; }
};
static uint64_t g_ms, g_r;
static uint64_t now_fn(void*) { return g_ms; }
static bool rnd_fn(void*, void* o, size_t n) { for (size_t i = 0; i < n; i++) { g_r = g_r * 6364136223846793005ull + 1442695040888963407ull; ((uint8_t*)o)[i] = (uint8_t)(g_r >> 33); } return true; }
static Env env_of(Udp* u) { Env e; e.udp = u; e.now = now_fn; e.random = rnd_fn; return e; }
/* an exact-size heap copy, so that one byte too many is seen */
struct Exact { uint8_t* p; size_t n; Exact(const uint8_t* d, size_t k) : p((uint8_t*)malloc(k ? k : 1)), n(k) { if (k) memcpy(p, d, k); } ~Exact() { free(p); } };

static void do_stun(const uint8_t* d, size_t n) {
    uint8_t tx[12]; Addr a;
    { Exact e(d, n); (void)StunClient::ParseResponse(e.p, e.n, tx, &a); }
    if (n >= 2) { Bytes b = {0x01, 0x01, 0, 0, 0x21, 0x12, 0xA4, 0x42}; b.resize(20, 7); b.insert(b.end(), d, d + n); size_t body = (b.size() - 20) & ~(size_t)3; b.resize(20 + body); b[2] = (uint8_t)(body >> 8); b[3] = (uint8_t)body; Exact e(b.data(), b.size()); (void)StunClient::ParseResponse(e.p, e.n, tx, &a); }
}
/* step: [flags][type lo][len][attributes]: flags 1 = right transaction id, 2 = class error, 4 = data indication, 8 = add a valid integrity, 16 = +5 s, 32 = bind a peer */
static void do_turn(const uint8_t* d, size_t n) {
    FakeUdp u; Env e = env_of(&u); TurnClient t; Addr srv(0x01020304u, 3478); TurnConfig cfg;
    t.Start(&e, &srv, 1, "user", "pass", cfg);
    size_t pos = 0; int guard = 0;
    while (pos + 3 <= n && guard++ < 60) {
        const int fl = d[pos]; size_t len = d[pos + 2]; const int ty = d[pos + 1]; pos += 3;
        if (len > n - pos) len = n - pos;
        const uint8_t* at = d + pos; pos += len;
        Bytes m(20, 0);
        uint16_t mt = 0x0103;
        if (!u.out.empty() && u.out.back().b.size() >= 20) { const Bytes& q = u.out.back().b; mt = (uint16_t)((q[0] << 8 | q[1]) | ((fl & 2) ? 0x110 : 0x100)); if (fl & 1) memcpy(&m[8], &q[8], 12); }
        if (fl & 4) mt = 0x0017;
        if (fl & 0x40) mt = (uint16_t)(ty | (ty & 1) << 8);
        m[0] = (uint8_t)(mt >> 8); m[1] = (uint8_t)mt; m[4] = 0x21; m[5] = 0x12; m[6] = 0xA4; m[7] = 0x42;
        m.insert(m.end(), at, at + (len & ~(size_t)3));
        size_t L = m.size(); m[2] = (uint8_t)((L - 20) >> 8); m[3] = (uint8_t)(L - 20);
        if (fl & 8) { uint8_t key[16]; TurnClient::LongTermKey(key, "user", "r", "pass"); m.resize(L + 24); if (TurnClient::AddIntegrity(m.data(), &L, m.size(), key)) m.resize(L); }
        Exact x(m.data(), m.size());
        const uint8_t* in = NULL; size_t inl = 0; Addr pr;
        if (t.HandlePacket(srv, x.p, x.n, &in, &inl, &pr) == 2 && (in < x.p || in + inl > x.p + x.n)) abort();
        if (fl & 32) (void)t.BindPeer(fl >> 6, Addr(0x05060700u + (uint32_t)ty, 4000));
        g_ms += (fl & 16) ? 5000 : 20;
        t.Tick();
        if (strlen(t.Error()) > 127) abort();
        if (u.out.size() > 200) u.out.erase(u.out.begin(), u.out.end() - 4);
    }
    t.Release();
}
static void do_peer(const uint8_t* d, size_t n) {
    if (n < 1) return;
    FakeUdp ua, ub; Env ea = env_of(&ua), eb = env_of(&ub); std::unique_ptr<Peer> A(new Peer), B(new Peer);
    const Addr aa(0x0A000001u, 1000), ab(0x0A000002u, 2000);
    PeerParams pa, pb; memset(pa.key, 0x5A, 32); memcpy(pb.key, pa.key, 32); if (d[0] & 1) pb.key[0] ^= 1;
    pa.mySlot = 0; pa.peerSlot = 1; pb.mySlot = 1; pb.peerSlot = 0; pa.cookie = pb.cookie = 77; pa.tryLocal = pb.tryLocal = true;
    pa.cands[pa.nCands++] = Candidate(ab, CAND_LOCAL); pb.cands[pb.nCands++] = Candidate(aa, CAND_LOCAL);
    if (!A->Begin(&ea, pa) || !B->Begin(&eb, pb)) return;
    std::multiset<Bytes> sent; std::vector<Bytes> seen;
    auto drain = [&] { uint8_t f[1500]; int k; while ((k = A->PopFrame(f, sizeof f)) > 0) { auto it = sent.find(Bytes(f, f + k)); if (it == sent.end()) { fprintf(stderr, "np: a frame nobody sent, or twice\n"); abort(); } sent.erase(it); } };
    auto move = [&](bool flip, uint8_t where, uint8_t bit) {
        std::vector<Pk> x; x.swap(ub.out);
        for (auto& p : x) { if (seen.size() < 200) seen.push_back(p.b); if (flip && !p.b.empty()) p.b[where % p.b.size()] ^= bit ? bit : 1; Exact e(p.b.data(), p.b.size()); (void)A->OnPacket(ab, e.p, e.n); }
        x.clear(); x.swap(ua.out);
        for (auto& p : x) (void)B->OnPacket(aa, p.b.data(), p.b.size());
        uint8_t f[1500]; while (B->PopFrame(f, sizeof f) > 0) {}
        drain();
    };
    size_t pos = 1; int guard = 0; uint32_t serial = 0;
    while (pos + 3 <= n && guard++ < 200) {
        const int op = d[pos] & 7; const uint8_t a1 = d[pos + 1]; size_t len = d[pos + 2]; pos += 3;
        if (len > n - pos) len = n - pos;
        const uint8_t* q = d + pos; pos += len;
        switch (op) {
        case 0: { Exact e(q, len); (void)A->OnPacket(ab, e.p, e.n, a1 & 1); break; }
        case 1: { Bytes f(q, q + len); for (int i = 0; i < 4; i++) f.push_back((uint8_t)(serial >> (8 * i))); serial++; if (B->SendFrame(f.data(), f.size())) sent.insert(f); break; }
        case 2: { Bytes f(q, q + len); if (!f.empty()) (void)A->SendFrame(f.data(), f.size()); break; }
        case 3: if (!seen.empty()) { const Bytes& r = seen[a1 % seen.size()]; (void)A->OnPacket(a1 & 128 ? Addr(0x0B000001u, 9) : ab, r.data(), r.size()); } break;
        case 4: { static const uint8_t ty[3] = {kTypePunch, kTypeData, kTypeCtrl}; Bytes m = {ty[a1 % 3], 1, 0}; m.insert(m.end(), q, q + len); if (a1 & 8) m.resize(40, 0); (void)A->OnPacket(ab, m.data(), m.size()); break; }
        case 5: move(true, a1, len ? q[0] : 1); break;
        case 6: g_ms += a1 * 50u; break;
        default: if (a1 & 1) (void)B->Restart(); else B->SendClose(); break;
        }
        g_ms += 10; A->Tick(); B->Tick(); move(false, 0, 0);
        if (A->LearnedCount() > 8 || A->ConfirmedCount() > 8) abort();
    }
}
static void do_upnp(const uint8_t* d, size_t n) {
    if (n < 1) return;
    const int fl = d[0]; d++; n--;
    { Exact e(d, n); int st = 0; size_t bo = 0, bl = 0; if (Upnp::ParseHttp((char*)e.p, e.n, fl & 1, fl & 2, &st, &bo, &bl) == 1) { if (bo > n || bl > n - bo) abort(); Upnp::Service s[4]; (void)Upnp::ParseDescription((char*)e.p + bo, bl, 0xC0A80101u, 80, s, 4); (void)Upnp::SoapErrorCode((char*)e.p + bo, bl); } }
    { Exact e(d, n); Upnp::Service s[4]; const int k = Upnp::ParseDescription((char*)e.p, e.n, 0xC0A80101u, 80, s, 4); if (k < 0 || k > 4) abort(); for (int i = 0; i < k; i++) { if (s[i].ip != 0xC0A80101u) abort(); if (!memchr(s[i].path, 0, sizeof s[i].path) || strchr(s[i].path, '\r') || strchr(s[i].path, '\n') || strchr(s[i].type, '"')) abort(); } char t[32]; (void)Upnp::ElementText((char*)e.p, e.n, "NewExternalIPAddress", t, sizeof t); }
    { Exact e(d, n); char loc[256]; if (Upnp::ParseSsdpAnswer((char*)e.p, e.n, loc, sizeof loc)) { uint32_t ip; uint16_t po; char pa[192]; (void)Upnp::ParseUrl(loc, &ip, &po, pa, sizeof pa); } }
    { std::string s((const char*)d, n); uint32_t ip; uint16_t po; char pa[192]; (void)Upnp::ParseUrl(s.c_str(), &ip, &po, pa, sizeof pa); (void)Upnp::ParseIp(s.c_str(), &ip); }
}
static void do_pmp(const uint8_t* d, size_t n) {
    { Exact e(d, n); NatPmp::Reply r; (void)NatPmp::ParseReply(e.p, e.n, &r); }
    std::string s((const char*)d, n); Addr a; (void)ParseAddr(s.c_str(), 1, &a);
}
static void fuzz_one(const uint8_t* d, size_t n) {
    if (n < 2) return;
    g_ms = 100000; g_r = 12345;
    switch (d[0] % 5) { case 0: do_stun(d + 1, n - 1); break; case 1: do_turn(d + 1, n - 1); break; case 2: do_peer(d + 1, n - 1); break; case 3: do_upnp(d + 1, n - 1); break; default: do_pmp(d + 1, n - 1); break; }
}
static Bytes S(int mode, const std::string& s) { Bytes b = {(uint8_t)mode}; b.insert(b.end(), s.begin(), s.end()); return b; }
static Bytes H(std::initializer_list<int> l) { Bytes b; for (int x : l) b.push_back((uint8_t)x); return b; }
static void put(Bytes& b, const Bytes& x) { b.insert(b.end(), x.begin(), x.end()); }
static std::vector<Bytes> make_seeds() {
    std::vector<Bytes> s;
    s.push_back(H({0, 0x00, 0x20, 0, 8, 0, 1, 0x11, 0x22, 1, 2, 3, 4}));
    { /* TURN: 401 with realm + nonce, then a signed success with a relayed address, then refresh / bind answers */
      Bytes t = H({1, 3, 0, 24, 0, 9, 0, 4, 0, 0, 4, 1, 0, 0x14, 0, 1, 'r', 0, 0, 0, 0, 0x15, 0, 2, 'n', 'o', 0, 0});
      for (int i = 0; i < 6; i++) put(t, H({9 | 16 | (i ? 32 : 0), i, 20, 0, 0x16, 0, 8, 0, 1, 0x11, 0x22, 1, 2, 3, 4, 0, 0x0D, 0, 4, 0, 0, 1, 0}));
      put(t, H({4, 0, 20, 0, 0x12, 0, 8, 0, 1, 1, 1, 1, 1, 1, 1, 0, 0x13, 0, 4, 0xC1, 1, 0, 0})); s.push_back(t); }
    { Bytes p = H({2, 0}); for (int i = 0; i < 6; i++) put(p, H({6, 5, 0})); for (int i = 0; i < 6; i++) { put(p, H({1, 0, 6, 1, 2, 3, 4, 5, i})); put(p, H({3, i * 3, 0})); put(p, H({5, 9 + i, 1, 4})); put(p, H({2, 0, 3, 7, 7, 7})); } put(p, H({7, 1, 0, 6, 20, 0, 6, 20, 0, 1, 0, 2, 9, 9, 4, 0, 9, 0, 0, 0, 1, 1, 1, 1, 1, 1, 7, 0, 0})); s.push_back(p); }
    const std::string desc = "<root><URLBase>http://192.168.1.1:80/</URLBase><service><serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType><controlURL>/ctl?a=1&amp;b=2</controlURL></service></root>";
    s.push_back(S(3, std::string(1, 1) + "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(desc.size()) + "\r\n\r\n" + desc));
    s.push_back(S(3, std::string(1, 0) + "HTTP/1.1 500 x\r\nTransfer-Encoding: chunked\r\n\r\n1a\r\n<errorCode>718</errorCode>\r\n0\r\n\r\n"));
    s.push_back(S(3, std::string(1, 0) + desc));
    s.push_back(S(3, std::string(1, 0) + "HTTP/1.1 200 OK\r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\nLOCATION: http://192.168.1.1:5000/d.xml\r\n\r\n"));
    s.push_back(S(3, std::string(1, 0) + "http://192.168.1.1:5000/d.xml"));
    s.push_back(H({4, 0, 128, 0, 0, 0, 0, 0, 9, 1, 2, 3, 4})); s.push_back(H({4, 0, 129, 0, 0, 0, 0, 0, 9, 0x5F, 0xBA, 0x5F, 0xBA, 0, 0, 14, 16}));
    { Bytes b = H({4, 2, 0x81, 0, 0, 0, 0, 14, 16, 0, 0, 0, 9}); b.resize(61, 0); b[37] = 17; s.push_back(b); } s.push_back(S(4, "10.0.0.1:24506"));
    return s;
}
int main(int c, char** v) { FILE* z = freopen("/dev/null", "w", stderr); if (getenv("FUZZ_LOG")) z = freopen("/dev/tty", "w", stderr); (void)z; return fuzz_main(c, v, "np", fuzz_one, make_seeds()); }
