#!/bin/bash
# net_list.sh <tag>: a server of the online list on this PC (LAN address, own certificate), the PC twin hosts a public game on it,
# the Wii U finds it on the list and joins it. Run under heavy-flock -g.
tag=$1; shift
S=/mnt/ProgettiNas/rac1-scratch/wiiu-online; D=$S/$tag; rm -rf "$D"; mkdir -p "$D"/{srv,h/d,h/c}
N=$HOME/progetti/rac1-scratch/net-play; IP=192.168.132.197
W=$HOME/progetti/rac1-native-game-wiiu-dev; P=/mnt/ProgettiNas/rac1-scratch/wiiu-dev-pc/rac1-native
cp -a "$N/m8/card_guest" "$D/h/card"
"$N/srv2/build/rac-net-server" --relay --port 47120 > "$D/relay.log" 2>&1 & R=$!
"$N/srv2/rnn" -listen $IP:8471 -tls self-signed -allow-private -data "$D/srv" -relay $IP:47120 -name "Prova locale" > "$D/rnn.log" 2>&1 & L=$!
trap 'kill $R $L 2>/dev/null' EXIT
sleep 2
A=$(grep -o 'https://[^ "]*#sha256=[A-Za-z0-9_-]*' "$D/rnn.log" | head -1 | sed -E "s|https://[^#]*#|https://$IP:8471#|")
[ -n "$A" ] || { echo "server: no address"; cat "$D/rnn.log"; exit 1; }
( cd "$D/h"; . "$N/gpu.sh"; ulimit -c 0
  exec systemd-run --user --scope -q -p MemoryMax=8G -p MemorySwapMax=0 -p RuntimeMaxSec=${PC_SECS:-300} env RAC1_ASSETS=$HOME/progetti/rac1-native-game-dev/assets RAC1_HEADLESS=1 RAC1_REALTIME=1 RAC1_NO_MOVIES=1 RAC1_LANGUAGE=0 RAC1_BOOT=0 RAC1_MEMCARD=0 RAC1_LEVEL=1 RAC1_NET_SERVER="$A" XDG_DATA_HOME="$D/h/d" XDG_CONFIG_HOME="$D/h/c" RAC1_MEMCARD_DIR="$D/h/card" RAC1_FRAMES=${PC_FRAMES:-12000} RAC1_MP_PAGE_SCRIPT=300:public,320:${HOST:-host-free},900:net-look nice -n 10 $P --debug-tools > "$D/pc.log" 2>&1 ) & G=$!
cd "$W"
BUILD=/mnt/ProgettiNas/rac1-scratch/wiiu-dev-build BENCH_DIR=$D WIIU_TIMEOUT=${WIIU_SECS:-220} timeout 280 ports/wiiu/tools/bench.sh join RAC1_LEVEL=1 RAC1_NET_SERVER="$A" "RAC1_MP_PAGE_SCRIPT=${WSCRIPT:-300:net-look,700:net-look,800:net:0}" "$@" 2>&1 | sed -n 1,3p
kill $G 2>/dev/null; wait $G 2>/dev/null
echo "== server"; tail -5 "$D/rnn.log" | cut -c1-200
echo "== Wii U"; grep -a "\[net\]\|\[mp\]" "$D/join.udp.log" | head -40 | cut -c1-220
echo "== PC"; grep -a "\[net\]\|\[mp\]" "$D/pc.log" | head -40 | cut -c1-220
