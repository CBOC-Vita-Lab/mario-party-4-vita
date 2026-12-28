#!/bin/bash
# Host test of Settings > Game > Unlock Everything against the game's own gamework.c.   usage: unlock_test.sh
set -e
R=$(cd "$(dirname "$0")/../../.." && pwd); T=$(mktemp -d); P=$R/port; trap 'rm -rf "$T"' EXIT
INC="-I$P/third_party/musyx/include -I$P/audio -I$P/include -I$P/config -I$P/vita/src/ui -I$R/src"
DEF="-DTARGET_PC=1 -DBYTESWAPPING=1 -DTARGET_HOST=1 -DVERSION=1 -DNON_MATCHING=1 -DMUSY_TARGET=MUSY_TARGET_PC -DMUSY_VERSION_MAJOR=1 -DMUSY_VERSION_MINOR=5 -DMUSY_VERSION_PATCH=4"
# only what the test calls is linked: the rest of gamework.c would want half the game
gcc -m32 -w -std=gnu11 -fpermissive -funsigned-char -fno-strict-aliasing -fwrapv -ffunction-sections -fdata-sections -Wl,--gc-sections $DEF $INC -include $P/include/port/pc_compat.h -idirafter $R/include \
  "$P/config/tests/test_unlock.c" "$R/src/game/gamework.c" "$P/runtime/unlock_all.c" "$P/runtime/pb_shim.c" "$P/config/mp5_settings.c" -o "$T/unlock" -lm
"$T/unlock"
# every place that reads the sixth board's or the hardest level's flag asks the setting too, within the next lines; what earns or stores a flag does not
bad=0
while IFS=: read -r f n _; do
  sed -n "$((n > 3 ? n - 3 : 1)),$((n + 6))p" "$R/$f" | grep -q partyboard_settings_unlock || { echo "reads the flag without the setting: $f:$n"; bad=1; }
done < <(cd "$R" && grep -rnE 'GWGameStat\.(veryHardUnlock|open_w06)' src --include=*.c | grep -vE '(veryHardUnlock|open_w06) = ')
[ $bad = 0 ] && echo "all unlock flag reads ask the setting"
exit $bad
