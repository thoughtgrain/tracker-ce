#!/usr/bin/env python3
"""Writes the samples the browser test loads: make_samples.py <card>/Samples

Each is a tone that's loud for the first half of every second and quieter for the second
half, so a test can tell from the audio alone that it came in at the right speed. The
formats are the ones a sample pack comes in: 48 kHz 24 bit (the "extensible" header DAWs
write), 96 kHz float, plain 16 bit mono and stereo, and a file that only claims to be a WAV.
"""
import math
import os
import struct
import sys


def wav(path, rate, bits, channels, seconds, kind=1, freq=220.0, extensible=False):
    data = bytearray()
    for i in range(int(rate * seconds)):
        for c in range(channels):
            level = 1.0 if (i * 2 // rate) % 2 == 0 else 0.25
            v = 0.6 * level * math.sin(2 * math.pi * freq * (c + 1) * i / rate)
            if kind == 3:
                data += struct.pack('<f', v)
            elif bits == 16:
                data += struct.pack('<h', int(v * 32767))
            else:
                data += struct.pack('<i', int(v * 8388607))[:3]
    align = channels * bits // 8
    if extensible:
        fmt = struct.pack('<HHIIHHHHIH14s', 0xFFFE, channels, rate, rate * align, align, bits, 22, bits, 3, kind, b'')
    else:
        fmt = struct.pack('<HHIIHH', kind, channels, rate, rate * align, align, bits)
    body = b'WAVEfmt ' + struct.pack('<I', len(fmt)) + fmt + b'data' + struct.pack('<I', len(data)) + data
    with open(path, 'wb') as f:
        f.write(b'RIFF' + struct.pack('<I', len(body)) + body)


root = sys.argv[1]
os.makedirs(root + '/Drums', exist_ok=True)
os.makedirs(root + '/Field', exist_ok=True)
wav(root + '/Drums/Break 48k 24bit.wav', 48000, 24, 2, 3.0, extensible=True)
wav(root + '/Drums/Hat float 96k.wav', 96000, 32, 1, 1.0, kind=3, freq=3000)
wav(root + '/Drums/kick mono.wav', 44100, 16, 1, 0.5, freq=60)
wav(root + '/Field/Rain on a tin roof recorded in the back garden.wav', 44100, 16, 2, 6.0, freq=500)
wav(root + '/Pad stereo.wav', 44100, 16, 2, 2.0, freq=330)
with open(root + '/notes.txt', 'w') as f:
    f.write('not a sample')
with open(root + '/broken.wav', 'wb') as f:
    f.write(b'RIFFxxxxWAVEjunk')
