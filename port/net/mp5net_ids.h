/* mp5net identity: every constant that names THIS game on the wire.  The values live in port/include/port/game_id.h; this header gives them the names
 * the network code uses.  The vendored transports (port/net/vendor) take the same GAME_* macros, so there is one place to change and nothing of Mario
 * Party 5 or Melee HD can stay behind (tests/identity_check.sh checks it).  A Mario Party 5 console and a Mario Party 4 console reject each other at the
 * first byte that differs: UDP port, protocol byte, beacon magic, VLink magics, ad hoc id, rule block magic, build fingerprint, service host. */
#ifndef MP5NET_IDS_H
#define MP5NET_IDS_H

#include "../include/port/game_id.h"

#define MP5NET_PORT GAME_NET_PORT               /* below 32768: Galaxy 3.2 audit (ephemeral range) */
#define MP5NET_PROTO GAME_NET_PROTO             /* wire protocol byte */
#define MP5NET_ADHOC_ID GAME_ADHOC_ID
#define MP5NET_ADHOC_GROUP GAME_ADHOC_GROUP
#define MP5NET_USER_AGENT GAME_USER_AGENT
#define MP5NET_GAME_HEADER GAME_HTTP_HEADER
#define MP5NET_SERVICE_HOST GAME_SERVICE_HOST
#define MP5_VLINK_MAGIC GAME_VLINK_MAGIC_K      /* VLink frame magic (vendor/vlink/vlink.cpp kMagic) */
#define MP5_VLINK_FRAG_MAGIC GAME_VLINK_MAGIC_F /* VLink fragment magic (kFragMagic) */
#define MP5_VLINK_PROTO_FP GAME_VLINK_MAGIC_D   /* VLink protocol fingerprint (vendor/hdnet_tx_vlink.cpp) */
#define MP5NET_BEACON_MAGIC 0x0034504Du         /* "MP4\0" little endian: a Same Wi-Fi beacon */
#define MP5NET_RULES_MAGIC "M4RB"               /* the host's rule block */
#define MP5NET_SVC_BUILD "4d503400a001"         /* "MP4" + the lockstep / rule-block revision: raise it whenever two builds would simulate differently */
#define MP5NET_VERSION_MAX 24                   /* bytes incl. NUL: the build's human version, "1.2", shown in the mismatch sentence */

#endif
