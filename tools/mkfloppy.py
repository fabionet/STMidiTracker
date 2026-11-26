#!/usr/bin/env python3
"""Costruisce l'immagine di un floppy Atari da 720 KB con i file indicati.

    tools/mkfloppy.py immagine.st [--etichetta NOME] [--msa file.msa] file...

Esce un'immagine GREZZA: 737280 byte, i settori uno dopo l'altro, nessuna
intestazione. E' il formato ".ST" che leggono Hatari, Steem, SainT e
Aranym, ed e' anche l'unico che si possa riversare su un dischetto vero
senza conversioni:

    dd if=immagine.st of=/dev/sdX bs=512 conv=fsync

(ADF, che qualcuno chiama "il formato dei floppy", e' dell'Amiga: 901120
byte e file system AmigaDOS. Su un Atari non si monta e non si avvia.)

La geometria e' quella del doppia-faccia/80-tracce che TOS formatta da se'
dal 1985: 9 settori per traccia, 2 facce, 80 tracce, FAT12 con cluster da
due settori. Non e' una scelta estetica: un ST con un drive solo legge
QUESTA, e un lettore da 1,44 MB del PC la scrive su un dischetto DD senza
accorgersi che non e' roba sua.

Perche' scritta a mano invece di chiamare mformat: il settore di avvio
dell'Atari non e' quello del DOS. Nei primi 30 byte le due tabelle
coincidono (la BPB del DOS 2.0), ma i byte 8..10 sono il NUMERO DI SERIE
che TOS legge per accorgersi che hai cambiato dischetto, e i due byte
finali sono una somma di controllo: se la somma di tutte le 256 parole del
settore fa esattamente 0x1234, TOS considera il settore ESEGUIBILE e ci
salta dentro all'avvio. Qui non c'e' codice di avvio, quindi quel valore
va evitato di proposito; mformat non sa niente di tutto questo.
"""
import os
import struct
import sys
import time

SEC    = 512          # byte per settore
SPT    = 9            # settori per traccia
HEADS  = 2            # facce
TRACKS = 80           # tracce
SPC    = 2            # settori per cluster
NFAT   = 2            # quante copie della FAT
SPF    = 3            # settori per ciascuna FAT
ROOTE  = 112          # voci nella cartella radice
RESV   = 1            # settori riservati (il solo settore di avvio)
MEDIA  = 0xF9         # "doppia faccia, 9 settori": quello che scrive TOS

TOT    = SPT * HEADS * TRACKS          # 1440 settori
ROOTS  = ROOTE * 32 // SEC             # 7 settori di radice
DATA0  = RESV + NFAT * SPF + ROOTS     # primo settore dei dati: il 14
NCLUS  = (TOT - DATA0) // SPC          # 713 cluster utili


def p16(b, off, v):
    """Due byte col byte meno pesante per primo, come vuole la BPB."""
    b[off] = v & 0xFF
    b[off + 1] = (v >> 8) & 0xFF


def somma_atari(b):
    """La somma che TOS fa sul settore di avvio: 256 parole da 16 bit,
    byte piu' pesante per primo (il 68000 non ne conosce altri)."""
    return sum(struct.unpack('>256H', bytes(b))) & 0xFFFF


def settore_avvio(serie):
    b = bytearray(SEC)
    b[0:2] = b'\x00\x00'            # nessuna BRA.S: non e' un disco di avvio
    b[2:8] = b'MIDITR'              # il campo OEM dell'Atari e' di 6 byte
    b[8]  = serie & 0xFF
    b[9]  = (serie >> 8) & 0xFF
    b[10] = (serie >> 16) & 0xFF
    p16(b, 0x0B, SEC)
    b[0x0D] = SPC
    p16(b, 0x0E, RESV)
    b[0x10] = NFAT
    p16(b, 0x11, ROOTE)
    p16(b, 0x13, TOT)
    b[0x15] = MEDIA
    p16(b, 0x16, SPF)
    p16(b, 0x18, SPT)
    p16(b, 0x1A, HEADS)
    p16(b, 0x1C, 0)                 # settori nascosti: nessuno
    return b


