#!/usr/bin/env python3
"""Guarda dentro il WAV che l'emulatore ha registrato dall'uscita audio.

Non serve a sentire se "suona bene": serve a dire se e' uscito suono e
quanto dura la parte sonora. Il resto della registrazione e' l'avvio di
EmuTOS, che e' silenzio.
"""
import array
import math
import sys
import wave

FINESTRA = 0.020          # secondi per ogni misura di energia

n_tot = 0
n_bad = 0


def controllo(cond, testo):
    global n_tot, n_bad
    n_tot += 1
    if not cond:
        n_bad += 1
    print(("OK  " if cond else "KO  ") + testo)


def main(path):
    try:
        w = wave.open(path, "rb")
    except Exception as e:
        controllo(False, "il WAV registrato non c'e' o non si legge: %s" % e)
        return 1

    nch, sw, rate, n = (w.getnchannels(), w.getsampwidth(),
                        w.getframerate(), w.getnframes())
    print("--  %s: %d canali, %d bit, %d Hz, %d campioni (%.1f s)"
          % (path, nch, sw * 8, rate, n, n / float(rate) if rate else 0))
    dati = w.readframes(n)
    w.close()
    controllo(n > 0, "la registrazione contiene campioni")
    if not n:
        return 1

    if sw == 2:
        a = array.array("h")
        a.frombytes(dati[:len(dati) // 2 * 2])
        scala = 32768.0
    elif sw == 1:
        a = array.array("b", bytes((x - 128) & 0xFF for x in dati))
        scala = 128.0
    else:
        controllo(False, "larghezza di campione non gestita: %d byte" % sw)
        return 1

    mono = a[::nch] if nch > 1 else a
    passo = max(1, int(rate * FINESTRA))
    energie = []
    for i in range(0, len(mono) - passo, passo):
        s = 0
        for v in mono[i:i + passo]:
            s += v * v
        energie.append((s / float(passo)) ** 0.5 / scala)
    if not energie:
        controllo(False, "registrazione troppo corta per misurarla")
        return 1

    picco = max(energie)
    quando = energie.index(picco) * FINESTRA
    soglia = max(picco / 8.0, 0.002)
    sopra = [i for i, e in enumerate(energie) if e >= soglia]
    durata = (sopra[-1] - sopra[0] + 1) * FINESTRA if sopra else 0.0

    # La frequenza, cercando la riga piu' forte dello spettro su una
    # finestra corta presa sul picco (Goertzel su una griglia logaritmica).
    # Non per autocorrelazione: su questi segnali si aggancia volentieri
    # alla subarmonica e legge meta' della nota - provato, diceva 110 Hz su
    # un suono che allo spettro e' 220,9. E nemmeno contando i passaggi per
    # lo zero: l'uscita dello YM e' a cinque bit, piena di armoniche.
    # Serve a dire se quello che si sente e' la NOTA giusta, non solo se
    # c'e' del suono: un mixer sbagliato - indici, passo, tabella dei
    # volumi - si vede subito qui.
    centro = int(quando * rate)
    win = [float(v) for v in mono[centro:centro + int(0.050 * rate)]]
    hz = 0.0
    if len(win) > 64:
        media = sum(win) / len(win)
        win = [v - media for v in win]
        meglio = 0.0
        f = 60.0
        while f < 1400.0:
            k = 2.0 * math.pi * f / rate
            re = im = 0.0
            for i, v in enumerate(win):
                re += v * math.cos(k * i)
                im += v * math.sin(k * i)
            forza = re * re + im * im
            if forza > meglio:
                meglio, hz = forza, f
            f *= 1.015
    print("--  riga piu' forte dello spettro: %.0f Hz" % hz)

    print("--  energia di picco %.4f (0 = silenzio, 1 = fondo scala)" % picco)
    print("--  il picco sta a %.2f s dall'inizio della registrazione" % quando)
    print("--  la parte sonora dura %.2f s" % durata)
    controllo(picco > 0.01, "dall'uscita audio e' uscito suono, non silenzio")
    controllo(durata >= 0.10, "la parte sonora dura almeno un decimo di secondo")
    atteso = float(sys.argv[2]) if len(sys.argv) > 2 else 220.0
    if atteso > 0:
        controllo(abs(hz - atteso) < atteso * 0.15,
                  "la nota e' quella giusta: %.0f Hz contro %.0f attesi"
                  % (hz, atteso))
    else:
        print("--  nessuna nota attesa: non e' un suono tenuto")

    # Il brano dimostrativo non ha UNA nota: ha dei colpi. Si contano i
    # fronti di salita dell'inviluppo di energia, che e' il modo piu'
    # grossolano e piu' robusto di dire "qui e' entrato un colpo": serve a
    # vedere se dalla macchina e' uscito un ritmo o una poltiglia.
    colpi_min = int(sys.argv[3]) if len(sys.argv) > 3 else 0
    if colpi_min:
        colpi = 0
        prec = 0.0
        for e in energie:
            if e > picco * 0.15 and e > prec * 1.6:
                colpi += 1
            prec = e
        print("--  colpi riconosciuti nell'inviluppo: %d" % colpi)
        controllo(colpi >= colpi_min,
                  "almeno %d colpi distinti (trovati %d)" % (colpi_min, colpi))

    print("")
    print("--  controlli %d" % n_tot)
    print("--  falliti %d" % n_bad)
    print("FINE analisi del suono %s" % ("con errori" if n_bad else "tutto a posto"))
    return 1 if n_bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else "build/emu/suono.wav"))
