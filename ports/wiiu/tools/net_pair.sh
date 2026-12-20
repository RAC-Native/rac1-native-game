#!/bin/bash
# pair.sh <tag> [Wii U settings...]: the Wii U hosts (bench.sh, Novalis), the PC twin joins headless
tag=$1; shift
D=/mnt/ProgettiNas/rac1-scratch/wiiu-net-$tag; rm -rf $D; mkdir -p $D/a/d $D/a/c; cp -a ~/progetti/rac1-scratch/net-play/m8/card_guest $D/a/card
P=/mnt/ProgettiNas/rac1-scratch/wiiu-dev-pc/rac1-native
( cd $D/a; . ~/progetti/rac1-scratch/net-play/gpu.sh; ulimit -c 0; sleep ${PC_DELAY:-40}; HF=$HOME/progetti/rac-tools/heavy-flock; [ -n "${NET_PAIR_LOCKED:-}" ] && HF=; exec $HF systemd-run --user --scope -q -p MemoryMax=8G -p MemorySwapMax=0 -p RuntimeMaxSec=${PC_SECS:-300} env RAC1_ASSETS=$HOME/progetti/rac1-native-game-dev/assets RAC1_HEADLESS=1 RAC1_NO_MOVIES=1 RAC1_NET_DROP_IN=1 RAC1_NET_AUTO_DRIVER=heroes RAC1_NET_AUTO_PLAYERS=2 RAC1_NET_SERVER= RAC1_NET_PUNCH=0 XDG_DATA_HOME=$D/a/d XDG_CONFIG_HOME=$D/a/c RAC1_NET_AUTO_AT=300 RAC1_FRAMES=${PC_FRAMES:-2600} RAC1_MEMCARD_DIR=$D/a/card RAC1_SESSION_LOAD_AT=200:3 RAC1_MULTIHERO_NET_VIEW=own RAC1_MULTIHERO_PLAYER_FILE=$D/a/p.r1pp RAC1_SIM_INPUT=shipwalk RAC1_NET_AUTO=join:192.168.0.16 ${PC_EXTRA:-} nice -n 10 $P --debug-tools > $D/a.log 2>&1 ) &
cd /home/daino/progetti/rac1-native-game-wiiu-dev
BUILD=/mnt/ProgettiNas/rac1-scratch/wiiu-dev-build BENCH_DIR=$D WIIU_TIMEOUT=${WIIU_SECS:-330} timeout 380 ports/wiiu/tools/bench.sh host RAC1_LEVEL=1 RAC1_FRAMES=${WIIU_FRAMES:-2600} RAC1_NET_AUTO=host RAC1_NET_AUTO_AT=600 RAC1_NET_AUTO_DRIVER=heroes RAC1_NET_AUTO_PLAYERS=2 RAC1_NET_SERVER= RAC1_NET_PUNCH=0 RAC1_NET_DROP_IN=1 "$@" 2>&1 | sed -n 1,3p
wait
echo "== Wii U"; grep -a "\[net\]\|\[udp\]" $D/host.udp.log | head -${N:-40}
echo "== PC"; grep -a "\[net\]" $D/a.log | head -${N:-40}
