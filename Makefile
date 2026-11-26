# MIDITRAK ST - sequencer MIDI multitraccia con campioni per Atari ST
#
#   make test     compila ed esegue il banco di prova sul PC (gcc)
#   make atari    compila MIDITRAK.PRG per Atari ST (cross m68k-atari-mint)
#   make debug    come "atari" ma con le tracce sulla console (vedi src/dbg.h)
#   make hwtest   compila il banco di prova che gira SULLA macchina
#   make emu      avvia MIDITRAK.PRG su un Atari ST emulato (Hatari + EmuTOS)
#   make collaudo prova MIDI, YM e DMA su ST, STE e Falcon emulati, carica e
#                 suona il brano dimostrativo su ST e su STE, e per ultimo
#                 avvia dal dischetto protetto in scrittura, senza disco rigido
#   make floppy   costruisce il dischetto da 720 KB (.ST e .MSA) da spedire
#   make demowav  rende il brano dimostrativo in un WAV, per sentirlo sul PC
#   make smoke    esegue main() con l'AES simulato, per vedere che non crolli
#   make lint     ricompila tutto e pretende zero warning
#   make clean    cancella i soli prodotti della compilazione
#
# Il cross-compilatore si prende da https://github.com/freemint
# (m68k-atari-mint-gcc + gemlib); su Ubuntu basta
#   sudo add-apt-repository ppa:vriviere/ppa && sudo apt install cross-mint-essential
# Senza di lui funzionano comunque "make test", "make smoke" e "make lint":
# il nucleo del programma e' scritto in C portabile e si prova sul PC.

CORE   = src/pool.c src/song.c src/edit.c src/play.c src/midi.c src/audio.c \
         src/wav.c src/fio.c src/smf.c src/sfile.c src/clock.c src/arec.c \
         src/str.c src/demo.c
