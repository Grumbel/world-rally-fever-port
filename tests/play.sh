#!/usr/bin/env bash
# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
# Play fixed scenes on the virtual clock and compare the pictures.
# play.sh [--update] WRF GAME [OPTION...]
# The pictures stay the same with and without --original, which does not take
# races apart.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
update=
if [ "${1-}" = --update ]; then update=1; shift; fi
wrf=$(realpath "$1") game=$(realpath "$2")
shift 2
options=("$@")
out=$(mktemp -d)
export SDL_AUDIO_DRIVER=dummy

# scene NAME "TIMES IN MS" OPTIONS...
scene() {
    local name=$1 times=$2 t snapshots=()
    shift 2
    for t in $times; do snapshots+=(--snapshot "$t" "$out/$name-$t.png"); done
    timeout -s KILL 90 "$wrf" --headless --virtual-clock --config-dir "$out/$name/config" --state-dir "$out/$name" \
        "${snapshots[@]}" "${options[@]}" "$@" "$game" > "$out/$name.log" 2>&1 ||
        { echo "$name failed:"; cat "$out/$name.log"; return 1; }
}

pids=()
scene logos "4000 8000 11000" & pids+=($!)
scene france "2500 9000 14000" --demo 02 & pids+=($!)
{
    scene new-york "2500 9000 14000" --demo 32 --save-state 7000 "$out/state.wrf" &&
        # The same pictures again, from another program
        scene loaded "9000 14000" --demo 02 --load-state "$out/state.wrf"
} & pids+=($!)
scene lose "5000 14000 19700 22000 27000" --skip-intro --replay "$here/lose.txt" & pids+=($!)
# Every cheat that a short race shows, on a track of another cup
scene cheats "10500 24000 34000" --skip-intro --replay "$here/cheats.txt" --set cheat-track=16 \
    --set cheat-credits=1 --set cheat-speed=150 --set cheat-rivals=60 --set cheat-cars=1 \
    --set cheat-obstacles=1 --set cheat-recovery=1 --set cheat-shield=1 --set cheat-weapon=2 & pids+=($!)
# The only program that reads the keyboard with an interrupt
scene setup "7000 11000 16000" --skip-intro --replay "$here/setup.txt" & pids+=($!)
# Every option for graphics, changed from the one in SETUP.CFG
scene graphics "20300 24000" --skip-intro --replay "$here/cheats.txt" --set graphics-rotation=0 \
    --set graphics-pan=1 --set graphics-depth=1 --set graphics-objects=0 --set graphics-road=0 \
    --set graphics-dust=0 & pids+=($!)
scene credits "1500 6000" --run CREDITS/CREDITS.EXE & pids+=($!)
failed=0
for pid in "${pids[@]}"; do wait "$pid" || failed=1; done
[ "$failed" = 0 ] || { echo "Output is in $out"; exit 1; }

cd "$out"
for f in *.png; do
    echo "$(magick "$f" -depth 8 rgb:- | sha256sum | cut -d' ' -f1)  $f"
done > pictures.sha256
if [ -n "$update" ]; then
    cp pictures.sha256 "$here/play.sha256"
    echo "Updated from $out; look at the pictures there."
elif diff "$here/play.sha256" pictures.sha256; then
    echo "All $(wc -l < pictures.sha256) pictures match."
else
    echo "Pictures differ, see $out"
    exit 1
fi
