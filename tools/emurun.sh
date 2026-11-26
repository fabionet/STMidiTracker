#!/bin/sh
# Avvia un programma di MIDITRAK su un Atari emulato e raccoglie il
# risultato: schermate per gli scenari con l'interfaccia, righe di
# controllo e byte MIDI per quelli di collaudo.
#
#   tools/emurun.sh [scenario]
#
# Serve Hatari (l'emulatore) e una ROM EmuTOS da 512 KB. EmuTOS e' software
# libero; le ROM TOS originali sono coperte da copyright e qui non servono.
#
#   HATARI=/percorso/di/hatari          (default: cerca nel PATH e in ~/opt)
#   TOSROM=/percorso/etos512it.img      (default: cerca in ~/opt e in /tmp)
#
# Scenari con l'interfaccia - dist/MIDITRAK.PRG su ST, 512 KB, monitor
# monocromatico 640x400, cioe' la macchina piu' povera che esista:
#   avvio     avvia e fotografa la finestra delle tracce
#   eventi    passa alla vista eventi e torna indietro
#   memoria   apre il pannello che mostra la memoria
#   tutto     tutti i precedenti di fila
#
# Scenari del brano dimostrativo - dist/MIDITRAK.PRG con l'interfaccia,
# il suono registrato in un WAV e i byte MIDI in un file:
#   demo      su STE: carica la demo (tasto D), la suona, registra tutto
#   demost    lo stesso su uno ST da 512 KB, dove il suono lo fa lo YM
#   floppy    come demost, ma la macchina NON ha disco rigido: avvia dal
#             dischetto build/STMIDITRAK.ST, protetto in scrittura come un
#             originale dell'epoca. E' la prova del supporto che si spedisce.
#
# Scenari di collaudo - build/MTEST.PRG, il banco che gira sulla macchina
# (vedi tools/mtest.c). Stampano righe "OK"/"KO" sul terminale:
#   midi      su ST:     MIDI in uscita e in ingresso dall'ACIA, poi Timer B
#   ste       su STE:    gli stessi, piu' il DMA audio a 8 bit
#   falcon    su Falcon: gli stessi, per vedere se il DMA dello STE vale
#                        anche li' (il Falcon ha la matrice di commutazione
#                        in mezzo, che l'ST e l'STE non hanno)
#   ymwav     su ST:     registra in un WAV il suono che esce dallo YM
#   stewav    su STE:    registra in un WAV il suono che esce dal DMA
#   falcwav   su Falcon: lo stesso, sul Falcon
#
# Con PRG=build/MTDEBUG.PRG si usa la versione con le tracce sulla console
# (attenzione: scrivere sulla console fa scorrere lo schermo e sporca le
# schermate).
set -e

PRJ=$(cd "$(dirname "$0")/.." && pwd)
SCEN=${1:-avvio}
OUTDIR=${OUTDIR:-$PRJ/build/emu}

# ------------------------------------------------------------ dove sta Hatari
if [ -z "$HATARI" ]; then
    for c in "$(command -v hatari 2>/dev/null)" "$HOME/opt/hatari/usr/bin/hatari"; do
        [ -n "$c" ] && [ -x "$c" ] && HATARI=$c && break
    done
fi
if [ -z "$HATARI" ] || [ ! -x "$HATARI" ]; then
    echo "emurun: non trovo Hatari. Installalo (apt install hatari) oppure" >&2
    echo "        indica il binario con HATARI=/percorso/hatari" >&2
    exit 2
fi

# -------------------------------------------------------------- dove sta EmuTOS
if [ -z "$TOSROM" ]; then
    TOSROM=$(find "$HOME/opt" /tmp -maxdepth 8 -name 'etos512*.img' 2>/dev/null | head -1)
fi
if [ -z "$TOSROM" ] || [ ! -f "$TOSROM" ]; then
    echo "emurun: non trovo una ROM EmuTOS da 512 KB." >&2
    echo "        Scaricala da https://emutos.sourceforge.io (emutos-512k-*.zip)" >&2
    echo "        e indicala con TOSROM=/percorso/etos512xx.img" >&2
    exit 2
fi

