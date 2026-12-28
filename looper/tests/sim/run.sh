#!/usr/bin/env bash
# The looper's simulator tests: build it, run the scripted sessions, check what came out.
#
#   looper/tests/sim/run.sh [output-dir]
#
# tour.txt  walks every page on a build with the Tracker's real memory size, and runs the
#           load log, which has to come out of the card well formed.
# long.txt  records a loop longer than memory on a build with 4 MB, saves it, clears, loads
#           it back and plays it, on a card with a real card's speed: the audio must have no
#           holes anywhere.
# samples.txt browses the card, auditions a WAV and loads two in different formats into
#           loops: the project saved afterwards has to hold them at the right lengths.
# import.txt imports a tracker project: the loops rendered from it have to be on the card at
#           their bar lengths.
# locks.txt sets step locks, a scene and a song, saves, clears, loads and saves again: the settings
#           file has to hold them, and come out the same the second time.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
looper="$here/../.."
out="${1:-$looper/build-test/sim}"
mkdir -p "$out/card/Firmware" "$out/tour" "$out/long" "$out/locks" "$out/samples" "$out/samples-card/Samples"
echo placeholder > "$out/card/Firmware/Example_firmware.ptf"

make -C "$looper/host" -j"$(nproc)" >/dev/null
make -C "$looper/host" -j"$(nproc)" MEMORY=4194304 >/dev/null

sim="$looper/host/build/looper-sim"
small="$looper/host/build-small/looper-sim"

"$sim" --make-card "$out/tour.img" --from "$out/card" --size 64 >/dev/null
"$sim" --card "$out/tour.img" --headless --script "$here/tour.txt" --out "$out/tour"

mkdir -p "$out/tour/card"
"$sim" --extract-card "$out/tour.img" --to "$out/tour/card" >/dev/null

"$sim" --make-card "$out/locks.img" --from "$out/card" --size 64 >/dev/null
"$sim" --card "$out/locks.img" --headless --script "$here/locks.txt" --out "$out/locks"
mkdir -p "$out/locks/card"
"$sim" --extract-card "$out/locks.img" --to "$out/locks/card" >/dev/null

python3 "$here/make_samples.py" "$out/samples-card/Samples"
"$sim" --make-card "$out/samples.img" --from "$out/samples-card" --size 64 >/dev/null
"$sim" --card "$out/samples.img" --headless --script "$here/samples.txt" --out "$out/samples"
mkdir -p "$out/samples/card"
"$sim" --extract-card "$out/samples.img" --to "$out/samples/card" >/dev/null

"$small" --make-card "$out/long.img" --from "$out/card" --size 128 >/dev/null
# A modest card, not an instant one: 4 MB/s reads, 2 MB/s writes, 0.3 ms a command and a
# 120 ms pause after every 2 MB written. The loop has to play without holes on that.
"$small" --card "$out/long.img" --headless --card-speed 4000,2000,300,120 --script "$here/long.txt" --out "$out/long"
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

# The tour records a drum pattern, which has real gaps between hits: only its length and that
# it's mostly sound are checked.
def sounding(path, least_seconds):
    global failed
    w = wave.open(path)
    n = w.getnframes()
    data = struct.unpack('<%dh' % (2 * n), w.readframes(n))
    windows = [max(abs(x) for x in data[2 * i:2 * (i + 4410):7]) >= 500 for i in range(0, n - 4410, 4410)]
    ok = n >= least_seconds * 44100 and sum(windows) * 2 > len(windows)
    failed = failed or not ok
    print('%s %s: %.1f s, sound in %d of %d windows' % ('ok  ' if ok else 'FAIL', path[len(out) + 1:], n / 44100, sum(windows), len(windows)))

sounding(out + '/tour/mix.wav', 2.9)
holes(out + '/long/long-play.wav', 41)             # the long loop, played from memory and card
holes(out + '/long/card/Loopsie/05/track1.wav', 39)  # the project file a save wrote
holes(out + '/long/long-loaded.wav', 41)           # the same loop after clear and load

# The sample browser. Each sample is loud for the first half of every second and quiet for
# the second, so the audio says whether it came in at the right speed: the 3 s break was
# 48 kHz and has to be 3 s here; the 2 s pad was padded with silence to that one bar.
def loaded(path, frames, seconds):
    global failed
    w = wave.open(path)
    n = w.getnframes()
    data = struct.unpack('<%dh' % (2 * n), w.readframes(n))
    peak = lambda a, b: max(abs(x) for x in data[2 * int(a * 44100):2 * int(b * 44100)])
    ok = n == frames and all(peak(s + 0.05, s + 0.45) > 15000 and 3000 < peak(s + 0.55, s + 0.95) < 8000 for s in range(seconds))
    ok = ok and (seconds * 44100 >= n or peak(seconds + 0.05, n / 44100 - 0.05) == 0)
    failed = failed or not ok
    print('%s %s: %d frames' % ('ok  ' if ok else 'FAIL', path[len(out) + 1:], n))

