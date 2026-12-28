#!/usr/bin/env bash
# Checks that the vendored transports take their identity from port/include/port/game_id.h (GAME_*) and that nothing of Mario Party 5 or Melee HD is left
# in the code that goes on the wire.   usage: identity_check.sh   (exit 0 = consistent)
set -u
NET="$(cd "$(dirname "$0")/.." && pwd)"; V="$NET/vendor"; IDS="$NET/../include/port/game_id.h"; bad=0
def() { sed -n "s/^#define $1 *\"\{0,1\}\([^\" ]*\)\"\{0,1\}.*/\1/p" "$IDS" | head -1; }
chk() { if grep -q -- "$2" "$1"; then echo "ok   $3"; else echo "FAIL $3 ($1 lacks: $2)"; bad=1; fi; }
none() { # code only: // and one-line /* */ comments are stripped before looking
  hits=$(find "$NET" \( -name '*.cpp' -o -name '*.h' -o -name '*.c' \) -not -path '*/deps/*' -not -path '*/third_party/*' -not -path '*/tests/*' | while read -r f; do
    sed 's:/\*.*\*/::g; s:\([^:]\)//.*$:\1:; s:^//.*$::; s:^ \*.*$::' "$f" | grep -n -- "$1" | sed "s|^|$f:|"; done)
  if [ -n "$hits" ]; then echo "FAIL $2: still in the code"; echo "$hits" | head -3; bad=1; else echo "ok   no $2"; fi; }
differs() { [ -n "$(def "$1")" ] && [ "$(def "$1")" != "$2" ] && echo "ok   $1 = $(def "$1") (Mario Party 5: $2)" || { echo "FAIL $1 is missing or Mario Party 5's"; bad=1; }; }
differs GAME_NET_PORT 24505; differs GAME_NET_PROTO 0x51; differs GAME_ADHOC_ID MP5VT0001; differs GAME_ADHOC_GROUP MP5VITA1; differs GAME_USER_AGENT MP5Vita
differs GAME_HTTP_HEADER mp5; differs GAME_SERVICE_HOST mp5.psvita.dev; differs GAME_VLINK_MAGIC_K 0x4D50354Bu; differs GAME_VLINK_MAGIC_F 0x4D503546u; differs GAME_VLINK_MAGIC_D 0x4D503544u
chk "$V/hdnet.h" "define HDNET_PORT GAME_NET_PORT" "HDNET_PORT"
chk "$V/vlink/online/np_net.h" "kDefaultPort = GAME_NET_PORT;" "np_net kDefaultPort"
chk "$V/vlink/vlink_udp.cpp" "bindPort : GAME_NET_PORT;" "vlink_udp default port"
chk "$V/vlink/vlink.cpp" "kMagic = GAME_VLINK_MAGIC_K" "frame magic"
chk "$V/vlink/vlink.cpp" "kFragMagic = GAME_VLINK_MAGIC_F" "fragment magic"
chk "$V/vlink/vlink_vita_radio.cpp" "kGroup\[\] = GAME_ADHOC_GROUP" "ad hoc group"
chk "$V/vlink/vlink_vita_radio.cpp" "kAdhocId\[\] = GAME_ADHOC_ID" "ad hoc id"
chk "$V/vlink/np_https.cpp" 'User-Agent: " GAME_USER_AGENT' "UA np_https"
chk "$V/vlink/online/np_http_plain.cpp" 'User-Agent: " GAME_USER_AGENT' "UA np_http_plain"
chk "$V/vlink/online/np_upnp.cpp" 'User-Agent: " GAME_USER_AGENT' "UA np_upnp"
chk "$V/vlink/online/np_signal_http.cpp" 'X-Msc-Game: " GAME_HTTP_HEADER' "X-Msc-Game"
chk "$V/hdnet_tx_vlink.cpp" "kVlinkProtoFp = GAME_VLINK_MAGIC_D" "VLink proto fingerprint"
[ "$(def GAME_NET_PORT)" -lt 32768 ] && echo "ok   port < 32768 (the Vita refuses ports from about 32768)" || { echo "FAIL port >= 32768"; bad=1; }
none '24505' 'Mario Party 5 port 24505'
none 'mp5\.psvita\|MP5V\|MP5Vita\|0x4[dD]5035' 'Mario Party 5 id'
none 'Mario Party 5' 'Mario Party 5 name'
none "'[MF]' *none '41200'*[^;]*'5' *none '41200'*[^;]*'[KFD]'" 'Mario Party 5 magic as single characters'
none '41200' 'Melee port 41200'
none 'MLHK\|MLHF\|0x4D4C484B\|0x4D4C4846' 'Melee VLink magic'
none 'MLHD00001\|MLHDMP01' 'Melee ad hoc ids'
none 'MeleeVita\|X-Msc-Game: melee' 'Melee user agent / header'
exit $bad
