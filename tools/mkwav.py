#!/usr/bin/env python3
"""Genera il campione che usa il banco di prova: WAV 8 bit mono, 11025 Hz.

Un colpo con attacco secco e coda che decade, come un tom. Serve un suono
con molta ampiezza all'inizio, cosi' i controlli sul buffer del DMA e sui
volumi dello YM vedono numeri lontani dallo zero invece di un silenzio
che passerebbe per errore.
"""
import math
import sys
import wave

path = sys.argv[1] if len(sys.argv) > 1 else "build/TEST8.WAV"
rate = 11025
n = int(rate * 0.30)

frames = bytearray()
for i in range(n):
    t = i / rate
    v = math.sin(2.0 * math.pi * 220.0 * t) * math.exp(-t * 9.0)
    frames.append(max(0, min(255, int(round(128 + v * 120)))))

w = wave.open(path, "wb")
w.setnchannels(1)
w.setsampwidth(1)
w.setframerate(rate)
w.writeframes(bytes(frames))
w.close()
print("%s: %d campioni a %d Hz, 8 bit mono" % (path, n, rate))
