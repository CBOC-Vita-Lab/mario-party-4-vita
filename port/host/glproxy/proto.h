/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Wire format between the 32-bit game (client.c + gen_client.inc) and the 64-bit GL process (server.c + gen_server.inc).
 * Shared memory: two command halves used in turn, and one reply area.  A command = u32 opcode, u32 total bytes (multiple of 8), 8-byte argument slots,
 * then an optional blob.  A message on the socket hands a filled half to the server; the server answers every message with one byte when the half is done. */
#ifndef GLPROXY_PROTO_H
#define GLPROXY_PROTO_H
#include <stdint.h>
#define GLP_HALF (48u << 20)
#define GLP_REPLY (48u << 20)
#define GLP_SHM (2u * GLP_HALF + GLP_REPLY)
typedef struct { uint32_t half, bytes; } GlpMsg;
typedef struct { uint32_t op, size; } GlpCmd;
enum { GLP_NONE = 0, GLP_INIT, GLP_CLIENT_ATTR, GLP_SHADER_SOURCE, GLP_ACTIVE_UNIFORM, GLP_MARK, GLP_GEN_FIRST = 16 };
#endif
