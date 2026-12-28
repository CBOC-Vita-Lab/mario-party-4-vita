#!/bin/bash
# A call without a prototype passes float arguments as doubles: the callee, which wants an integer, then reads the low half (x86: 0 for most round numbers) or a stale
# r0 (Vita).  Found in ParManFunc's frandmod (docs/REVIEW-1223b.md S1).  Lists every such function in the game code that is not known to take only integers or pointers.
# usage: port/tests/implicit_decl_test.sh [file.c ...]     default: src/game and src/REL (about 2 minutes)
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root" || exit 2
ok=' msmFioClose msmFioRead msmFioOpen HuSprArt2DSet THPInit OSResetSystem GXAbortFrame GXWaitDrawDone VIConfigurePan InitEnvelope PortCfgInt frand msmSysLoadGroupBase msmSysLoadGroup msmSysLoadGroupSet THPVideoDecode THPAudioDecode THPSimpleRead '
cc=$(mktemp); trap 'rm -f "$cc"' EXIT
sed "s/ -w -include/ -include/; s#^R=.*#R=$root; P=\$R/port#" port/tools/cc.sh > "$cc"   # cc.sh switches all warnings off
[ $# -eq 0 ] && set -- $(git ls-files 'src/game/*.c' 'src/REL/*.c' | grep -v kerent)
bad=0
while read -r where fn; do
  case "$ok" in *" $fn "*) ;; *) echo "FAIL $where calls $fn without a prototype"; bad=$((bad+1));; esac
done < <(printf '%s\n' "$@" | xargs -P2 -n1 bash "$cc" -fsyntax-only -Wimplicit-function-declaration 2>&1 | sed -n "s/^\([^ ]*:[0-9]*\):[0-9]*: warning: implicit declaration of function [‘']\([A-Za-z_0-9]*\).*/\1 \2/p" | sort -u)
echo "bad: $bad"; [ $bad -eq 0 ]
