#!/usr/bin/env python3
"""Versa nel fifo di --midi-in una sequenza decisa in anticipo.

La legge il banco di prova sulla macchina (tools/mtest.c, prova 2) dal
buffer che TOS riempie da se'. La seconda nota arriva SENZA status byte,
in running status: e' il caso che in ingresso si sbaglia piu' spesso.

I byte di uno stesso messaggio partono distanziati, e c'e' un motivo
misurato. Ogni tanto la prova falliva perche' un byte non arrivava, e
guardando i casi si vedeva che era SEMPRE il secondo byte di un messaggio da
tre: "90 3C 64" diventava "90 64", "B0 0A 40" diventava "B0 40". I messaggi
da due byte non perdevano mai niente. E' la firma di una sovrapposizione in
ingresso: il secondo byte arriva prima che il primo sia stato letto, e lo
scrive sopra. Il byte mancante non entrava nemmeno nel buffer di TOS, quindi
si perdeva FUORI dall'Atari, nel tratto fifo-emulatore; non e' un difetto di
MIDITRAK e su una macchina vera non succede.

Distanziarli di 2 ms non era bastato, perche' l'emulatore il fifo non lo
legge byte per byte ma a intervalli; serve una pausa piu' lunga di un quadro
video (20 ms). Con 30 ms ogni byte arriva per conto suo.

    90 3C 64   nota 60 velocity 100, premuta
    3C 00      e lasciata (running status)
    40 50      nota 64 velocity 80, premuta (running status)
    40 00      e lasciata
    B0 07 40   controller 7 (volume) = 64
    C0 05      program change 5
"""
import sys
import time

SEQUENZA = [
    (0.0, [0x90, 0x3C, 0x64]),
    (0.4, [0x3C, 0x00]),
    (0.3, [0x40, 0x50]),
    (0.4, [0x40, 0x00]),
    (0.3, [0xB0, 0x07, 0x40]),
    (0.2, [0xC0, 0x05]),
]

PAUSA_BYTE = 0.030        # piu' di un quadro video, vedi sopra

path = sys.argv[1]
with open(path, "wb", buffering=0) as f:
    for pausa, byte in SEQUENZA:
        time.sleep(pausa)
        for b in byte:
            f.write(bytes([b]))
            time.sleep(PAUSA_BYTE)
        print("midifeed: " + " ".join("%02X" % b for b in byte))
