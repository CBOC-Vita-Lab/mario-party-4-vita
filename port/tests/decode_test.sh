#!/bin/bash
# decoders of src/game/decode.c: right bytes, no write behind the output, speed.  decode_test.sh [another decode.c to compare the speed with]
set -e
R=$(cd "$(dirname "$0")/../.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
D=${MP4_DISC:-/build/disc/mp4}/files/data
for f in "$R/src/game/decode.c" "$@"; do
  sed '/^#include "/d' "$f" > $T/decode_body.inc
  sed -i '1i #include <string.h>\n#include <stdint.h>' $T/decode_body.inc
  for o in "-O2" "-O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-sanitize=alignment,shift"; do
    gcc -m32 -msse2 $o -w -fno-strict-aliasing -DTARGET_PC=1 -DBYTESWAPPING=1 -I$T "$R/port/tests/decode_test.c" -o $T/t
    echo "== $f ($o)"; $T/t $D
  done
done