# --------------------------------------------- che cosa si avvia, e su che cosa
MACH=st
MEMSIZE=0
MONITOR="--monitor mono --tos-res high"
CMD=
case "$SCEN" in
    avvio|eventi|memoria|tutto) PRG=${PRG:-$PRJ/dist/MIDITRAK.PRG} ;;
    demo)   PRG=${PRG:-$PRJ/dist/MIDITRAK.PRG}; MACH=ste ;;
    demost) PRG=${PRG:-$PRJ/dist/MIDITRAK.PRG} ;;
    floppy) PRG=${PRG:-$PRJ/dist/MIDITRAK.PRG}
            IMG=${IMG:-$PRJ/build/STMIDITRAK.ST}
            # il controller del floppy e' emulato a velocita' vera: 58 KB
            # dal dischetto non arrivano nello stesso tempo che da un disco
            BOOT=${BOOT:-40} ;;
    midi)   PRG=${PRG:-$PRJ/build/MTEST.PRG}; CMD=${MTCMD:-TUTTO} ;;
    ste)    PRG=${PRG:-$PRJ/build/MTEST.PRG}; CMD=${MTCMD:-TUTTO}; MACH=ste ;;
    ymwav)  PRG=${PRG:-$PRJ/build/MTEST.PRG}; CMD=${MTCMD:-DMA} ;;
    stewav) PRG=${PRG:-$PRJ/build/MTEST.PRG}; CMD=${MTCMD:-DMA};   MACH=ste ;;
    falcon|falcwav)
        PRG=${PRG:-$PRJ/build/MTEST.PRG}
        MACH=falcon
        MEMSIZE=4
        # Il Falcon non ha il monitor monocromatico dell'ST: va in VGA. Al
        # banco di prova non importa, non usa GEM; il DSP si spegne perche'
        # emularlo costa e qui non serve a niente.
        MONITOR="--monitor vga --dsp none"
        if [ "$SCEN" = falcon ]; then CMD=${MTCMD:-TUTTO}; else CMD=${MTCMD:-DMA}; fi
        ;;
    *) echo "emurun: scenario sconosciuto: $SCEN" >&2; exit 2 ;;
esac
[ -f "$PRG" ] || { echo "emurun: manca $PRG (compila con 'make atari' o 'make hwtest')." >&2; exit 2; }

WORK=$(mktemp -d)
HD=$WORK/hd
FIFO=$WORK/cmd
LOG=$OUTDIR/console-$SCEN.log
mkdir -p "$HD" "$OUTDIR"
rm -f "$LOG"
cp "$PRG" "$HD/$(basename "$PRG")"

# Che cosa trova attaccato la macchina. Negli scenari normali un disco rigido
# finto (GEMDOS), che e' comodo ma NON e' come si spedisce il programma; nello
# scenario del floppy soltanto il dischetto in A:, protetto in scrittura, e
# nient'altro: se TOS non riesce a leggere la mia FAT o a caricare il PRG da
# la', qui non parte niente e si vede subito.
if [ -n "$IMG" ]; then
    [ -f "$IMG" ] || { echo "emurun: manca $IMG (costruiscila con 'make floppy')." >&2
                       exit 2; }
    DRIVE="--disk-a $IMG --protect-floppy on --auto A:\\$(basename "$PRG")"
else
    DRIVE="--harddrive $HD --auto C:\\$(basename "$PRG")"
fi

# il banco di prova vuole un campione su disco e una parola che dice
# quale prova fare
if [ -n "$CMD" ]; then
    [ -f "$PRJ/build/TEST8.WAV" ] || python3 "$PRJ/tools/mkwav.py" "$PRJ/build/TEST8.WAV"
    cp "$PRJ/build/TEST8.WAV" "$HD/TEST8.WAV"
    printf '%s' "$CMD" > "$HD/MTEST.CMD"
fi

# Hatari scrive la console del TOS sul proprio stdout: senza stdbuf resta
# nel buffer di stdio e non si puo' aspettare una riga mentre gira.
BUF=
command -v stdbuf >/dev/null 2>&1 && BUF="stdbuf -oL -eL"

