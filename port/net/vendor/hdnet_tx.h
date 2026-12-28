/* hdnet transport interface: unreliable datagrams between peers addressed by (ip, port) in host byte order.
 * ip is a real IPv4 address on the UDP transport and the VLink virtual IP on the VLink transport. Polled, never blocks. */
#ifndef HDNET_TX_H
#define HDNET_TX_H

#include "hdnet.h"

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

struct HdTx {
    virtual ~HdTx() {}
    virtual bool open(uint16_t port) = 0;
    virtual void close() = 0;
    /* bytes sent or <0; a full buffer counts as sent (UDP) */
    virtual int send(const HdnetAddr& to, const void* data, size_t len) = 0;
    virtual int broadcast(const void* data, size_t len) = 0;
    /* one datagram: its length, 0 when nothing is waiting, <0 when the socket is broken */
    virtual int recv(HdnetAddr* from, void* buf, size_t cap) = 0;
    /* releases delayed (simulated) datagrams; called every pump */
    virtual void service() {}
    virtual uint16_t local_port() const = 0;
    virtual const char* name() const = 0;
    /* how the path to a peer runs, for the UI badge: 0 unknown, 1 LAN/direct, 2 internet P2P, 3 relay, 4 ad hoc */
    virtual int path_kind(const HdnetAddr&) const { return 0; }
    /* Who really sent the datagram that recv() returned last: a number made from its public key (hdnet_auth.cpp), 0 when the transport cannot tell.  An
     * address alone says nothing: anybody on the network can write it.  send_as: to that console only, whoever else has spoken from its address. */
    virtual uint64_t last_ident() const { return 0; }
    virtual int send_as(const HdnetAddr& to, uint64_t, const void* data, size_t len) { return send(to, data, len); }
    /* the engine's build+ruleset fingerprint, for transports that filter by it (VLink) */
    virtual void set_fingerprint(uint32_t) {}
    /* true when every datagram is already authenticated and encrypted by the path itself (the internet path, np_peer, keyed by the service's room key) */
    virtual bool authenticated() const { return false; }
};

extern "C" uint64_t hdnet_now_us(void);
extern "C" void hdnet_sleep_us(unsigned us);
HdTx* hdnet_tx_udp_create(void);
/* VLink builds only (hdnet_tx_vlink.cpp); null elsewhere. */
HdTx* hdnet_tx_vlink_create(void);
/* hdnet_auth.cpp: wraps a transport so every datagram is authenticated and encrypted (X25519 + XChaCha20-Poly1305). Takes ownership. */
HdTx* hdnet_tx_auth_wrap(HdTx* inner);

#endif
