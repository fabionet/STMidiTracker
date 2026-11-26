#!/usr/bin/env python3
"""Versa i byte MIDI che escono dall'Atari emulato dentro un sintetizzatore
del PC, passando dal sequencer di ALSA.

    tools/midibridge.py <fifo> [cliente:porta | nome]

Hatari, su Linux, sa mandare il MIDI soltanto dentro un FILE: l'opzione
--midi-out vuole un nome di file, e i byte li scrive crudi, uno dopo
l'altro, senza tempi. Se quel file e' un fifo, dall'altra parte c'e'
qualcuno che li legge nel momento in cui escono, ed e' questo programma.

I sintetizzatori del PC (TiMidity, FluidSynth, un plugin ospitato) non
leggono byte crudi: si aspettano gli eventi del sequencer di ALSA. La
strada che tutti consigliano e' caricare il modulo snd-virmidi, che crea un
dispositivo /dev/snd/midiCxDy su cui Hatari puo' scrivere. Funziona, ma
vuole i permessi di amministratore, e per sentire una canzone non e' il
caso di chiederli. Qui si fa lo stesso lavoro in spazio utente: si apre una
porta del sequencer come farebbe qualunque programma musicale, si usa il
convertitore che sta dentro libasound per trasformare i byte in eventi, e
si consegna.

Il convertitore (snd_midi_event_*) e' la parte che conviene NON riscrivere:
sa gia' che 0x90 0x3C 0x64 sono tre byte di un messaggio solo, conosce il
running status (il secondo 0x3C 0x00 senza lo 0x90 davanti) e non si perde
quando arriva un byte di sistema in mezzo. Sono esattamente i casi in cui
un parser fatto in casa sbaglia.
"""
import ctypes
import os
import sys

# --------------------------------------------------- costanti di libasound
SND_SEQ_OPEN_OUTPUT   = 1
SND_SEQ_PORT_CAP_READ = 1 << 0
SND_SEQ_PORT_CAP_SUBS_READ = 1 << 5
SND_SEQ_PORT_TYPE_MIDI_GENERIC = 1 << 1
SND_SEQ_PORT_TYPE_APPLICATION  = 1 << 20
SND_SEQ_QUEUE_DIRECT  = 253        # consegna subito, senza coda e senza tempi
SND_SEQ_ADDRESS_SUBSCRIBERS = 254  # "a chiunque si sia collegato a me"
SND_SEQ_ADDRESS_UNKNOWN     = 253

# La struttura snd_seq_event_t sta in 28 byte e non cambia da vent'anni:
#   0 tipo | 1 flag | 2 etichetta | 3 coda | 4..11 tempo
#   12..13 mittente (cliente, porta) | 14..15 destinatario | 16..27 dati
# Qui si toccano solo coda e destinatario: il resto lo riempie il
# convertitore, ed e' meglio non metterci le mani.
EV_QUEUE, EV_DEST = 3, 14


def apri(nome_cliente):
    lib = ctypes.CDLL('libasound.so.2')
    h = ctypes.c_void_p()
    r = lib.snd_seq_open(ctypes.byref(h), b'default', SND_SEQ_OPEN_OUTPUT, 0)
    if r < 0:
        raise SystemExit('midibridge: non riesco ad aprire il sequencer ALSA'
                         ' (errore %d)' % r)
    lib.snd_seq_set_client_name(h, nome_cliente.encode())
    porta = lib.snd_seq_create_simple_port(
        h, b'dall Atari',
        SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ,
        SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION)
    if porta < 0:
        raise SystemExit('midibridge: non riesco a creare la porta')
    return lib, h, lib.snd_seq_client_id(h), porta


def trova(lib, h, cercato):
    """Da 'TiMidity' o da '129:0' ricava (cliente, porta). Il nome si cerca
    scorrendo i clienti del sequencer, come fa aconnect."""
    if ':' in cercato and cercato.split(':')[0].isdigit():
        c, p = cercato.split(':')
        return int(c), int(p)

    cinfo = ctypes.create_string_buffer(2048)   # abbondante di proposito
    pinfo = ctypes.create_string_buffer(2048)
    lib.snd_seq_client_info_set_client(cinfo, -1)
    while lib.snd_seq_query_next_client(h, cinfo) >= 0:
        cid = lib.snd_seq_client_info_get_client(cinfo)
        nome = ctypes.c_char_p(lib.snd_seq_client_info_get_name(cinfo)).value
        nome = (nome or b'').decode('utf-8', 'replace')
        if cercato.lower() not in nome.lower():
            continue
        lib.snd_seq_port_info_set_client(pinfo, cid)
        lib.snd_seq_port_info_set_port(pinfo, -1)
        while lib.snd_seq_query_next_port(h, pinfo) >= 0:
            if lib.snd_seq_port_info_get_capability(pinfo) & (1 << 1):   # WRITE
                return cid, lib.snd_seq_port_info_get_port(pinfo)
    raise SystemExit('midibridge: non trovo un sintetizzatore che si chiami'
                     ' "%s". Prova con aconnect -o -l.' % cercato)


def main(argv):
    if len(argv) < 2:
        raise SystemExit(__doc__)
    percorso = argv[1]
    bersaglio = argv[2] if len(argv) > 2 else 'TiMidity'

    lib, h, mio_cliente, mia_porta = apri('MIDITRAK (Atari emulato)')
    lib.snd_seq_client_info_get_name.restype = ctypes.c_void_p
    dc, dp = trova(lib, h, bersaglio)
    if lib.snd_seq_connect_to(h, mia_porta, dc, dp) < 0:
        raise SystemExit('midibridge: non riesco a collegarmi a %d:%d' % (dc, dp))

    coder = ctypes.c_void_p()
    if lib.snd_midi_event_new(ctypes.c_size_t(256), ctypes.byref(coder)) < 0:
        raise SystemExit('midibridge: non riesco a creare il convertitore')
    lib.snd_midi_event_no_status(coder, 0)      # il running status va capito,
                                                # non rifiutato
    ev = ctypes.create_string_buffer(64)

    print('midibridge: %d:%d -> %d:%d, leggo da %s'
          % (mio_cliente, mia_porta, dc, dp, percorso), flush=True)

    # Il fifo si apre in lettura e scrittura insieme: aperto in sola lettura,
    # la open resterebbe ferma finche' qualcuno non scrive, e alla chiusura di
    # Hatari arriverebbe subito la fine del file. Cosi' invece il ponte resta
    # in piedi anche fra un avvio e l'altro dell'emulatore.
    fd = os.open(percorso, os.O_RDWR)
    n = 0
    try:
        while True:
            dati = os.read(fd, 256)
            if not dati:
                continue
            for b in dati:
                if lib.snd_midi_event_encode_byte(coder, b, ev) <= 0:
                    continue                    # messaggio non ancora finito
                ev[EV_QUEUE] = bytes([SND_SEQ_QUEUE_DIRECT])
                ev[EV_DEST] = bytes([SND_SEQ_ADDRESS_SUBSCRIBERS])
                ev[EV_DEST + 1] = bytes([SND_SEQ_ADDRESS_UNKNOWN])
                lib.snd_seq_event_output_direct(h, ev)
                n += 1
            lib.snd_seq_drain_output(h)
    except KeyboardInterrupt:
        print('\nmidibridge: %d messaggi consegnati' % n)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