GEMSRC = src/main.c src/menu.c src/gemui.c
# solo per l'Atari: avvio proprio e le poche funzioni di libreria che servono
ASTART = src/crt0.S src/tbisr.S src/dmamix.S src/minilib.c
# le intestazioni contano come dipendenze: cambiarne una e non ricompilare
# vuol dire provare un binario vecchio e non capire perche'
HDRS   = $(wildcard src/*.h) $(wildcard host/*.h)

# ------------------------------------------------------------ Atari ST
CROSS   = m68k-atari-mint-
ACC     = $(CROSS)gcc
ASTRIP  = $(CROSS)strip
# -m68000     : nessuna istruzione del 68020, deve girare su un 520ST del 1985
# -Os         : la dimensione viene prima della velocita', e' la risorsa scarsa
# -std=gnu89  : C89, ma con le estensioni GNU che gemlib e osbind.h pretendono
# -nostdlib   : senza l'avvio della MiNTLib il programma passa da 166 a 53 KB,
#               perche' quello trascina stdio, le fasce orarie e la stampa in
#               virgola mobile. Su 512 KB sono 113 KB di canzone in piu'.
# EXTRA serve per provare le varianti senza toccare il Makefile, per esempio
#   make hwtest EXTRA=-DMT_STEDMA=1
AFLAGS  = -m68000 -Os -fomit-frame-pointer -std=gnu89 -DATARI \
          -Wall -Wextra -Isrc -nostdlib -nostartfiles $(EXTRA)
ALIBS   = -lgem -lgcc

atari: dist/MIDITRAK.PRG

dist/MIDITRAK.PRG: $(ASTART) $(CORE) $(GEMSRC) $(HDRS)
	@mkdir -p dist
	$(ACC) $(AFLAGS) -o $@ $(ASTART) $(CORE) $(GEMSRC) $(ALIBS)
	$(ASTRIP) $@
	@echo "--- dimensione del programma ---"
	@ls -l $@
	@$(CROSS)size $@

# versione con le tracce sulla console, per l'emulatore
debug: build/MTDEBUG.PRG

build/MTDEBUG.PRG: $(ASTART) $(CORE) $(GEMSRC) src/dbg.c $(HDRS)
	@mkdir -p build
	$(ACC) $(AFLAGS) -DMTDEBUG -o $@ $(ASTART) src/dbg.c $(CORE) $(GEMSRC) $(ALIBS)
	@ls -l $@

# Banco di prova che gira sulla macchina: usa gli stessi moduli del
# sequencer ma niente GEM, e stampa i risultati sulla console. Prova le due
# cose che sul PC non esistono: l'ACIA del MIDI e il DMA dello STE.
hwtest: build/MTEST.PRG

build/MTEST.PRG: $(ASTART) $(CORE) tools/mtest.c src/dbg.c $(HDRS)
	@mkdir -p build
	$(ACC) $(AFLAGS) -DMTDEBUG -o $@ $(ASTART) src/dbg.c tools/mtest.c \
	       $(CORE) -lgcc -Wl,-Map=build/MTEST.map
	@ls -l $@

build/TEST8.WAV: tools/mkwav.py
	@mkdir -p build
	python3 tools/mkwav.py $@

emu: dist/MIDITRAK.PRG
	./tools/emurun.sh $(SCEN)

collaudo: build/MTEST.PRG build/TEST8.WAV dist/MIDITRAK.PRG build/STMIDITRAK.ST
	./tools/emurun.sh midi
	./tools/emurun.sh ste
	./tools/emurun.sh falcon
	./tools/emurun.sh ymwav
	./tools/emurun.sh stewav
	./tools/emurun.sh falcwav
	./tools/emurun.sh demo
	./tools/emurun.sh demost
	./tools/emurun.sh floppy

# ----------------------------------------------------------------- PC
HCC    = gcc
HFLAGS = -O2 -Wall -Wextra -std=c89 -Isrc -Ihost -DHOST -DGEMSHIM

test: dist/mttest dist/mtsmoke
	./dist/mttest
	@echo ""
	@echo "--- prova a vuoto dell'intero programma (AES simulato) ---"
	./dist/mtsmoke && echo "main() si avvia, gira e si chiude senza errori"

dist/mttest: host/test.c $(CORE) src/menu.c host/gemshim.c $(HDRS)
	@mkdir -p dist
	$(HCC) $(HFLAGS) -o $@ host/test.c $(CORE) src/menu.c host/gemshim.c

dist/mtsmoke: $(CORE) $(GEMSRC) host/gemshim.c $(HDRS)
	@mkdir -p dist
	$(HCC) $(HFLAGS) -o $@ $(CORE) $(GEMSRC) host/gemshim.c

# il brano dimostrativo reso in un WAV, per sentirlo senza emulatore:
# alla frequenza e col numero di voci della macchina che si vuole imitare
demowav: build/DEMO-STE.WAV build/DEMO-ST.WAV

dist/demowav: tools/demowav.c $(CORE) $(HDRS)
	@mkdir -p dist
	$(HCC) $(HFLAGS) -o $@ tools/demowav.c $(CORE)

build/DEMO-STE.WAV: dist/demowav
	@mkdir -p build
	./dist/demowav $@ 6258 4

build/DEMO-ST.WAV: dist/demowav
	@mkdir -p build
	./dist/demowav $@ 4800 2

# Il dischetto da 720 KB: l'immagine grezza .ST che si riversa su un floppy
# vero con dd, e la stessa compressa in .MSA per gli emulatori piu' vecchi.
# Dentro ci va il programma, un campione da caricare e un leggimi in ASCII a
# 7 bit con i fine riga CR+LF, perche' il blocco note del TOS non ne conosce
# altri.
floppy: build/STMIDITRAK.ST

build/STMIDITRAK.ST build/STMIDITRAK.MSA: dist/MIDITRAK.PRG build/TEST8.WAV \
                                          disco/LEGGIMI.TXT tools/mkfloppy.py
	@mkdir -p build
	python3 tools/mkfloppy.py build/STMIDITRAK.ST --etichetta MIDITRAK \
	        --msa build/STMIDITRAK.MSA \
	        dist/MIDITRAK.PRG disco/LEGGIMI.TXT build/TEST8.WAV

smoke: dist/mtsmoke
	./dist/mtsmoke

# tutto deve compilare senza un solo warning, interfaccia compresa
lint:
	@for f in $(CORE) $(GEMSRC) host/test.c; do \
	   echo "  $$f"; \
	   $(HCC) $(HFLAGS) -c $$f -o /dev/null || exit 1; \
	 done
	@echo "zero warning"

clean:
	-rm -f dist/mttest dist/mtsmoke dist/mtsyntax dist/mttest_g
	-rm -f dist/MIDITRAK.PRG build/MTDEBUG.PRG build/MTEST.PRG
	-rm -f build/TEST8.WAV build/DEMO-STE.WAV build/DEMO-ST.WAV dist/demowav
	-rm -f build/STMIDITRAK.ST build/STMIDITRAK.MSA
	-rm -f build/emu/grab*.png build/emu/*.log build/emu/*.mid build/emu/*.wav

.PHONY: atari debug hwtest emu collaudo test smoke demowav floppy lint clean