EXTRA="--sound off --fast-boot on --fast-forward on --frameskips 4"
MIDIIN=
case "$SCEN" in
    midi|ste|falcon)
        MIDIIN=$WORK/midiin
        mkfifo "$MIDIIN"
        exec 9<>"$MIDIIN"           # un lettore senza scrittore bloccherebbe
        # fast-forward spento: la prova del MIDI in ingresso ha bisogno che
        # il tempo dell'emulatore scorra come quello vero
        EXTRA="--sound off --fast-boot on --fast-forward off --frameskips 4"
        EXTRA="$EXTRA --midi-out $OUTDIR/uscita-$SCEN.mid --midi-in $MIDIIN"
        rm -f "$OUTDIR/uscita-$SCEN.mid"
        ;;
    demo|demost|floppy)
        # La demo si ascolta e si guarda: serve il suono registrato, i byte
        # MIDI che escono dalla presa, e il tempo dell'emulatore che scorre
        # come quello vero (con fast-forward il WAV uscirebbe accelerato).
        WAVOUT=$OUTDIR/suono-$SCEN.wav
        MIDOUT=$OUTDIR/uscita-$SCEN.mid
        rm -f "$WAVOUT" "$MIDOUT"
        {   echo "[Sound]"
            echo "bEnableSound = TRUE"
            echo "nPlaybackFreq = 44100"
            echo "szYMCaptureFileName = $WAVOUT"
        } > "$WORK/suono.cfg"
        # Senza un fifo anche in INGRESSO Hatari non trova /dev/snd/midiC1D0
        # e spegne tutto il MIDI, uscita compresa: il file resterebbe vuoto.
        MIDIIN=$WORK/midiin
        mkfifo "$MIDIIN"
        exec 9<>"$MIDIIN"
        EXTRA="--configfile $WORK/suono.cfg --sound 44100"
        EXTRA="$EXTRA --midi-out $MIDOUT --midi-in $MIDIIN"
        EXTRA="$EXTRA --fast-boot on --fast-forward off --frameskips 4"
        ;;
    ymwav|stewav|falcwav)
        WAVOUT=$OUTDIR/suono-$SCEN.wav
        rm -f "$WAVOUT"
        {   echo "[Sound]"
            echo "bEnableSound = TRUE"
            echo "nPlaybackFreq = 44100"
            echo "szYMCaptureFileName = $WAVOUT"
        } > "$WORK/suono.cfg"
        EXTRA="--configfile $WORK/suono.cfg --sound 44100"
        EXTRA="$EXTRA --fast-boot on --fast-forward off --frameskips 4"
        ;;
esac

echo "emulatore : $HATARI"
echo "ROM       : $TOSROM"
echo "macchina  : $MACH, $( [ "$MEMSIZE" = 0 ] && echo 512 KB || echo "$MEMSIZE MB" )"
echo "programma : $(basename "$PRG") ($(stat -c%s "$PRG") byte)"
[ -n "$IMG" ] && echo "dischetto : $(basename "$IMG") ($(stat -c%s "$IMG") byte, protetto in scrittura)"
echo "scenario  : $SCEN"
echo ""

T0=$(date +%s)
SDL_VIDEODRIVER=${SDL_VIDEODRIVER:-dummy} \
$BUF "$HATARI" \
    --tos "$TOSROM" --machine "$MACH" --memsize "$MEMSIZE" \
    $MONITOR \
    $DRIVE \
    --statusbar off --confirm-quit off --bios-intercept on --conout 2 \
    --screenshot-dir "$OUTDIR" --cmd-fifo "$FIFO" --log-level warn \
    $EXTRA > "$LOG" 2>&1 &
HPID=$!
# Il "|| true" sul kill non e' decorazione: con "set -e" un comando che
# fallisce DENTRO la trappola la interrompe li', e kill -9 su un processo
# gia' morto fallisce. Senza di esso il rm non veniva mai eseguito (le
# cartelle temporanee restavano in giro) e lo script usciva 1 anche con il
# collaudo tutto verde.
trap 'kill -9 $HPID 2>/dev/null || true; rm -rf "$WORK"' EXIT

n=0
while [ ! -p "$FIFO" ] && [ $n -lt 150 ]; do n=$((n + 1)); sleep 0.1; done
[ -p "$FIFO" ] || { echo "emurun: Hatari non ha creato il fifo dei comandi" >&2; exit 1; }

key()  { echo "hatari-event keypress $1" > "$FIFO"; sleep 0.7; }
shot() { sleep 0.8; echo "hatari-shortcut screenshot" > "$FIFO"; sleep 0.8; }

# aspetta una riga sulla console del TOS: $1 regexp, $2 secondi al massimo
attendi() {
    i=0
    while [ $i -lt $(($2 * 5)) ]; do
        grep -q "$1" "$LOG" 2>/dev/null && return 0
        kill -0 $HPID 2>/dev/null || return 1
        i=$((i + 1)); sleep 0.2
    done
    return 1
}

# uscita pulita: Hatari deve chiudere i file che sta scrivendo
chiudi() {
    echo "hatari-shortcut quit" > "$FIFO" 2>/dev/null || true
    i=0
    while kill -0 $HPID 2>/dev/null && [ $i -lt 75 ]; do i=$((i + 1)); sleep 0.2; done
    kill -9 $HPID 2>/dev/null || true
    wait $HPID 2>/dev/null || true
}

TMAX=${TMAX:-180}

# Se il banco non arriva in fondo non si sa dove sia rimasto: si chiedono i
# registri alla CPU emulata, che finiscono sul registro della console.
non_finito() {
    echo "emurun: il banco non ha finito entro $TMAX s; chiedo i registri" >&2
    i=0
    while [ $i -lt 5 ]; do
        echo "hatari-debug r" > "$FIFO" 2>/dev/null || true
        sleep 1
        i=$((i + 1))
    done
    RC=1
}