def nome_83(nome):
    """Spezza un nome in 8+3 come la FAT lo vuole: maiuscolo, riempito di
    spazi. Chi chiama ha gia' passato nomi buoni; qui si tronca e basta."""
    base, est = (nome.rsplit('.', 1) + [''])[:2] if '.' in nome else (nome, '')
    base = base.upper()[:8].ljust(8)
    est = est.upper()[:3].ljust(3)
    for c in base + est:
        if c not in ' ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-!$%&()@^~{}#':
            raise SystemExit('mkfloppy: "%s" non e\' un nome 8.3 valido' % nome)
    return (base + est).encode('ascii')


def data_fat(t):
    """Data e ora nel formato della FAT. Il 1980 e' lo zero del calendario
    della FAT, quindi un file del 1985 ci sta e uno del 1979 no."""
    tm = time.localtime(t)
    data = ((tm.tm_year - 1980) << 9) | (tm.tm_mon << 5) | tm.tm_mday
    ora = (tm.tm_hour << 11) | (tm.tm_min << 5) | (tm.tm_sec // 2)
    return data & 0xFFFF, ora & 0xFFFF


def voce(nome83, attr, cluster, dim, t):
    d = bytearray(32)
    d[0:11] = nome83
    d[11] = attr
    data, ora = data_fat(t)
    p16(d, 22, ora)
    p16(d, 24, data)
    p16(d, 26, cluster)
    d[28] = dim & 0xFF
    d[29] = (dim >> 8) & 0xFF
    d[30] = (dim >> 16) & 0xFF
    d[31] = (dim >> 24) & 0xFF
    return d


def impacca_fat(nxt):
    """FAT12: tre byte ogni due voci. La prima voce occupa i 12 bit bassi,
    la seconda i 12 alti, e il byte in mezzo e' diviso a meta'."""
    out = bytearray()
    i = 0
    while i < len(nxt):
        a = nxt[i] & 0xFFF
        b = nxt[i + 1] & 0xFFF if i + 1 < len(nxt) else 0
        out.append(a & 0xFF)
        out.append(((a >> 8) & 0x0F) | ((b & 0x0F) << 4))
        out.append((b >> 4) & 0xFF)
        i += 2
    if len(out) > SPF * SEC:
        raise SystemExit('mkfloppy: la FAT non ci sta in %d settori' % SPF)
    return bytes(out) + b'\x00' * (SPF * SEC - len(out))


def costruisci(files, etichetta, t):
    img = bytearray(TOT * SEC)
    nxt = [0] * (NCLUS + 2)
    nxt[0] = 0xF00 | MEDIA          # la prima voce ripete il tipo di disco
    nxt[1] = 0xFFF
    radice = bytearray()

    if etichetta:
        radice += voce(nome_83(etichetta), 0x08, 0, 0, t)

    prossimo = 2
    for percorso in files:
        dati = open(percorso, 'rb').read()
        n = (len(dati) + SPC * SEC - 1) // (SPC * SEC)
        if prossimo + n > NCLUS + 2:
            raise SystemExit('mkfloppy: il disco e\' pieno: %s non ci sta'
                             % percorso)
        primo = prossimo if n else 0
        for k in range(n):
            c = prossimo + k
            nxt[c] = 0xFFF if k == n - 1 else c + 1
            inizio = (DATA0 + (c - 2) * SPC) * SEC
            pezzo = dati[k * SPC * SEC:(k + 1) * SPC * SEC]
            img[inizio:inizio + len(pezzo)] = pezzo
        prossimo += n
        radice += voce(nome_83(os.path.basename(percorso)), 0x00,
                       primo, len(dati), int(os.path.getmtime(percorso)))

    if len(radice) > ROOTE * 32:
        raise SystemExit('mkfloppy: piu\' di %d voci nella radice' % ROOTE)

    # il settore di avvio per ultimo, perche' il numero di serie va scelto
    # in modo che la somma di controllo NON faccia 0x1234
    serie = int(t) & 0xFFFFFF
    while True:
        boot = settore_avvio(serie)
        if somma_atari(boot) != 0x1234:
            break
        serie = (serie + 1) & 0xFFFFFF

    img[0:SEC] = boot
    fat = impacca_fat(nxt)
    for i in range(NFAT):
        off = (RESV + i * SPF) * SEC
        img[off:off + len(fat)] = fat
    off = (RESV + NFAT * SPF) * SEC
    img[off:off + len(radice)] = radice

    liberi = (NCLUS - (prossimo - 2)) * SPC * SEC
    return img, liberi, serie


# ----------------------------------------------------------------- MSA
# Il formato di Magic Shadow Archiver: una traccia per volta, con una
# compressione a ripetizioni che sui settori vuoti guadagna molto. Lo
# leggono gli emulatori piu' vecchi che non vogliono l'immagine grezza.

def rle(dati):
    out = bytearray()
    i = 0
    while i < len(dati):
        v = dati[i]
        n = 1
        while i + n < len(dati) and dati[i + n] == v and n < 0xFFFF:
            n += 1
        # conviene solo da 4 byte in su; un 0xE5 solitario va comunque
        # protetto, perche' nel flusso quel byte annuncia una ripetizione
        if n >= 4 or v == 0xE5:
            out += bytes([0xE5, v]) + struct.pack('>H', n)
        else:
            out += bytes([v]) * n
        i += n
    return bytes(out)


def msa(img):
    out = bytearray(struct.pack('>HHHHH', 0x0E0F, SPT, HEADS - 1,
                                0, TRACKS - 1))
    for tr in range(TRACKS):
        for faccia in range(HEADS):
            inizio = (tr * HEADS + faccia) * SPT * SEC
            dati = bytes(img[inizio:inizio + SPT * SEC])
            c = rle(dati)
            if len(c) >= len(dati):
                c = dati                 # incomprimibile: si scrive cosi'
            out += struct.pack('>H', len(c)) + c
    return bytes(out)


def rileggi_msa(dati):
    """Rifa' il cammino all'indietro: dal .MSA all'immagine grezza. Serve a
    controllare il proprio lavoro. Un .MSA sbagliato non si vede guardando il
    file, si vede quando l'emulatore non parte, cioe' quando il dischetto e'
    gia' in mano a qualcun altro."""
    idv, spt, ultima_faccia, prima, ultima = struct.unpack('>HHHHH', dati[:10])
    if idv != 0x0E0F:
        raise SystemExit('mkfloppy: il .MSA riletto non ha la firma giusta')
    out = bytearray()
    i = 10
    for _ in range((ultima - prima + 1) * (ultima_faccia + 1)):
        n = struct.unpack('>H', dati[i:i + 2])[0]
        i += 2
        pezzo = dati[i:i + n]
        i += n
        if n == spt * SEC:
            out += pezzo                      # traccia non compressa
            continue
        j = 0
        while j < len(pezzo):
            if pezzo[j] == 0xE5:
                v = pezzo[j + 1]
                q = struct.unpack('>H', pezzo[j + 2:j + 4])[0]
                out += bytes([v]) * q
                j += 4
            else:
                out.append(pezzo[j])
                j += 1
    return bytes(out)


def main(argv):
    uscita = None
    fuori_msa = None
    etichetta = None
    files = []
    i = 1
    while i < len(argv):
        a = argv[i]
        if a == '--etichetta':
            i += 1; etichetta = argv[i]
        elif a == '--msa':
            i += 1; fuori_msa = argv[i]
        elif uscita is None:
            uscita = a
        else:
            files.append(a)
        i += 1
    if not uscita or not files:
        raise SystemExit(__doc__)

    t = max(int(os.path.getmtime(f)) for f in files)
    img, liberi, serie = costruisci(files, etichetta, t)
    open(uscita, 'wb').write(img)
    print('%s: %d byte (%d tracce x %d facce x %d settori)'
          % (uscita, len(img), TRACKS, HEADS, SPT))
    print('  etichetta %s, numero di serie %06X, %d byte liberi'
          % (etichetta or '(nessuna)', serie, liberi))
    for f in files:
        print('  %-12s %7d byte' % (os.path.basename(f).upper(),
                                    os.path.getsize(f)))
    if fuori_msa:
        m = msa(img)
        if rileggi_msa(m) != bytes(img):
            raise SystemExit('mkfloppy: il .MSA non si rilegge uguale')
        open(fuori_msa, 'wb').write(m)
        print('%s: %d byte (%d%% dell\'immagine grezza, riletto uguale)'
              % (fuori_msa, len(m), 100 * len(m) // len(img)))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
