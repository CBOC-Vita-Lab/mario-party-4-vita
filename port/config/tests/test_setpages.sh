#!/bin/bash
# Builds the Settings pages' texts with settings_page.c and walks them with the game's window.c (32-bit, as the host build).
set -e
D=$(cd "$(dirname "$0")/.." && pwd); P=$(cd "$D/.." && pwd); R=$(cd "$P/.." && pwd); T=$(mktemp -d)
INC="-I$P/third_party/musyx/include -I$P/audio -I$P/include -I$P/config -I$P/vita/src/ui -I$P/net/ui -I$P/third_party -I$R/src"
DEF="-DMUSY_TARGET=MUSY_TARGET_PC -DTARGET_PC=1 -DBYTESWAPPING=1 -DTARGET_HOST=1 -DVERSION=1 -DNON_MATCHING=1 -DMUSY_VERSION_MAJOR=1 -DMUSY_VERSION_MINOR=5 -DMUSY_VERSION_PATCH=4"
FL="-m32 -fno-pie -O1 -std=gnu11 -fpermissive -funsigned-char -fno-strict-aliasing -fwrapv -w -include $P/include/port/pc_compat.h -idirafter $R/include -ffunction-sections -fdata-sections"
for f in $D/tests/test_setpages_win.c $D/tests/test_setpages.c $D/mp5_settings.c $D/mp5_msgfix.c $P/vita/src/ui/controls_layout.c; do
  gcc $FL $DEF $INC -c $f -o $T/$(basename $f .c).o
done
gcc -m32 -no-pie -Wl,--gc-sections $T/*.o -o $T/setpages
$T/setpages
rm -rf $T
