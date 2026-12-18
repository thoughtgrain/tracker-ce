#!/usr/bin/env bash
# Boots the real firmware headless for Tracker+ and Mini, drives a few screens and a sample
# import, and checks every screenshot and recording against tests/golden.md5.
#
#   platforms/host/tests/smoke.sh            check
#   platforms/host/tests/smoke.sh --update   rewrite golden.md5 after an intended change
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
HOST="$(dirname "$HERE")"
REPO="$(cd "$HOST/../.." && pwd)"
WORK="${SMOKE_WORK:-$HOST/build-smoke}"
UPDATE=0
[[ "${1:-}" == "--update" ]] && UPDATE=1

mkdir -p "$WORK/card/Samples" "$WORK/out"
rm -f "$WORK/out/"*

for p in PLUS MINI; do
    make -C "$HOST" -j"$(nproc)" PRODUCT=$p WINDOW=0 >/dev/null
done

# The card: the repo's sd-card folder plus a one-second 440 Hz sine to import.
cp -r "$REPO/sd-card/." "$WORK/card/"
python3 - "$WORK/card/Samples/sine440.wav" <<'PY'
import math, struct, sys, wave
w = wave.open(sys.argv[1], "wb")
w.setnchannels(1); w.setsampwidth(2); w.setframerate(44100)
w.writeframes(b"".join(struct.pack("<h", int(16000 * math.sin(2 * math.pi * 440 * i / 44100))) for i in range(44100)))
w.close()
PY
SIM_PLUS="$HOST/build-PLUS-headless/tracker-sim"
SIM_MINI="$HOST/build-MINI-headless/tracker-sim"
"$SIM_PLUS" --make-card "$WORK/card.img" --from "$WORK/card" --size 256 >/dev/null
before=$(md5sum "$WORK/card.img" | cut -d' ' -f1)

run() { # product binary script seconds
    local log="$WORK/out/$1.log"
    "$2" --card "$WORK/card.img" --scratch --headless --script "$HERE/$3" --out "$WORK/out" --seconds "$4" >"$log" 2>&1
    if grep -q "interrupts" "$log"; then
        echo "FAIL $1: interrupts were left disabled"; cat "$log"; exit 1
    fi
    tail -1 "$log"
}
run plus "$SIM_PLUS" plus.txt 12
run mini "$SIM_MINI" mini.txt 5

# --scratch must keep the image exactly as it was.
[[ "$(md5sum "$WORK/card.img" | cut -d' ' -f1)" == "$before" ]] || { echo "FAIL: --scratch changed the card image"; exit 1; }

# The recording has to be the sine, not silence: a cheap check that audio reached the output.
python3 - "$WORK/out/plus-pad12.wav" <<'PY'
import struct, sys, wave
w = wave.open(sys.argv[1]); d = w.readframes(w.getnframes())
peak = max(abs(v) for v in struct.unpack("<%dh" % (len(d) // 2), d))
if peak < 1000: sys.exit("FAIL: pad recording is near-silent (peak %d)" % peak)
print("pad12 peak", peak)
PY

(cd "$WORK/out" && md5sum *.png *.wav) > "$WORK/actual.md5"
if [[ $UPDATE == 1 ]]; then
    cp "$WORK/actual.md5" "$HERE/golden.md5"
    echo "golden.md5 updated"
elif diff -u "$HERE/golden.md5" "$WORK/actual.md5"; then
    echo "PASS: $(wc -l <"$HERE/golden.md5") outputs match"
else
    echo "FAIL: outputs differ from golden.md5. The images are in $WORK/out"
    exit 1
fi
