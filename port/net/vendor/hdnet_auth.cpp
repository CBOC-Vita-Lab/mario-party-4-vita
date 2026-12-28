/* hdnet datagram authentication for the direct paths (plain UDP / same Wi-Fi / ad hoc "Nearby").
 *
 * Phase A sent lockstep packets in the clear: anybody who could guess the session id could inject inputs. This wrapper sits between the
 * engine and any HdTx and makes every game datagram an XChaCha20-Poly1305 message (monocypher), keyed per pair of consoles:
 *   HELLO  0xE0 | ver | pub[32] | nonce[16] | echo[16]   X25519 key of the sender's session, the random value of this link on its side and the one of the
 *                                                other side it answers (0: none yet), repeated until the other side answers
 *   DATA   0xE1 | ctr[8] | cipher | mac[16]      the engine datagram, associated data = header + both public keys' hash tag
 *   BEACON 0xE2 | payload                        unauthenticated, ONLY engine beacons (LAN discovery) are accepted in this form
 * The room's passcode takes part in the key exchange itself (as in CPace): both sides multiply a point that is derived from the code, not the usual
 * base point. Somebody who does not know the code gets another shared secret and learns nothing that a recorded packet could be tried against: every
 * guess at the code needs a new handshake with a console, and new handshakes are limited (allow_handshake). Without a passcode the point is the same
 * for everybody: that keeps out third parties, but not someone who answers the HELLO first (an active man in the middle on the same network).
 * Key = BLAKE2b(X25519(my_sk, peer_pk) | lower_pk | higher_pk | nonce of the lower | nonce of the higher); the two directions use different nonce prefixes.
 * Each link has a random value of its own on both sides (docs/NETSEC.md M6, L16): a link that is set up again has another key, so what was recorded before
 * does not open on it, and nothing has to be remembered about links that are gone.  A hello is not proof of anything: one with a new value never replaces a
 * link that works, it opens another beside it, and the old one goes when a packet opened on the new one.  This console has ONE send counter for all its
 * links and never starts it again.  The replay window is 512 packets wide (the counter is shared by up to three links).
 * The internet path does not use this wrapper: it is keyed per pair by the service inside np_peer (vlink/online). */
#include "hdnet_tx.h"
#include "vlink/online/third_party/monocypher/monocypher.h"

#include <string.h>
#include <stdlib.h>

namespace NpNet { bool SystemRandom(void*, void* out, size_t n); }

