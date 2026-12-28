#!/bin/bash
# The whole host side of a new shader pack, in one command, repeatable after any change of the generator, its switches or what the game draws.
#   usage: harvest.sh [-o DIR] [-l "tour ..."] [FILE ...]
#   FILE   shader_cache.gxc from a console (merged into the pack) and console log.txt files (their pack-miss lines are compared)
#   DIR    work and result folder (default /tmp/mp4-harvest); tours already done there are kept while the sources are unchanged
#   HEAVY  if set, every build and tour is run through this wrapper (a shared machine's job lock)
# Writes: port/vita/shaderpack/keys.dump, keys.txt (the key list of every tour, with the other bone counts of each skinned shader)
#         DIR/keys/mp5_warm.txt (programs to patch per overlay; copy it over by hand: thousands of lines, its patcher memory never seen on a console)
#         DIR/mp5_gxp.pack (of the checked-in pack and the card caches, only the shaders this game asks for and the back end's own nine), DIR/todo.dump (what the
#         console still has to compile) and prints the counts.
# The program is built like the player's: the renderer without its diagnostics and other games' parts (they choose some draw paths, so some texts).
# Console side: see README.md ("Console, one go").
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../../.." && pwd)
out=/tmp/mp4-harvest; list=
while getopts "o:l:" o; do case $o in o) out=$OPTARG;; l) list=$OPTARG;; *) exit 64;; esac; done; shift $((OPTIND - 1))
mkdir -p "$out"
bd=$root/build/harvest
[ -f "$bd/build.ninja" ] || cmake -S "$root/port" -B "$bd" -G Ninja -DMP5_GX_BACKEND=null -DMP5_HOST_OPT="-O2 -g1" "-DCMAKE_CXX_FLAGS=-DVGX_SLIM_MELEE=1 -DPORT_RUNTIME_DIAGNOSTICS=0"
$HEAVY ninja -C "$bd" -j2 mp4_host32 > "$out/build.log" 2>&1 || { tail -20 "$out/build.log"; exit 1; }
# texts depend on the program that wrote them: a new binary or new switches start the tours again
id=$( (sha256sum < "$bd/mp4_host32"; cat "$here/tour.sh" "$root/port/tools/tour/scenes.txt" "$root/port/tools/tour/pads/"*.pad ) | sha256sum | cut -c1-16)
[ "$(cat "$out/id" 2>/dev/null)" = "$id" ] || { rm -rf "$out/tour"; echo "$id" > "$out/id"; }
[ -n "$list" ] || list=$("$here/tour.sh" -n)
todo=(); for t in $list; do [ -f "$out/tour/done/$t" ] || todo+=("$t"); done
# one job for all of it, two tours side by side (a wait for a shared machine's lock takes longer than many tours)
half() { local i; for ((i = $1; i < ${#todo[@]}; i += 2)); do printf '%s ' "${todo[$i]}"; done; }
if [ ${#todo[@]} -gt 0 ]; then
  $HEAVY bash -c '"$1" -e "$2" -o "$3" -l "$4" & "$1" -e "$2" -o "$3" -l "$5"; wait' - "$here/tour.sh" "$bd/mp4_host32" "$out/tour" "$(half 0)" "$(half 1)" || true
fi
missing=; for t in $list; do [ -f "$out/tour/done/$t" ] || missing="$missing $t"; done
python3 "$here/mkkeys.py" -o "$out/keys" "$out"/tour/dumps/*.dump > "$out/mkkeys.log"
python3 "$here/skinkeys.py" "$out/keys/keys.dump" -o "$out/keys/keys.all.dump"
cp "$out/keys/keys.all.dump" "$here/keys.dump"; cp "$out/keys/keys.txt" "$here/keys.txt"
caches=(); logs=()
for f in "$@"; do if [ "$(head -c4 "$f")" = MP5G ]; then caches+=("$f"); else logs+=("$f"); fi; done
python3 "$root/port/gxm/pack/mkpack.py" merge "$out/all.pack" "$here/mp5_gxp.pack" "${caches[@]}"
python3 "$here/packcheck.py" "$here/keys.dump" "$out/all.pack" "${logs[@]}" --prune "$out/mp5_gxp.pack" > /dev/null
python3 "$root/port/tools/release/check_gxp_pack.py" "$out/mp5_gxp.pack" --texts "$here/keys.dump" | tail -15
python3 "$here/packcheck.py" "$here/keys.dump" "$out/mp5_gxp.pack" "${logs[@]}" --todo "$out/todo.dump" | grep -v "not in the list:"
echo "tours not finished:${missing:- none}"
echo "tours that stopped early (their scene may be incomplete):"; awk -F'\t' '$2 != 0 {print "  " $1 " rc=" $2}' "$out/tour/summary.tsv" | sort -u