def heard(path):
    global failed
    w = wave.open(path)
    n = w.getnframes()
    ok = max(abs(x) for x in struct.unpack('<%dh' % (2 * n), w.readframes(n))) > 8000
    failed = failed or not ok
    print('%s %s: %s' % ('ok  ' if ok else 'FAIL', path[len(out) + 1:], 'sound' if ok else 'silent'))

loaded(out + '/samples/card/Loopsie/06/track1.wav', 132300, 3)
loaded(out + '/samples/card/Loopsie/06/track2.wav', 132300, 2)
heard(out + '/samples/samples-preview.wav')
heard(out + '/samples/samples-mix.wav')

# The load log the tour switched on: a header, then rows that all have the header's columns,
# one of them after the mark, and loops showing as playing.
log = [l for l in open(out + '/tour/card/Loopsie/Logs/log001.csv').read().split('\n') if l and not l.startswith('#')]
names, rows = log[0].split(','), [l.split(',') for l in log[1:]]
ok = len(rows) >= 5 and all(len(r) == len(names) for r in rows) and rows[-1][names.index('marks')] == '1' \
    and any(r[names.index('t1_state')] == 'P' for r in rows) and all(int(r[names.index('blocks')]) > 300 for r in rows[1:])
failed = failed or not ok
print('%s load log: %d columns, %d rows' % ('ok  ' if ok else 'FAIL', len(names), len(rows)))

# The project written before the clear and the one written after the load.
first = open(out + '/locks/card/Loopsie/03/project.txt').read()
again = open(out + '/locks/card/Loopsie/04/project.txt').read()
# +7 on step 3, Reverse on 5, Level 0 on 8, and modulator 1 on loop 1's Cutoff by 30
# and a song of scene 1 for 4 bars, then for 2
wanted = ['s 0 2 0 32', 's 0 4 1 256', 's 0 7 2 2048', 'm 0 0 8 30', 'o 0 1 4', 'o 1 1 2']
# and Perform: column 3 is Pitch - on loops 1, 3 and 4, and scene 1 holds its -7 on those loops
TRIM = 78  # kTrimStart; the three after it are its fine part, the end and the end's fine part
wanted += ['s 0 5 2 2305', 's 0 6 2 2305']  # kFxRec << 8 | 1: overdub once
# (-7 is 18; a chance of a half is 4 in the word's top three bits: 18 + (4 << 13))
wanted += ['s 0 5 0 32786', 's 0 6 0 32786', 'p 0 %d 24' % TRIM, 'p 0 %d 0' % (TRIM + 1), 'p 0 %d 96' % (TRIM + 2)]
wanted += ['k 2 2 13', 'h 0 0 0 2 0 0 0 0 0 0 0 0 0 0', 'h 0 1 0 0 0 0 0 0 0 0 0 0 0 0',
           'h 0 2 0 2 0 0 0 0 0 0 0 0 0 0']
lines = first.split('\n')
ok = all(w in lines for w in wanted) and any(l.startswith('c 0 ') for l in lines) and first == again
failed = failed or not ok
print('%s locks: %d step locks and %d scene in the project, %s after a load' % (
    'ok  ' if ok else 'FAIL', sum(l.startswith('s ') for l in lines), sum(l.startswith('c ') for l in lines),
    'identical' if first == again else 'DIFFERENT'))
sys.exit(1 if failed else 0)
PY
# import.txt opens a tracker project (written the way the Tracker saves one), routes four of its
#           tracks to the loops and imports: the rendered WAVs have to be on the card, two
#           bars and one bar long at the project's 128 bpm.
mkdir -p "$out/import-card/Firmware" "$out/import-card/Projects/Night bus" "$out/import/card"
echo placeholder > "$out/import-card/Firmware/Example_firmware.ptf"
python3 "$here/make_tracker_project.py" "$out/import-card/Projects/Night bus"
"$sim" --make-card "$out/import.img" --from "$out/import-card" --size 64 >/dev/null
"$sim" --card "$out/import.img" --headless --script "$here/import.txt" --out "$out/import"
"$sim" --extract-card "$out/import.img" --to "$out/import/card" >/dev/null
python3 - "$out/import/card/Loopsie/Import" <<'PY'
import os, sys
want = {'P01 T1.wav': 2, 'P01 T3.wav': 2, 'P02 T5.wav': 1}
bar = 44100 * 240 / 128
ok = True
for name, bars in want.items():
    path = os.path.join(sys.argv[1], name)
    frames = (os.path.getsize(path) - 44) / 4 if os.path.exists(path) else 0
    ok = ok and abs(frames - bars * bar) < 2
print('%s import: %d rendered loops on the card at their bar lengths' % ('ok  ' if ok else 'FAIL', len(want)))
sys.exit(0 if ok else 1)
PY
echo "looper simulator tests passed"
