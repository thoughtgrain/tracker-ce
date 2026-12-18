#!/usr/bin/env bash
# The looper's simulator tests: build it, run the scripted sessions, check what came out.
#
#   looper/tests/sim/run.sh [output-dir]
#
# tour.txt  walks every page on a build with the Tracker's real memory size.
# long.txt  records a loop longer than memory on a build with 4 MB, saves it, clears, loads
#           it back and plays it: the audio must have no holes anywhere.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
looper="$here/../.."
out="${1:-$looper/build-test/sim}"
mkdir -p "$out/card/Firmware" "$out/tour" "$out/long"
echo placeholder > "$out/card/Firmware/Example_firmware.ptf"

make -C "$looper/host" -j"$(nproc)" >/dev/null
make -C "$looper/host" -j"$(nproc)" MEMORY=4194304 >/dev/null

sim="$looper/host/build/looper-sim"
small="$looper/host/build-small/looper-sim"

"$sim" --make-card "$out/tour.img" --from "$out/card" --size 64 >/dev/null
"$sim" --card "$out/tour.img" --headless --script "$here/tour.txt" --out "$out/tour"

"$small" --make-card "$out/long.img" --from "$out/card" --size 128 >/dev/null
"$small" --card "$out/long.img" --headless --script "$here/long.txt" --out "$out/long"
mkdir -p "$out/long/card"
"$small" --extract-card "$out/long.img" --to "$out/long/card" >/dev/null

python3 - "$out" <<'PY'
import struct, sys, wave

out = sys.argv[1]
failed = False

def holes(path, least_seconds):
    """Tenth-of-a-second windows with no signal: the input was a steady tone, so any is a hole."""
    global failed
    w = wave.open(path)
    n = w.getnframes()
    data = struct.unpack('<%dh' % (2 * n), w.readframes(n))
    quiet = [i / 44100 for i in range(0, n - 4410, 4410) if max(abs(x) for x in data[2 * i:2 * (i + 4410):7]) < 500]
    ok = not quiet and n >= least_seconds * 44100
    failed = failed or not ok
    print('%s %s: %.1f s, %d silent windows' % ('ok  ' if ok else 'FAIL', path[len(out) + 1:], n / 44100, len(quiet)))

holes(out + '/tour/mix.wav', 2.9)
holes(out + '/long/long-play.wav', 41)             # the long loop, played from memory and card
holes(out + '/long/card/Looper/05/track1.wav', 39)  # the project file a save wrote
holes(out + '/long/long-loaded.wav', 41)           # the same loop after clear and load
sys.exit(1 if failed else 0)
PY
echo "looper simulator tests passed"
