#!/usr/bin/env bash
# Builds and runs party_sim.cpp: party_sim.sh <outdir> one|sweep ...   (a few seconds to build, one core)
set -eu
H="$(cd "$(dirname "$0")" && pwd)"; N="$H/.."; O=$1; shift; mkdir -p "$O"; X="g++ -std=c++17 -O2 -g -w -I$N -I$N/vendor -I$N/vendor/vlink -I$N/vendor/vlink/online -DMP5NET_TESTHOOKS"
if [ ! -x "$O/party_sim" ] || [ "$N/mp5net_core.cpp" -nt "$O/party_sim" ] || [ "$H/party_sim.cpp" -nt "$O/party_sim" ]; then
  $X -fPIC -shared -o "$O/engine.so.0" "$N/mp5net_core.cpp"; for i in 1 2 3; do cp "$O/engine.so.0" "$O/engine.so.$i"; done
  $X -rdynamic -o "$O/party_sim" "$H/party_sim.cpp" -ldl
fi
ENGINE_SO="$O/engine.so" exec "$O/party_sim" "$@"
