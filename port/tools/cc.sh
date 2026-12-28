#!/bin/bash
# Compile game source files with the exact host flags of port/CMakeLists.txt (gcc -m32, VERSION=1) and print the real errors.
#   port/tools/cc.sh <file.c>...          compile each to /dev/null
#   port/tools/cc.sh -o out.o <file.c>    keep the object
#   port/tools/cc.sh -W -Wall ... <file>  extra flags: everything that starts with '-' is passed to gcc (warnings are off by default)
# Exit status = number of files that failed (max 99).  A C file of src/REL gets the module's kr header when there is one, as the build does.
R=$(cd "$(dirname "$0")/../.." && pwd); P=$R/port
CF=${MP4_CASEFIX:-/tmp/mp4-casefix}
if [ ! -e $CF/.done ]; then
  mkdir -p $CF/REL
  for d in "$R"/src/REL/*/; do d=$(basename "$d"); b=$(echo "$d" | sed -E 's/dll$//I')
    [ "$b" = "$d" ] && l="$d ${d,,}" || l="$d ${d,,} ${b}Dll ${b}dll ${b}DLL"
    for n in $l; do [ -e "$CF/REL/$n" ] || ln -s "$R/src/REL/$d" "$CF/REL/$n" 2>/dev/null; done; done
  touch $CF/.done
fi
INC="-I$P/third_party/musyx/include -I$P/audio -I$P/include -I$P/config -I$P/vita/src/ui -I$P/net/ui -I$P/third_party -I$R/src -I$CF"
DEF="-DMUSY_TARGET=MUSY_TARGET_PC -DTARGET_PC=1 -DBYTESWAPPING=1 -DTARGET_HOST=1 -DVERSION=1 -DNON_MATCHING=1 -DMUSY_VERSION_MAJOR=1 -DMUSY_VERSION_MINOR=5 -DMUSY_VERSION_PATCH=4 -DGXSetArray=port_GXSetArray -DMTX_USE_C=1"
FL="-m32 -fno-pie -msse2 -mfpmath=sse -O1 -g1 -funsigned-char -fno-strict-aliasing -fwrapv -fno-aggressive-loop-optimizations -ffp-contract=off -w -include $P/include/port/pc_compat.h -idirafter $R/include"
OUT=/dev/null; X=(); F=()
while [ $# -gt 0 ]; do case "$1" in -o) OUT=$2; shift 2;; -*) X+=("$1"); shift;; *) F+=("$1"); shift;; esac; done
bad=0
for f in "${F[@]}"; do
  p=$(realpath "$f"); K=
  case "$p" in
    */src/REL/*) m=$(echo "$p" | sed -E 's#.*/src/REL/([^/]+)/.*#\1#'); [ -e "$P/include/port/kr/${m,,}.h" ] && K="-include $P/include/port/kr/${m,,}.h";;
    */src/game/*|*/src/libhu/*) [ -e "$P/include/port/kr/dol.h" ] && K="-include $P/include/port/kr/dol.h";;
  esac
  case "$p" in *.cpp) CC="g++ -std=gnu++20 -fpermissive";; *) CC="gcc -std=gnu11 -fpermissive";; esac
  if $CC $FL $DEF $INC $K "${X[@]}" -c "$p" -o "$OUT"; then echo "OK   $f"; else echo "FAIL $f"; bad=$((bad+1)); fi
done
[ $bad -gt 99 ] && bad=99; exit $bad
