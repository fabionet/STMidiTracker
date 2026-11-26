#!/usr/bin/env python3
"""Riassume i byte MIDI usciti dalla presa dell'Atari emulato.

Non e' un decodificatore di Standard MIDI File: quello che Hatari scrive
con --midi-out e' il flusso grezzo di byte, cosi' come sono passati sul
filo, running status compreso. Qui si conta che cosa e' passato e - la
cosa che conta davvero - se ogni nota accesa e' stata anche spenta: una
nota accesa e mai spenta, su uno strumento vero, suona per sempre.

    tools/midisum.py file.mid [note_minime]
"""
import sys

n_tot = 0
n_bad = 0


def controllo(cond, testo):
    global n_tot, n_bad
    n_tot += 1
    if not cond:
        n_bad += 1
    print(("OK  " if cond else "KO  ") + testo)


def main(path, minime):
    try:
        with open(path, "rb") as f:
            dati = f.read()
    except Exception as e:
        controllo(False, "il file dei byte MIDI non c'e': %s" % e)
        return 1

    print("--  %s: %d byte sul filo" % (path, len(dati)))
    controllo(len(dati) > 0, "dalla presa MIDI sono usciti byte")
    if not dati:
        return 1

    acc = {}          # (canale, nota) -> quante volte e' accesa
    note_on = {}      # canale -> quante note accese
    prog = []
    nctrl = 0
    appese_max = 0
    st = 0
    i = 0
    while i < len(dati):
        b = dati[i]
        if b >= 0xF8:                      # tempo reale: un byte e basta
            i += 1
            continue
        if b == 0xF0:                      # sysex: fino a F7
            while i < len(dati) and dati[i] != 0xF7:
                i += 1
            i += 1
            continue
        if b >= 0x80:
            st = b
            i += 1
        if not st:
            i += 1
            continue
        alto, ch = st & 0xF0, st & 0x0F
        nd = 1 if alto in (0xC0, 0xD0) else 2
        if i + nd > len(dati):
            break
        d1 = dati[i]
        d2 = dati[i + 1] if nd == 2 else 0
        i += nd
        if alto == 0x90 and d2:
            acc[(ch, d1)] = acc.get((ch, d1), 0) + 1
            note_on[ch] = note_on.get(ch, 0) + 1
            appese_max = max(appese_max, sum(acc.values()))
        elif alto == 0x80 or (alto == 0x90 and not d2):
            if acc.get((ch, d1)):
                acc[(ch, d1)] -= 1
        elif alto == 0xC0:
            prog.append((ch, d1))
        elif alto == 0xB0:
            nctrl += 1

    tot = sum(note_on.values())
    appese = sum(acc.values())
    for ch in sorted(note_on):
        print("--  canale %d: %d note" % (ch + 1, note_on[ch]))
    print("--  program change: %s" % (", ".join("canale %d -> %d" % (c + 1, p)
                                                for c, p in prog) or "nessuno"))
    print("--  messaggi di controllo: %d" % nctrl)
    print("--  note accese insieme, al massimo: %d" % appese_max)
    print("--  note accese e mai spente: %d" % appese)

    controllo(tot >= minime,
              "almeno %d note uscite dalla presa (uscite %d)" % (minime, tot))
    controllo(appese == 0, "ogni nota accesa e' stata spenta")
    controllo(nctrl > 0, "sono passati i messaggi di spegnimento generale")

    print("")
    print("--  controlli %d" % n_tot)
    print("--  falliti %d" % n_bad)
    print("FINE analisi del MIDI %s" % ("con errori" if n_bad else "tutto a posto"))
    return 1 if n_bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else "build/emu/uscita.mid",
                  int(sys.argv[2]) if len(sys.argv) > 2 else 1))