namespace {

enum { T_HELLO = 0xE0, T_DATA = 0xE1, T_BEACON = 0xE2, NONCE = 16, HELLO_VER = 2, HELLO_LEN = 1 + 1 + 32 + 2 * NONCE, DATA_OVERHEAD = 1 + 8 + 16, MAXS = 12 };

char g_pass[32];
unsigned g_pass_version = 1;

struct Window {              /* which counters of one sender were seen */
    uint64_t max = 0;
    uint64_t bits[8] = {};
    bool seen(uint64_t c) const {
        if (c > max) return false;
        if (max - c >= 512 - 64) return true;   /* (the oldest word is being cleared) */
        return bits[c / 64 % 8] >> (c % 64) & 1;
    }
    void mark(uint64_t c) {
        if (c > max) {
            uint64_t w = max / 64 + 1, last = c / 64;
            if (last - max / 64 > 8) w = last - 7;
            for (; w <= last; w++) bits[w % 8] = 0;
            max = c;
        }
        bits[c / 64 % 8] |= 1ull << (c % 64);
    }
};

struct Sess {
    bool used = false;
    HdnetAddr addr{};
    uint8_t peer_pub[32];
    uint8_t mine[NONCE] = {}, theirs[NONCE] = {};   /* the random values of this link */
    bool have_peer = false, est = false, low = false;
    uint8_t key[32];
    Window rx;
    bool failed = false;     /* a packet of its did not open */
    bool proven = false;     /* a packet of its opened: it has the key */
    uint64_t last_hello_tx = 0, last_data_rx = 0, est_at = 0, born = 0;   /* born: when `mine` was drawn (0: it takes no second answer) */
};

uint64_t nowus() { return hdnet_now_us(); }

class AuthTx : public HdTx {
public:
    explicit AuthTx(HdTx* in) : in_(in) {}
    ~AuthTx() override { delete in_; crypto_wipe(sk_, sizeof sk_); }
    bool open(uint16_t port) override {
        if (!in_->open(port)) return false;
        if (!NpNet::SystemRandom(0, sk_, 32)) return false;
        make_public();
        return true;
    }
    void close() override { in_->close(); for (Sess& s : s_) s = Sess(); }
    void set_fingerprint(uint32_t fp) override { in_->set_fingerprint(fp); }
    int send(const HdnetAddr& to, const void* data, size_t len) override { return send_as(to, 0, data, len); }
    uint64_t last_ident() const override { return last_ident_; }
    int send_as(const HdnetAddr& to, uint64_t id, const void* data, size_t len) override {
        if (len > 1400) return -1;
        refresh();
        Sess* s = pick(to, id);
        if (!s) s = slot(to);
        /* set up, but nothing opened on it since: the other side has another link in mind (it answered a hello that was recorded, or ours got lost) */
        if (s && s->est && !s->proven && nowus() - s->est_at > 3000000ull) s = fresh(s, to);
        if (!s) return -1;
        if (!s->est) { hello(s, false); return (int)len; } /* dropped until the key exists; the engine repeats everything */
        uint8_t b[1500];
        b[0] = T_DATA;
        uint64_t c = ++tx_ctr_;
        for (int i = 0; i < 8; i++) b[1 + i] = (uint8_t)(c >> (56 - 8 * i));
        uint8_t nonce[24];
        make_nonce(nonce, s->low, c);
        crypto_aead_lock(b + 9, b + 9 + len, s->key, nonce, b, 9, (const uint8_t*)data, len);
        return in_->send(to, b, len + DATA_OVERHEAD) >= 0 ? (int)len : -1;
    }
    int broadcast(const void* data, size_t len) override {
        uint8_t b[1500];
        if (len > 1400) return -1;
        b[0] = T_BEACON;
        memcpy(b + 1, data, len);
        return in_->broadcast(b, len + 1) >= 0 ? (int)len : -1;
    }
    int recv(HdnetAddr* from, void* buf, size_t cap) override {
        refresh();
        last_ident_ = 0;
        for (int guard = 0; guard < 16; guard++) {
            uint8_t b[1600];
            HdnetAddr f;
            int n = in_->recv(&f, b, sizeof b);
            if (n <= 0) return n;
            if (b[0] == T_BEACON) {
                /* only the engine's beacon type may travel unauthenticated: "MH" proto type 7 */
                if (n >= 5 && b[1] == 'M' && b[2] == 'H' && b[4] == 7 && (size_t)(n - 1) <= cap) { memcpy(buf, b + 1, n - 1); *from = f; return n - 1; }
                continue;
            }
            if (b[0] == T_HELLO && n == HELLO_LEN && b[1] == HELLO_VER) { on_hello(f, b + 2); continue; }
            if (b[0] == T_DATA && n > DATA_OVERHEAD) {
                uint64_t c = 0;
                for (int i = 0; i < 8; i++) c = (c << 8) | b[1 + i];
                size_t len = (size_t)n - DATA_OVERHEAD;
                if (c == 0 || len > cap) continue;
                /* an address can have more than one key: a console, and somebody who writes its address.  Neither can push the other out. */
                Sess* s = NULL;
                for (Sess& x : s_) {
                    if (!x.used || !x.est || x.addr.ip != f.ip || x.addr.port != f.port || x.rx.seen(c)) continue;
                    uint8_t nonce[24];
                    make_nonce(nonce, !x.low, c); /* the sender's direction */
                    if (crypto_aead_unlock((uint8_t*)buf, b + 9 + len, x.key, nonce, b, 9, b + 9, len) == 0) { s = &x; break; }
                    if (!x.proven && !x.failed) { x.failed = true; bad_tag(); }   /* one failed guess per handshake: repeats tell nobody anything new */
                }
                if (!s) continue;
                s->rx.mark(c);
                if (!s->proven) {
                    s->proven = true;
                    for (Sess& x : s_) if (&x != s && x.est && at(x, f) && !memcmp(x.peer_pub, s->peer_pub, 32)) {   /* its console has left that link */
                        for (Sess& y : s_) if (!memcmp(y.mine, x.mine, NONCE)) y.born = 0;   /* and nobody can bring it back with a recorded hello */
                        x = Sess();
                    }
                }
                s->last_data_rx = nowus();
                last_ident_ = ident(s->peer_pub);
                *from = f;
                return (int)len;
            }
        }
        return 0;
    }
    void service() override { in_->service(); }
    uint16_t local_port() const override { return in_->local_port(); }
    const char* name() const override { return "udp+auth"; }
    int path_kind(const HdnetAddr& a) const override { return in_->path_kind(a); }
    bool authenticated() const override { return true; }

private:
    static void make_nonce(uint8_t n[24], bool dir, uint64_t c) {
        memset(n, 0, 24);
        n[0] = dir ? 1 : 2;
        for (int i = 0; i < 8; i++) n[16 + i] = (uint8_t)(c >> (56 - 8 * i));
    }
    static uint64_t ident(const uint8_t* pub) {
        uint64_t v = 0;
        for (int i = 0; i < 8; i++) v = v << 8 | pub[i];
        return v ? v : 1;
    }
    static bool at(const Sess& s, const HdnetAddr& a) { return s.used && s.addr.ip == a.ip && s.addr.port == a.port; }
    /* the link to send over: that console's; without a name the one that proved its key and spoke last, else any that was set up, else one that waits for its hello */
    Sess* pick(const HdnetAddr& a, uint64_t id) {
        Sess* v = NULL;
        for (Sess& s : s_) {
            if (!at(s, a)) continue;
            if (id && s.est && ident(s.peer_pub) != id) continue;
            const int r = s.proven ? 2 : s.est ? 1 : 0, q = !v ? -1 : v->proven ? 2 : v->est ? 1 : 0;
            if (r > q || (r == q && s.last_data_rx > v->last_data_rx)) v = &s;
        }
        return v;
    }
    /* a new link with a random value of its own; NULL without a random number: no link */
    Sess* fresh(Sess* s, const HdnetAddr& a) {
        *s = Sess();
        if (!NpNet::SystemRandom(0, s->mine, NONCE)) return NULL;
        s->used = true; s->addr = a; s->born = nowus();
        return s;
    }
    /* a place for a new link; at most three for one address */
    Sess* slot(const HdnetAddr& a) {
        const uint64_t now = nowus();
        int same = 0;
        Sess *old = NULL, *idle = NULL;
        for (Sess& s : s_) if (at(s, a)) {
            same++;
            if (!s.proven && (!old || s.last_hello_tx < old->last_hello_tx)) old = &s;
            if (s.proven && now - s.last_data_rx >= 10000000ull && (!idle || s.last_data_rx < idle->last_data_rx)) idle = &s;
        }
        if (same >= 3) { if (!old) old = idle; return old ? fresh(old, a) : NULL; }
        for (Sess& s : s_) if (!s.used) return fresh(&s, a);
        /* Evict unestablished entries first, then HELLO-only entries that never sent valid DATA,
         * and only evict an active authenticated peer if it has been idle >= 10 s. */
        Sess* v = NULL;
        for (Sess& s : s_) if (!s.est && (!v || s.last_hello_tx < v->last_hello_tx)) v = &s;
        if (!v) {
            for (Sess& s : s_) if (s.last_data_rx == 0 && (!v || s.last_hello_tx < v->last_hello_tx)) v = &s;
        }
        if (!v) {
            uint64_t t = now;
            for (Sess& s : s_) {
                if (s.last_data_rx != 0 && t - s.last_data_rx >= 10000000ull &&
                    (!v || s.last_data_rx < v->last_data_rx)) {
                    v = &s;
                }
            }
        }
        if (!v) return NULL;
        return fresh(v, a);
    }
    void hello(Sess* s, bool force) {
        uint64_t t = nowus();
        if (!force && t - s->last_hello_tx < 100000) return;
        s->last_hello_tx = t;
        uint8_t b[HELLO_LEN];
        b[0] = T_HELLO; b[1] = HELLO_VER;
        memcpy(b + 2, pk_, 32);
        memcpy(b + 34, s->mine, NONCE);
        memcpy(b + 34 + NONCE, s->theirs, NONCE);
        in_->send(s->addr, b, sizeof b);
    }
    void on_hello(const HdnetAddr& f, const uint8_t* pub) {
        static const uint8_t none[NONCE] = {};
        const uint8_t *theirs = pub + 32, *echo = pub + 32 + NONCE;
        if (memcmp(pk_, pub, 32) == 0) return; /* reject self-key reflection */
        if (memcmp(theirs, none, NONCE) == 0) return;
        const bool answer = memcmp(echo, none, NONCE) != 0;
        Sess *wait = NULL, *twin = NULL;
        for (Sess& x : s_) {
            if (!at(x, f)) continue;
            const bool ours = answer && !memcmp(echo, x.mine, NONCE);
            if (!x.est) { if (!answer || ours) wait = &x; continue; }
            if (!memcmp(x.peer_pub, pub, 32) && !memcmp(x.theirs, theirs, NONCE) && (ours || !answer)) {
                if (!(x.proven && nowus() - x.last_data_rx < 1000000ull)) hello(&x, false);   /* the peer repeats until it hears us; no curve work for a link we have */
                return;
            }
            if (ours && x.born && nowus() - x.born < 5000000ull) twin = &x;   /* somebody else answered the same hello first */
        }
        if (answer && !wait && !twin) return;   /* an answer to nothing (a recorded one, or our link is gone): our next hello starts anew */
        if (!allow_handshake()) return;
        uint8_t shared[32];
        crypto_x25519(shared, sk_, pub);
        static const uint8_t zero32[32] = {};
        if (crypto_verify32(shared, zero32) == 0) {
            crypto_wipe(shared, 32);
            return; /* reject low-order / all-zero DH shared secret */
        }
        uint8_t same[NONCE];
        const uint64_t born = twin ? twin->born : 0;
        if (twin) memcpy(same, twin->mine, NONCE);
        Sess* s = wait ? wait : slot(f);   /* another key at this address: a link of its own beside the others */
        if (!s) { crypto_wipe(shared, 32); return; }
        if (!wait && twin) { memcpy(s->mine, same, NONCE); s->born = born; }   /* it has our value already */
        memcpy(s->peer_pub, pub, 32);
        memcpy(s->theirs, theirs, NONCE);
        s->have_peer = true;
        s->low = memcmp(pk_, pub, 32) < 0;
        const uint8_t* lo = s->low ? pk_ : pub;
        const uint8_t* hi = s->low ? pub : pk_;
        crypto_blake2b_ctx c;
        crypto_blake2b_init(&c, 32);
        crypto_blake2b_update(&c, shared, 32);
        crypto_blake2b_update(&c, lo, 32);
        crypto_blake2b_update(&c, hi, 32);
        crypto_blake2b_update(&c, s->low ? s->mine : theirs, NONCE);
        crypto_blake2b_update(&c, s->low ? theirs : s->mine, NONCE);
        crypto_blake2b_final(&c, s->key);
        crypto_wipe(shared, 32);
        s->est = true; s->est_at = nowus(); s->proven = s->failed = false; s->rx = Window(); s->last_data_rx = 0;
        hello(s, true);
    }
    /* a new passcode: a new point, so a new public key, and nobody is linked any more */
    void make_public() {
        uint8_t hidden[32], point[32];
        crypto_blake2b_ctx c;
        static const char label[] = "hdnet passcode point 2";
        crypto_blake2b_init(&c, 32);
        crypto_blake2b_update(&c, (const uint8_t*)label, sizeof label);
        crypto_blake2b_update(&c, (const uint8_t*)g_pass, strlen(g_pass));
        crypto_blake2b_final(&c, hidden);
        crypto_elligator_map(point, hidden);
        crypto_x25519(pk_, sk_, point);
        crypto_wipe(hidden, 32); crypto_wipe(point, 32);
        pass_version_ = g_pass_version;
    }
    void refresh() {
        if (pass_version_ == g_pass_version) return;
        for (Sess& s : s_) s = Sess();
        make_public();
    }
    /* New handshakes: eight at once, then two a second; after ten of them whose packets did not open (a wrong passcode), none for 10 s.
     * Links that stand are not touched by this. */
    bool allow_handshake() {
        const uint64_t t = nowus();
        if (t < pause_until_) return false;
        if (!tokens_at_) { tokens_ = 8; tokens_at_ = t; }
        while (tokens_ < 8 && t - tokens_at_ >= 500000) { tokens_++; tokens_at_ += 500000; }
        if (tokens_ >= 8) tokens_at_ = t;
        if (tokens_ <= 0) return false;
        tokens_--;
        return true;
    }
    void bad_tag() { if (++bad_ >= 10) { bad_ = 0; pause_until_ = nowus() + 10000000ull; } }
    HdTx* in_;
    uint8_t sk_[32], pk_[32];
    Sess s_[MAXS];
    uint64_t last_ident_ = 0;
    uint64_t tx_ctr_ = 0, tokens_at_ = 0, pause_until_ = 0;
    int tokens_ = 0, bad_ = 0;
    unsigned pass_version_ = 0;
};

} // namespace

extern "C" void hdnet_set_passcode(const char* code) {
    char next[sizeof g_pass];
    snprintf(next, sizeof next, "%s", code ? code : "");
    if (strcmp(next, g_pass)) { memcpy(g_pass, next, sizeof next); g_pass_version++; }
}
HdTx* hdnet_tx_auth_wrap(HdTx* inner) { return inner ? new AuthTx(inner) : NULL; }
