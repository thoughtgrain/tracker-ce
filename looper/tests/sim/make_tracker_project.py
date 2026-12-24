# Writes a tracker project the way the Tracker saves one: mkproj.py <card>/Projects/<name>
import math, os, random, struct, sys
root = sys.argv[1]
for d in ("patterns", "instruments"):
    os.makedirs(os.path.join(root, d), exist_ok=True)
proj = bytearray(2324); proj[0:2] = b"MT"; proj[8] = 18
struct.pack_into("<f", proj, 448, 128.0); proj[1273] = 1
proj[2064:2064 + 9] = b"Night bus"
open(os.path.join(root, "project.mt"), "wb").write(proj)

def inst(number, name, audio, mode=0, vol=50, env=None, loop=(1, 65534), cutoff=None):
    v = bytearray(16 + 372 + 4); v[0:2] = b"TI"; v[8] = 9; struct.pack_into("<H", v, 12, 372)
    p = 16; v[p] = 1; struct.pack_into("<I", v, p + 44, len(audio)); v[p + 60] = mode
    struct.pack_into("<4H", v, p + 62, 0, loop[0], loop[1], 65535)
    struct.pack_into("<f", v, p + 76, 1.0)
    if env:
        struct.pack_into("<H", v, p + 82, env[0]); struct.pack_into("<H", v, p + 86, env[1])
        struct.pack_into("<f", v, p + 88, env[2]); struct.pack_into("<H", v, p + 92, env[3]); v[p + 95] = 1
    else:
        struct.pack_into("<f", v, p + 88, 1.0)
    struct.pack_into("<f", v, p + 244, cutoff if cutoff is not None else 1.0); v[p + 253] = 1 if cutoff is not None else 0
    v[p + 256] = vol; struct.pack_into("<h", v, p + 260, 50); v[p + 370] = 16
    v += struct.pack("<%dh" % len(audio), *audio)
    open(os.path.join(root, "instruments", "%d %s.pti" % (number, name)), "wb").write(v)

R = 44100
kick = [int(16000 * math.exp(-i / 4000) * math.sin(2 * math.pi * (45 * i / R + 60 * (1 - math.exp(-i / 900)) / 8))) for i in range(R // 3)]
random.seed(4)
hat = [int(7000 * math.exp(-i / 1200) * random.uniform(-1, 1)) for i in range(R // 8)]
snare = [int(11000 * math.exp(-i / 3000) * (0.6 * random.uniform(-1, 1) + 0.4 * math.sin(2 * math.pi * 190 * i / R))) for i in range(R // 4)]
saw = [int(7000 * (2 * ((261.63 * i / R) % 1) - 1)) for i in range(R)]
inst(1, "Kick", kick); inst(2, "Hat", hat, vol=40); inst(3, "Snare", snare)
inst(4, "Bass", saw, mode=1, env=(4, 200, 0.5, 120), loop=(6000, 60000), cutoff=0.55)

def pattern(number, steps, tracks):
    v = bytearray(28 + 12 * 1025 + 4); v[0:2] = b"KS"; v[8] = 6
    for t in range(12):
        base = 28 + t * 1025; v[base] = steps - 1
        for s in range(128):
            note, ins, f0, v0, vol = tracks.get(t, {}).get(s, (-1, 0, 0, 0, -1))
            struct.pack_into("<bBBBBBbb", v, base + 1 + s * 8, note, ins, f0, v0, 0, 0, vol, -1)
    open(os.path.join(root, "patterns", "pattern_%02d.mtp" % number), "wb").write(v)

N = lambda note, ins, f0=0, v0=0, vol=-1: (note, ins, f0, v0, vol)
kick_t = {s: N(60, 0) for s in (0, 4, 8, 12, 16, 20, 24, 28, 30)}
hat_t = {s: N(60, 1, vol=50 if s % 4 == 2 else 30) for s in range(0, 32, 2)}
hat_t[30] = N(60, 1, 3, 3)  # a roll into the turn
snare_t = {s: N(60, 2) for s in (4, 12, 20, 28)}
bass_t = {0: N(36, 3), 6: N(-4, 0), 8: N(36, 3), 11: N(39, 3), 14: N(-4, 0), 16: N(34, 3), 22: N(-4, 0), 24: N(41, 3), 28: N(43, 3, 27, 70), 31: N(-4, 0)}
midi_t = {0: N(60, 50), 8: N(64, 50)}
pattern(1, 32, {0: kick_t, 1: hat_t, 2: snare_t, 4: bass_t, 6: midi_t})
pattern(2, 16, {0: {0: N(60, 0), 6: N(60, 0), 10: N(60, 0)}, 4: {0: N(48, 3), 8: N(-4, 0)}})
