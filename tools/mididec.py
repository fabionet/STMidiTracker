#!/usr/bin/env python3
"""Controlla i byte che il sequencer ha fatto uscire davvero dall'ACIA.

Li raccoglie Hatari con --midi-out. La sequenza e' decisa in anticipo dal
banco di prova sulla macchina (tools/mtest.c, prova 1), percio' qui non si
"interpreta" niente: si confronta byte per byte.

Quello che deve esserci, in questo ordine:

    C0 07           program change della traccia (prog = 7)
    90 3C 64        nota 60 velocity 100
    3C 00           spenta: lo status byte NON si ripete (running status)
    40 64  40 00    nota 64
    43 64  43 00    nota 67
    B0 07 5A        controller 7 = 90
    C0 2A           program change 42
    poi lo stop: per 16 canali Bx 7B 00 (all notes off) e Bx 79 00

Stampa righe "OK  " e "KO  " come il banco sulla macchina, cosi' si
contano insieme.

Quante volte il banco chiama play_stop() dipende da quali prove ha fatto, e
ogni chiamata manda un "panico": si passa il numero come secondo argomento.
"""
import sys

MELODIA = [
    0xC0, 0x07,
    0x90, 0x3C, 0x64,
    0x3C, 0x00,
    0x40, 0x64,
    0x40, 0x00,
    0x43, 0x64,
    0x43, 0x00,
    0xB0, 0x07, 0x5A,
    0xC0, 0x2A,
]
PANICO = []
for c in range(16):
    PANICO += [0xB0 | c, 0x7B, 0x00]
    PANICO += [0xB0 | c, 0x79, 0x00]

NOMI = {0x80: "nota giu'", 0x90: "nota su", 0xA0: "pressione nota",
        0xB0: "controller", 0xC0: "program", 0xD0: "pressione canale",
        0xE0: "pitch bend"}

n_tot = 0
n_bad = 0


def controllo(cond, testo):
    global n_tot, n_bad
    n_tot += 1
    if not cond:
        n_bad += 1
    print(("OK  " if cond else "KO  ") + testo)


def dump(b, quanti=48):
    for i in range(0, min(len(b), quanti), 16):
        riga = " ".join("%02X" % x for x in b[i:i + 16])
        print("--  %04d  %s" % (i, riga))
    if len(b) > quanti:
        print("--  ... e altri %d byte" % (len(b) - quanti))


def messaggi(b):
    """Scorre il flusso rispettando il running status."""
    out, st, i = [], 0, 0
    while i < len(b):
        if b[i] >= 0x80:
            st = b[i]
            i += 1
        if st == 0:
            i += 1
            continue
        quanti = 1 if (st & 0xF0) in (0xC0, 0xD0) else 2
        out.append((st, list(b[i:i + quanti])))
        i += quanti
    return out


def main(path, attesi):
    try:
        b = list(open(path, "rb").read())
    except OSError as e:
        controllo(False, "il file dei byte MIDI non c'e': %s" % e)
        return 1

    print("--  byte usciti dall'ACIA: %d" % len(b))
    dump(b)
    controllo(len(b) > 0, "qualcosa e' uscito dall'ACIA")
    if not b:
        return 1

    controllo(b[:len(MELODIA)] == MELODIA,
              "la sequenza e' uscita byte per byte come doveva")
    if b[:len(MELODIA)] != MELODIA:
        for i in range(min(len(b), len(MELODIA))):
            if b[i] != MELODIA[i]:
                print("--  primo byte diverso: posizione %d, atteso %02X, "
                      "arrivato %02X" % (i, MELODIA[i], b[i]))
                break

    # Ogni play_stop() manda un "panico": all notes off e reset dei
    # controller su tutti e 16 i canali. Il banco ne fa tre (dopo la prova
    # del MIDI in uscita, dopo quella in ingresso, e all'uscita), quindi
    # qui ci si aspetta un multiplo esatto di quel blocco e niente altro.
    resto = b[len(MELODIA):]
    interi = len(resto) // len(PANICO)
    print("--  blocchi di 'spegni tutto' dopo la sequenza: %d" % interi)
    controllo(interi >= 1 and len(resto) % len(PANICO) == 0,
              "dopo la sequenza ci sono solo blocchi interi di 'spegni tutto'")
    tutti = all(resto[i * len(PANICO):(i + 1) * len(PANICO)] == PANICO
                for i in range(interi))
    controllo(tutti, "ogni stop ha spento le note su tutti e 16 i canali")
    controllo(interi == attesi,
              "uno stop, un blocco: anche l'ultimo e' arrivato sul filo "
              "(%d su %d attesi)" % (interi, attesi))

    msg = messaggi(b[:len(MELODIA)])
    stati = sum(1 for x in b[:len(MELODIA)] if x >= 0x80)
    controllo(stati == 4,
              "running status: 4 status byte per 9 messaggi, non 9 (ne ho %d)"
              % stati)
    for st, d in msg:
        print("--  %-18s canale %2d  %s" %
              (NOMI.get(st & 0xF0, "?"), (st & 15) + 1,
               " ".join(str(x) for x in d)))

    print("")
    print("--  controlli %d" % n_tot)
    print("--  falliti %d" % n_bad)
    print("FINE decodifica %s" % ("con errori" if n_bad else "tutto a posto"))
    return 1 if n_bad else 0


if __name__ == "__main__":
    # quanti "spegni tutto" aspettarsi: uno per ogni play_stop() del banco
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else "build/emu/uscita.mid",
                  int(sys.argv[2]) if len(sys.argv) > 2 else 3))