RC=0
case "$SCEN" in
    avvio)   sleep 9; shot ;;
    eventi)  sleep 9; key 15; shot; key 15; shot ;;
    memoria) sleep 9; key 68; shot; key 28 ;;
    tutto)   sleep 9; shot; key 15; shot; key 15; shot; key 68; shot; key 28 ;;

    demo|demost|floppy)
        # Niente marcatori sulla console: la versione con l'interfaccia non
        # stampa niente. Si aspetta a tempo, che con fast-forward spento e'
        # tempo vero, e si controlla dopo sulle schermate e sul WAV.
        sleep ${BOOT:-26}
        shot                                  # il programma appena avviato
        key 32                                # D = brano dimostrativo
        sleep 6                               # calcola i campioni e ridisegna
        shot                                  # con l'avviso ancora aperto
        key 28                                # Invio: via l'avviso
        sleep 2
        key 28                                # e se era gia' via, questo e'
        sleep 2                               # solo un "torna a battuta 1"
        shot                                  # le quattro tracce caricate
        echo "hatari-shortcut recsound" > "$FIFO"
        sleep 1
        key 57                                # barra spaziatrice: suona
        sleep ${SUONA:-20}
        shot                                  # mentre suona
        key 57                                # stop
        sleep 2
        echo "hatari-shortcut recsound" > "$FIFO"   # chiude il WAV
        sleep 1
        ;;

    midi|ste|falcon)
        if attendi "PRONTO midi-in" "$TMAX"; then
            python3 "$PRJ/tools/midifeed.py" "$MIDIIN"
        elif [ "$CMD" = TUTTO ] || [ "$CMD" = IN ]; then
            echo "emurun: non e' arrivato alla prova del MIDI in ingresso" >&2
            RC=1
        fi
        attendi "^FINE" "$TMAX" || non_finito
        ;;

    ymwav|stewav|falcwav)
        # il banco avverte prima di suonare: si registra da quel momento
        attendi "PRONTO suono" "$TMAX" || non_finito
        echo "hatari-shortcut recsound" > "$FIFO"
        sleep 2
        if [ ! -s "$WAVOUT" ]; then          # il primo colpo non ha preso
            echo "hatari-shortcut recsound" > "$FIFO"
            sleep 1
        fi
        attendi "^FINE" "$TMAX" || non_finito
        sleep 1
        echo "hatari-shortcut recsound" > "$FIFO"      # chiude il WAV
        sleep 1
        ;;
esac

chiudi
T1=$(date +%s)
echo ""
echo "durata vera della sessione: $((T1 - T0)) secondi"

echo "--- quello che ha detto la macchina ---"
sed -e 's/\r$//' "$LOG" | grep -vE '^WARN : Bus Error reading at address \$|^WARN : No GEMDOS dir|^INFO|^$' || true

case "$SCEN" in
    midi|ste|falcon)
        # la sequenza nota la manda solo la prova 1: senza quella non c'e'
        # niente da confrontare
        if [ "$CMD" = TUTTO ] || [ "$CMD" = OUT ]; then
            echo ""
            echo "--- i byte usciti dall'ACIA ---"
            # un "spegni tutto" per ogni play_stop(): la prova 1, la prova 2
            # se c'e' stata, e quello dell'uscita
            if [ "$CMD" = TUTTO ]; then STOP=3; else STOP=2; fi
            python3 "$PRJ/tools/mididec.py" "$OUTDIR/uscita-$SCEN.mid" $STOP || RC=1
        fi
        ;;
    demo|demost|floppy)
        echo ""
        echo "--- il suono registrato ---"
        python3 "$PRJ/tools/wavstat.py" "$WAVOUT" 0 "${COLPI:-40}" || RC=1
        echo ""
        echo "--- i byte usciti dalla presa MIDI ---"
        python3 "$PRJ/tools/midisum.py" "$MIDOUT" "${NOTE:-90}" || RC=1
        echo ""
        echo "--- schermate ---"
        ls -1 "$OUTDIR"/*.png 2>/dev/null || echo "(nessuna schermata)"
        ;;
    ymwav|stewav|falcwav)
        echo ""
        echo "--- il suono registrato ---"
        python3 "$PRJ/tools/wavstat.py" "$WAVOUT" || RC=1
        ;;
    *)
        echo ""
        echo "--- schermate ---"
        ls -1 "$OUTDIR"/*.png 2>/dev/null || echo "(nessuna schermata)"
        ;;
esac

# un KO sulla console della macchina e' un fallimento anche per lo script
if grep -q '^KO ' "$LOG" 2>/dev/null; then RC=1; fi
echo ""
echo "esito dello scenario $SCEN: $RC"
exit $RC
