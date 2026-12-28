#!/usr/bin/env bash
# Fails when a weak C stub in the linked Vita ELF has a real (strong) definition sitting unused in one of the build's archives.
# A weak definition satisfies the reference, so the linker never pulls the real object out of its .a: the feature is silently
# left out (00.10-1220d shipped the no-op Settings page this way).  C++ inline/template symbols (_Z...) and compiler/libc
# internals (__...) are weak by design and are skipped.
#   usage: check_weak_shadow.sh [build/vita]      (needs VITASDK)
set -euo pipefail
B=${1:-build/vita}
NM=${VITASDK:?set VITASDK}/bin/arm-vita-eabi-nm
ELF=$B/mp5_vita
[ -f "$ELF" ] || { echo "check_weak_shadow: no $ELF"; exit 2; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
"$NM" "$ELF" | awk '$2=="W"||$2=="V"{print $3}' | grep -v '^_Z\|^__' | sort -u > "$T/weak"
shopt -s nullglob
libs=("$B"/*.a "$B"/modules/*.a "$B"/gx/*.a "$B"/gx/gxm_build/*.a)
"$NM" -A "${libs[@]}" 2>/dev/null | awk '$2~/^[TDBR]$/{split($1,a,":"); print $3" "a[1]":"a[2]}' | sort -u -k1,1 > "$T/strong"
join "$T/weak" "$T/strong" > "$T/hit" || true
if [ -s "$T/hit" ]; then
  echo "check_weak_shadow: $(wc -l < "$T/hit") weak stub(s) hide a real definition that the link left out:"
  sed 's/^/  /' "$T/hit"
  exit 1
fi
echo "check_weak_shadow: ok ($(wc -l < "$T/weak") weak C symbols, none hides a real definition)"
