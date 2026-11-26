# MIDITRAK ST 0.9.1

Sequencer MIDI multitraccia con gestione di campioni WAV, scritto in C per
**Atari ST con TOS/GEM**. Pensato per la macchina minima: un **520ST da
512 KB**, TOS 1.00 in ROM, un floppy.

Un solo file `MIDITRAK.PRG` di 58 KB, nessun `.RSC` da portarsi dietro,
nessuna `malloc()` della libreria, nessuna `printf()`, nemmeno l'avvio
standard del C.

**Si avvia e funziona su un ST e su uno STE emulati da 512 KB** (Hatari +
EmuTOS). Il MIDI è stato collaudato byte per byte sull'ACIA vera, in uscita e
in ingresso, e il suono dei campioni è stato registrato dall'uscita audio
dell'emulatore: vedi §5 per che cosa è stato provato davvero e che cosa no.

**Si spedisce su un dischetto.** `make floppy` costruisce
`STMIDITRAK.ST`, l'immagine di un floppy Atari da 720 KB (80 tracce, 2 facce,
9 settori) con dentro il programma, un campione di prova e il leggimi: si
apre negli emulatori e si riversa con `dd` su un dischetto vero. Il programma
è stato avviato **da quel dischetto, protetto in scrittura**, su un ST
emulato da 512 KB senza disco rigido (§5).

C'è anche una **guida d'uso illustrata**:
<https://fabionet.github.io/STMidiTracker/> (il sorgente è
`guida/index.html`, e c'è un PDF da stampare fra gli allegati della
release). Come collegare tastiera MIDI, espansore e campionatore, che cosa
dice ogni colonna dello schermo, tutti i tasti, e che cosa fare quando non
si sente niente.

---

## 1. Requisiti

| | |
|---|---|
| Macchina | Atari ST / STF / STE / Mega STE / Falcon (in modo compatibile) |
| Memoria | 512 KB (ne servono almeno 48 KB liberi per l'arena) |
| TOS | 1.00 o successivo |
| Schermo | **larghezza almeno 640 punti** — media o alta risoluzione |
| MIDI | porte MIDI IN/OUT di serie |
| Registrazione audio | **campionatore 8 bit sulla porta cartuccia** (vedi §8) |
| Provato su | Hatari 2.4.1 + EmuTOS 1.4: ST e STE da 512 KB, Falcon da 4 MB |

In bassa risoluzione (320×200) il programma avvisa e parte comunque, ma la
griglia delle tracce non ci sta in larghezza.

---

## 2. Che cosa fa

**Si sente subito**
- **brano dimostrativo incorporato**: `File → Brano dimostrativo`, o il tasto
  `D`. Otto battute in La minore a 112 bpm con batteria, basso, accordi e
  melodia, loop già acceso: si preme la barra spaziatrice e suona. La
  batteria esce **dall'altoparlante della macchina**, quindi il programma fa
  rumore anche su un Atari senza niente attaccato; basso, accordi e melodia
  escono dalla presa MIDI e si sentono solo se c'è uno strumento. I quattro
  suoni percussivi non sono file: si calcolano sul momento, già alla
  frequenza del motore audio di quella macchina (§3.9)

**Sequencer**
- 32 tracce (la traccia 00 è la *master*: tempo e metro), 96 PPQN
- registrazione da MIDI IN con *running status*, note memorizzate con durata
- riproduzione con mute, solo, trasposizione e scala di velocity per traccia
- loop fra due localizzatori (sinistro/destro), metronomo con accento di battuta
- mappa del tempo: cambi di tempo e di metro come eventi sulla traccia master
- editing: quantizza (con *forza* percentuale), trasponi, velocity, durata note,
  taglia/copia/incolla, cancella intervallo, inserisci/modifica/togli evento
- due viste: elenco tracce ed elenco eventi (editor numerico)

**Campioni**
- 8 slot, caricamento da file WAV (PCM 8 o 16 bit, mono o stereo, qualunque
  frequenza), conversione al caricamento in 8 bit mono
- attacco dei campioni dalla sequenza: una traccia può uscire sul motore
  campioni invece che sul MIDI, con mappa nota→slot
- su ST: riproduzione via YM2149 a 4800 Hz, 2 voci (§3.7 spiega perché non di più)
- su STE/Mega STE: DMA audio a 8 bit veri, 4 voci mixate a 6258 Hz, con il
  mixer in assembly e il rifornimento nel VBL (§3.7 e §5 spiegano perché non
  più veloce e perché non nell'interrupt)
- su Falcon: lo stesso DMA a 4 voci, ma a 8195 Hz e collegato al
  convertitore attraverso l'XBIOS, perché lì in mezzo c'è la matrice di
  commutazione (§5)
- registrazione audio da campionatore su porta cartuccia, con soglia di
  attacco, misuratore di livello, taglio del silenzio e salvataggio WAV

**File**
- formato nativo `.MTS` (compatto, caricamento senza analisi sintattica)
- import/export **Standard MIDI File** formato 0 e 1 (il formato 0 viene
  smistato automaticamente una traccia per canale)
- export WAV degli slot e del registrato

---

## 3. Come è fatto, e perché

### 3.1 Un evento sta in 8 byte

```c
typedef struct {
    u16 delta;   /* tick dall'evento precedente della traccia */
    u16 dur;     /* NOTE: durata; TEMPO: bpm*16; altrimenti 0 */
    u8  kind, a, b, flag;
} Event;         /* 8 byte esatti, nessun riempimento sul 68000 */
```

Tre scelte, tutte dettate dai 512 KB:

- **tempo relativo (delta), non assoluto.** Due byte invece di quattro, e
  spostare un brano intero non richiede di riscrivere nulla. I salti oltre
  65535 tick (circa 11 minuti a 120 BPM) sono coperti da eventi `EV_NOP`
  riempitivi.
- **le note portano la durata.** Una nota = *un* evento, non una coppia
  on/off. Dimezza il numero di eventi e rende l'editing diretto: cambiare la
  lunghezza di una nota è scrivere un campo, non cercare il suo note-off.
- **nessun puntatore dentro gli eventi.** La concatenazione usa indici a 16
  bit, quindi la struttura è identica su ogni macchina e il file nativo è
  l'immagine della memoria.

### 3.2 Una traccia è una catena di blocchi da 256 byte

```c
typedef struct {
    u16   next, count, rsv1, rsv2;   /* 8 byte di intestazione */
    Event ev[31];                    /* 248 byte               */
} EvChunk;                           /* 256 byte esatti        */
```

31 eventi per blocco: **8,26 byte per evento**, cioè il 3% di sovraccarico.
Una lista concatenata evento per evento costerebbe 12 byte per evento (+50%).
Un array unico per traccia costerebbe una riallocazione a ogni nota.

Quando si registra o si importa (scrittura in coda) i blocchi si riempiono al
100%: l'inserimento in coda a un blocco pieno aggancia un blocco nuovo e non
divide niente. Solo l'inserimento *in mezzo* a un blocco pieno lo divide a
metà, e in quel caso il riempimento medio scende verso il 70% (misurato: 6000
inserimenti in posizioni casuali danno 269 blocchi, 67 KB, riempimento 71%).

### 3.3 Memoria: una sola arena, una bitmap

All'avvio il programma chiede a GEMDOS **tutta** la memoria libera in un colpo
(`Malloc(-1)` poi `Malloc`), meno 16 KB di margine per AES/VDI, e non la
chiede mai più. Dentro, un allocatore a blocchi da 256 byte con una bitmap:
**1 bit per blocco**, cioè 128 byte di contabilità ogni 256 KB di RAM.

Perché non `malloc()`: su TOS frammenta, non si può misurare e non garantisce
corse contigue. I campioni invece hanno bisogno di memoria **contigua** (il
DMA dello STE legge un blocco lineare) e la bitmap la trova.

### 3.4 Il clock non deriva

Il tempo non si calcola in virgola fissa, che arrotonda. Si usa un
accumulatore **intero esatto**: a ogni interrupt si somma `num = tempo16 ×
PPQN` e si avanza di un tick quando si supera `den = 960 × Hz`, perché

```
tick/s = BPM × PPQN / 60 = tempo16 × PPQN / 960
```

Nell'interrupt c'è una somma e un confronto, nessuna divisione e **nessun
errore di arrotondamento**: dopo un'ora il sequencer è ancora in fase.
Verificato dai test: un secondo di interrupt a 120 BPM dà 192 tick esatti,
mezzo secondo a 240 BPM ne dà altrettanti, qualunque sia la frequenza
dell'interrupt.

L'interrupt è il **Timer A** dell'MFP 68901 (prescaler /64). Il Timer C è il
clock di sistema a 200 Hz e lo usa TOS; il Timer D è la baud rate della
RS-232; il Timer B serve al replay dei campioni. Il Timer A è l'unico libero
su tutte le ST.

**Quanto deve battere.** Non è la risoluzione della musica (quella è
`MT_PPQN`): è quante volte al secondo il programma si sveglia per vedere se
c'è un tick da suonare. Più è alta, meno sbava il MIDI — e più CPU costa.
Misurato su ST emulato (vedi §5), l'interrupt del sequencer costa **circa il
15% della macchina per ogni kHz**, a prescindere da cosa faccia: il grosso
non è il lavoro, è il prendere e lasciare l'interrupt.

| frequenza | sbavamento massimo | costo |
|---|---|---|
| 2400 Hz | 0,42 ms | 36% |
| **1200 Hz** | **0,83 ms** | **18%** |
| 600 Hz | 1,67 ms | 9% |

La scelta è **1200 Hz** (`PLAY_HZ` in `src/play.h`): 0,83 ms è sotto la
soglia in cui un orecchio sente uno scarto, e a 300 BPM con 96 impulsi per
nota (480 tick al secondo) restano comunque due interrupt e mezzo per tick.
A 2400 Hz il guadagno di precisione era inudibile e il conto, su un 8 MHz,
era un altro 18% di macchina.

### 3.5 MIDI: il primo piano non tocca l'hardware

L'uscita passa per un anello di 512 byte; è l'interrupt a versare i byte
nell'ACIA 6850 quando il registro di trasmissione è libero. Un accordo di 10
note non blocca la GUI per 3 ms (a 31250 baud un byte costa 320 µs) e la
temporizzazione resta nell'interrupt.

Lo **status byte non viene ritrasmesso** se è uguale al precedente: su una
sequenza di note dello stesso canale si risparmia un terzo della banda, che è
la risorsa più scarsa del MIDI. Misurato nei test: 4 messaggi in 9 byte invece
di 12.

In ingresso **non** si intercetta il vettore tastiera/MIDI (è condiviso con
l'IKBD e sbagliarlo blocca la macchina): si legge il buffer che TOS riempie da
sé (`Iorec(2)`) dall'interno dell'interrupt del Timer A, marcando ogni byte col
tick corrente. L'errore di marcatura è al massimo 0,42 ms, sotto la
risoluzione di un tick a 120 BPM (5,2 ms).

### 3.6 Lucchetto invece di disabilitare gli interrupt

Mentre il primo piano sposta eventi dentro un blocco, l'interrupt non deve
leggere memoria a metà modifica. Invece di mascherare l'interrupt (che
richiederebbe una `Supexec` a ogni nota), il primo piano alza un flag: il
tempo **non si perde**, l'accumulatore continua a salire e al rilascio i tick
arretrati vengono eseguiti di fila. Un editing dura microsecondi, l'effetto è
un jitter inferiore a un tick.

### 3.7 Campioni sullo YM2149: cinque bit da un DAC a quattro

Lo YM2149 non ha DMA né convertitore: ha tre registri di volume a 4 bit. Il
trucco storico (*digi-drum*) è scrivere il campione nei volumi a frequenza
audio. Scrivendo su **tutti e tre** i canali si sommano tre DAC logaritmici:
all'avvio il programma prova le 4096 combinazioni e per ciascuno dei 256
livelli tiene la terna più vicina.

Risultato misurato dai test:

```
livelli distinti: 149 su 256 (un DAC a 4 bit ne darebbe 16)
salto peggiore: 434 su 3000 di fondo scala (14%)
sulla meta' bassa: salto peggiore 26 su 1500 (1%)
```

I gradini sono **fitti in basso e larghi in alto**, come in una legge di
compressione tipo µ-law: per l'audio è un vantaggio, perché l'errore di
quantizzazione segue l'ampiezza del segnale invece di restare costante.

#### Quanto costa il suono, misurato

Il replay è sul **Timer B**, un campione per interrupt. Qui la prima stesura
diceva «circa il 20-25% di un 68000 a 8 MHz»: era una stima, ed era sbagliata.
Messo su un ST emulato e misurato contando quanti giri fa il primo piano in
mezzo secondo, con e senza interrupt, il risultato con due voci attive è:

| frequenza | versione in C | versione in assembly |
|---|---|---|
| 3134 Hz | 47% | 35% |
| **4800 Hz** | 72% | **53%** |
| 6269 Hz | 94% | 70% |
| 12538 Hz | *la macchina si ferma* | 139% |

Cioè **11% di macchina per ogni kHz**, non il 20% per tutto. A 12538 Hz —
la frequenza che questo documento dichiarava — il programma non arrivava
nemmeno ad aprire la finestra: l'interrupt si prendeva più del 100% della CPU
e il primo piano non girava mai. È il primo difetto che l'emulatore ha fatto
venire fuori.

Due conseguenze in codice:

- **L'interrupt è uno dei due pezzi scritti in assembly** (`src/tbisr.S`;
  l'altro è il mixer del DMA, `src/dmamix.S`). Non per
  gusto: il costo non è il mixaggio, sono i preamboli: due `movem.l` per la
  chiamata C, i registri salvati nella funzione chiamata, gli argomenti sulla
  pila. In assembly se ne salvano cinque e basta, e si passa da 15% a 11% per
  kHz. Gli scostamenti dentro `Voice` che l'assembly conosce a memoria sono
  verificati a compilazione in `audio.c`: se la struttura cambia, è il C a non
  compilare più, non il suono a rompersi.
- **Quando non c'è niente da suonare, l'interrupt si spegne da solo.** Un
  sequencer MIDI sta zitto quasi sempre, e un interrupt che gira a vuoto
  costerebbe metà macchina per non fare nulla. L'ultima voce che finisce
  maschera il canale e azzera i tre volumi; `audio_wake()` lo riaccende. Il
  risveglio non tocca la MFP direttamente, perché i registri di I/O dell'ST
  danno bus error in modo utente: lascia un flag che l'interrupt del
  sequencer, che gira già in supervisore, raccoglie al colpo dopo.

La frequenza di partenza è **4800 Hz** (`MT_TBDR` in `src/audio.c`): suona
come un campionatore a cartuccia dell'epoca e lascia quasi un terzo della CPU
all'interfaccia mentre un colpo di batteria sta suonando. Con
`-DMT_TBDR=98` si sale a 6269 Hz, accettando che il ridisegno singhiozzi.

Su STE e oltre c'è il DMA audio a 8 bit veri, e il programma lo usa: quattro
voci mixate a 6258 Hz. Due cose non sono ovvie, e sono costate entrambe una
misura.

La prima: il mixaggio sta **nel VBL**, non nell'interrupt del sequencer.
Il DMA toglie l'interrupt per campione, ma il buffer qualcuno lo deve
riempire, e farlo a 1200 Hz vuol dire pagare 1200 volte al secondo il costo
fisso di leggere il contatore di frame, oppure produrre raffiche più lunghe
del periodo dell'interrupt — e allora l'interrupt rientra appena uscito e la
macchina si ferma (§5, difetto 10). Il VBL è a 50 Hz (71 in monocromatico) ed
è di livello 4, quindi il clock MIDI lo può interrompere: prima il tempo,
poi il suono.

La seconda: il mixer è in assembly (`src/dmamix.S`), per lo stesso motivo per
cui lo è quello dello YM. In C costava il 100% della macchina, in assembly ne
costa il 59% con quattro voci e l'1% quando non suona niente. I numeri sono
in §5.

### 3.8 Nessun file di risorse

Il menu GEM è costruito in memoria, in pixel, con la stessa forma che avrebbe
un `.RSC` già passato da `rsrc_obfix()`. I dialoghi sono pannelli disegnati in
VDI e guidati da tastiera; per avvisi e conferme si usa `form_alert()`, per i
file `fsel_input()`.

Un `.RSC` andrebbe caricato, allocato e tenuto in RAM (10-20 KB fra albero,
stringhe e `TEDINFO`) e obbligherebbe a distribuire due file. L'albero
costruito a mano è la parte più delicata del programma — un albero mal
concatenato non dà errori di compilazione, fa sparire il menu — e per questo è
**sotto test**: `t_menu()` lo percorre come lo percorrerebbe l'AES e verifica
concatenazione, ritorno al padre, `LASTOB`, coordinate, larghezze,
separatori disabilitati e unicità dei comandi.

**Una trappola che i test non vedevano.** L'oggetto 2 dell'albero (quello che
contiene i tendoni) non è un semplice contenitore: l'AES usa **il suo
rettangolo** per decidere quando il mouse è entrato nel menu. Qui era grande
quanto lo schermo sotto la barra — sembra la cosa sensata, visto che i
tendoni scendono lì — e l'effetto era che l'AES credeva il puntatore sempre
sulla barra: entrava in modo tendina, si prendeva lo schermo con
`wm_update(BEG_UPDATE)` e non lo rendeva più. La prima chiamata AES dopo
`menu_bar()`, qualunque fosse, non tornava mai. Il programma si piantava
all'avvio con lo schermo grigio.

Deve avere **lo stesso rettangolo della barra**; i tendoni, che sono suoi
figli, scendono sotto con `ob_y = ch`. Ora è una delle cose che `t_menu()`
controlla, con il perché scritto accanto.

### 3.9 Il brano dimostrativo si calcola, non si carica

Un sequencer MIDI appena avviato è muto per costruzione: manda note sulla
presa MIDI, e senza uno strumento all'altro capo non si sente niente. Chi
prova MIDITRAK per la prima volta su un Atari senza expander vedrebbe
scorrere il cursore nel silenzio, senza poter dire se funziona. Da qui il
brano dimostrativo, in cui la batteria esce dai **campioni**, cioè
dall'altoparlante.

Poteva essere un `.MTS` distribuito accanto al `.PRG` con quattro WAV. Non lo
è, e il motivo **non è il risparmio di byte**: le tabelle e il codice di
`src/demo.c` pesano 3028 byte nel binario, cioè quanto peserebbero i quattro
WAV su disco. Il motivo è che così il programma resta **un file solo**, che
gira anche da floppy protetto in scrittura, e che i suoni nascono **già alla
frequenza del motore** — 4800 Hz sullo ST, 6258 sullo STE, 8195 sul Falcon —
senza riconversione al caricamento e senza la perdita che ne verrebbe.

I quattro suoni (cassa, rullante, charleston, battito di mani) sono sintesi
in **soli interi**: il 68000 non ha unità in virgola mobile e l'emulazione
software si porterebbe dentro il binario qualche KB di libreria per calcolare
quattro percussioni. Il seno è approssimato con due parabole (`y = 4t(1-t)`
sulla semionda: 5% di errore di forma, che su una cassa non si sente), il
rumore è un generatore congruenziale lineare con seme fisso — stesso seme,
stessi suoni, sempre.

Costo misurato sullo STE: 3328 byte di campioni (13 blocchi) e 2048 di eventi
(8 chunk per 247 eventi), **5,3 KB in tutto**. Su un 520ST con 400 KB liberi
è l'1,3%; nella schermata del programma si vede la memoria libera scendere da
281K a 275K.

---

## 4. Budget di memoria

| voce | occupazione |
|---|---|
| Evento | 8 byte |
| Blocco eventi | 256 byte = 31 eventi (8,26 byte/evento) |
| `Song` (32 tracce + parametri) | 1064 byte |
| `Player` (cursori, coda note-off) | 1120 byte |
| Albero di menu + stringhe | ~4,2 KB |
| Code MIDI in/out | 1,8 KB |
| Tabella volumi YM2149 | 768 byte |
| Buffer DMA + accumulatore del mixer (solo STE/Falcon) | 2,75 KB |
| Contabilità dell'arena | 1 bit per blocco (128 byte ogni 256 KB) |

**Misurato su 520ST emulato** (512 KB, EmuTOS 1.4, risoluzione alta), è il
programma stesso a dirlo nel pannello *Memoria*:

```
Arena: 290 KB    Blocco libero max: 290 KB
```

cioè **1151 blocchi** da 256 byte. Da lì:

- tutto a eventi → **circa 35.000 eventi** (35.000 note)
- 100 KB di campioni (20 secondi mono a 4800 Hz) + 190 KB di eventi →
  **circa 23.000 eventi**

Con una ROM TOS 1.00 vera, che occupa meno RAM di EmuTOS 512k, l'arena è
un po' più grande.

**Il programma stesso** (`make atari`, misurato da `m68k-atari-mint-size`):

```
  text    data     bss    totale
 57056     408   33020     90484
```

cioè **58 KB di file** e **88 KB caricati in memoria**. I 33 KB di BSS sono
quasi tutti tre cose: 16 KB di pila, la tabella dello YM (768 byte), la
tabella dei volumi (2 KB) e l'albero di menu con le sue stringhe (4,2 KB).

> Prima stesura: **166 KB**. La differenza non è codice tolto, è l'avvio
> della MiNTLib che non c'è più. Quello standard trascina stdio, la
> formattazione in virgola mobile, le fasce orarie e la `stat` dei file —
> roba che questo programma non usa mai. Su una macchina da 512 KB quei
> 113 KB sono il 22% della memoria: tolti al programma, diventano canzone.
> Al loro posto ci sono `src/crt0.S` (40 righe: prendi la basepage, rendi al
> sistema la memoria che non useremo, mettiti una pila, chiama `main`) e
> `src/minilib.c` (le sei funzioni che servono davvero: `memset`, `memcpy`,
> `memmove`, `memcmp`, `strlen`, `atexit`).

---

## 5. Che cosa è verificato e che cosa no

Questa è la parte da leggere prima di fidarsi.

### Verificato: 1184 controlli automatici che girano sul PC

`make test` compila il nucleo con gcc e lo esercita. Non serve un Atari né un
emulatore, perché tutto ciò che non tocca l'hardware è C portabile.

- **allocatore**: allocazione, liberazione, riuso, corse contigue,
  esaurimento, zero frammentazione residua
- **modello dati**: ordinamento, inserimento in mezzo senza spostare gli
  eventi seguenti, cancellazione, salti oltre 16 bit, conteggio blocchi,
  restituzione completa della memoria
- **stress**: 6000 inserimenti in posizioni casuali, traccia sempre ordinata
- **editing**: quantizzazione (anche al 50% di forza), trasposizione con
  saturazione, velocity, durata, cancellazione per intervallo, copia/incolla
  nei due modi (sostituisci e sovrapponi)
- **WAV**: 8 e 16 bit, mono e stereo, decimazione, rifiuto dei file non WAV,
  file troncato a metà
- **formato nativo**: salvataggio e ricarica con confronto di tutti i
  parametri e di tutti i tick
- **SMF**: giro completo export → import con confronto di posizioni, altezze,
  durate, controller, pitch bend, nome traccia e tempo; importazione di un
  formato 0 con smistamento per canale
- **riproduzione**: precisione del clock a due tempi diversi, spegnimenti,
  risparmio del running status, mute, solo, loop con cursori in cache,
  trasposizione e velocity di traccia, attacco dei campioni
- **registrazione MIDI**: running status in ingresso, ricostruzione della
  durata, messaggi realtime ignorati
- **registrazione audio**: soglia di attacco, misuratore di picco, taglio del
  silenzio, salvataggio WAV rileggibile, consegna del buffer allo slot senza
  copia
- **brano dimostrativo**: si costruisce, conta gli eventi giusti su ognuna
  delle quattro tracce, i quattro campioni hanno la coda che si spegne (niente
  clic), la cassa è un tono e il charleston è rumore (lo dicono i passaggi per
  lo zero), rifarlo dà byte identici, sta sotto i 12 KB; poi lo si **suona**
  per otto battute e si controlla che siano usciti 133 colpi di campione e 112
  note MIDI tutte spente, e che **ogni colpo scritto sul foglio abbia energia
  nel suono mixato al suo tempo** (§5, «la demo suona davvero»)
- **tabella YM2149**: monotonia, risoluzione, ampiezza dei gradini
- **albero di menu AES**: struttura completa
- **avvio e chiusura dell'intero programma** con AES simulato
  (`make smoke`): `main()` gira e si smonta senza errori

### Verificato: su un Atari ST emulato, che si avvia davvero

`make emu` compila `MIDITRAK.PRG` col cross-compilatore, lo mette su un disco
virtuale e lo avvia su **Hatari** configurato come la macchina peggiore
possibile: **ST, 512 KB, monitor monocromatico, EmuTOS 1.4 in ROM**. Le
schermate finiscono in `build/emu`.

Questo giro ha fatto venire fuori **otto difetti veri**, nessuno dei quali i
1084 controlli sul PC potevano vedere, perché nessuno di essi è un errore di
logica: sono tutti punti in cui il programma e la macchina non si capivano.

| | che cosa succedeva | perché |
|---|---|---|
| 1 | si piantava all'avvio, schermo grigio | l'oggetto 2 dell'albero di menu era grande quanto lo schermo: l'AES restava in modo tendina e non rendeva più lo schermo (§3.8) |
| 2 | finestra con la cornice fuori schermo (`y = -26`) | `wind_calc()` a partire da un'area di lavoro inventata; ora si chiede all'AES l'area della scrivania |
| 3 | intestazione e riga selezionata nere e vuote | testo in negativo disegnato in `MD_REPLACE`, che riempie di bianco anche lo sfondo della cella: serve `MD_TRANS` |
| 4 | a 12538 Hz il programma non partiva | l'interrupt dei campioni si prendeva più del 100% della CPU (§3.7) |
| 5 | il risveglio dell'interrupt dava bus error | toccava i registri della MFP in modo utente |
| 6 | su STE i campioni sarebbero stati muti | `audio_service()`, che rifornisce il buffer del DMA, non era chiamata da nessuna parte |
| 7 | la riga MASTER disallineata di una colonna | `" TEMPO "` lungo 7 dove gli altri erano 8 |
| 8 | 166 KB di programma su 512 KB di macchina | l'avvio della MiNTLib (§4) |

Quelli che si potevano trasformare in controllo automatico lo sono: il
rettangolo dell'oggetto 2 e l'allineamento delle colonne ora sono in
`t_menu()`, con accanto il motivo.

Come si trova un difetto in un programma GEM che non può scrivere a video
perché il video è la sua interfaccia: `make debug` compila con `-DMTDEBUG` e
le tracce di `src/dbg.h` escono da `Cconws`, cioè dalla console del BIOS, che
Hatari intercetta e riversa sul terminale del PC. La stessa versione misura
quanto costano gli interrupt contando i giri del primo piano con e senza.

### Trovato usandolo: il cronometro che chiudeva i menu

Questo non l'ha trovato ne' il banco di prova ne' l'emulatore: l'ha trovato
qualcuno che stava usando il programma. Il sintomo, raccontato: *«il
puntatore sembra che rinfreschi qualcosa di continuo, e cliccando sulla
barra dei menu il tendone non si apre»*.

Misurato prima di toccare il codice: quattordici fotografie dello schermo a
120 ms di distanza, programma fermo e brano vuoto. **Cinque immagini diverse
su quattordici**, e confrontando i pixel cambiava un solo riquadro di 36x46
punti: quello del puntatore, che alternava **freccia** e **clessidra** dieci
volte al secondo.

La causa stava nel ciclo degli eventi, non nel disegno:

```c
evnt_multi(MU_MESAG | MU_KEYBD | MU_BUTTON | MU_TIMER, ..., 100UL, ...)
```

Il cronometro da 100 ms era chiesto **sempre**, anche a sequencer fermo,
quando non c'e' niente da aggiornare. Da li' nascono due difetti che sono
lo stesso difetto visto da due lati:

- **la clessidra.** Non la disegna MIDITRAK: la disegna l'AES, che mostra
  l'ape affaccendata mentre l'applicazione *gira* e la freccia mentre
  *aspetta* dentro `evnt_multi()`. Svegliarsi dieci volte al secondo per non
  fare niente vuol dire dieci lampeggi al secondo.
- **i menu che non scendono.** In TOS il menu a tendina lo gestisce l'AES
  **dentro** la nostra `evnt_multi()`: finche' tieni premuto, il tendone sta
  giu' perche' siamo ancora dentro quella chiamata. Se pero' scade il
  cronometro, `evnt_multi()` torna con `MU_TIMER`, il tendone sparisce e il
  programma riparte da capo. Con 100 ms non si fa in tempo a scegliere.

Aggravante: `ui_info_update()` chiamava `wind_set(WF_INFO)` a ogni colpo di
cronometro anche quando il testo era identico, e quella non scrive in
memoria nostra: chiede all'AES di ridisegnare la cornice della finestra, che
per farlo si prende lo schermo e nasconde il puntatore.

Rimedio, in due punti: `MU_TIMER` si chiede solo mentre si suona o si
registra (dove serve davvero: la posizione va mostrata e la coda di
registrazione va svuotata), e la riga informazioni si riscrive solo quando
cambia, confrontando prima. Stessa misura di prima, dopo: **quattordici
immagini su quattordici identiche.**

Quello che **non** e' stato verificato in automatico e' che il menu adesso si
apra: `xdotool` non riesce a mandare tasti ne' movimenti del mouse dentro
Hatari, e il canale di comando dell'emulatore accetta solo tasti. Il
meccanismo e' chiaro e il lampeggio e' misurato; il clic sul menu lo deve
provare una persona.

### Verificato: la demo suona davvero, e si sente

Le schermate dicono che l'interfaccia sta in piedi; i controlli sul PC dicono
che il brano dimostrativo è costruito bene. Resta la domanda vera: **da un
Atari acceso esce musica?** Due scenari in più la pongono alla macchina:

```bash
./tools/emurun.sh demo      # STE da 512 KB, DMA a 4 voci
./tools/emurun.sh demost    # ST da 512 KB, YM a 2 voci
```

Avviano `MIDITRAK.PRG` con l'interfaccia, premono `D` (brano dimostrativo) e
poi la barra spaziatrice, e registrano **insieme** il suono dall'uscita audio
e i byte dalla presa MIDI, con l'emulatore che gira in tempo reale (con
`--fast-forward` il WAV uscirebbe accelerato). Poi `tools/wavstat.py` conta i
colpi nell'inviluppo del suono e `tools/midisum.py` conta le note sul filo.

Che cosa è uscito, sullo STE:

| | |
|---|---|
| suono registrato | 26 s a 44100 Hz, picco 0,23 di fondo scala |
| colpi riconosciuti nell'inviluppo | 93 (gli attacchi distinti del disegno sono 82: le code contano doppio) |
| byte usciti dalla presa MIDI | 1064 |
| note MIDI | 41 sul canale 1, 63 sul 2, 43 sul 3 |
| program change | canale 1 → 33, canale 2 → 4, canale 3 → 81 |
| note accese e mai spente | **0** |
| memoria occupata dalla demo | 6 KB (281K liberi → 275K) |

E non sono solo conteggi: decodificando quei 1064 byte si rileggono le note
che erano scritte nelle tabelle di `demo.c`, nell'ordine giusto.

```
basso    La2 La2 Mi3 La3   Fa2 Fa2 Do3 Fa3   Do3 Do3 Sol3 Do4
accordi  La3 Do4 Mi4 (x2)  Fa3 La3 Do4 (x2)  Sol3 Do4 Mi4 (x2)
melodia  La4 Do5 Si4 La4   Do5 Si4 La4 Fa4   Sol4 La4 Do5 Mi5
```

Tonica-tonica-quinta-ottava sul basso, le triadi di La minore, Fa e Do negli
accordi (due colpi per battuta), e la melodia nota per nota come la tabella: la catena pattern →
eventi → sequencer → coda MIDI → ACIA → filo è verificata da un capo
all'altro.

Sullo ST gli stessi numeri sul MIDI, byte per byte, e 192 colpi riconosciuti:
l'inviluppo dello YM è più granuloso, perché il suono passa per tre registri
di volume a 4 bit invece che per un convertitore (§3.7).

**Il tempo è quello giusto, misurato sul suono e non a occhio.** Si prendono
gli istanti di attacco dalla registrazione e ci si passa una retta ai minimi
quadrati: il sedicesimo esce fra 133,7 e 134,1 ms contro i 133,93 attesi a
112 bpm, cioè **fra 111,9 e 112,2 bpm su tutte le prove, sullo ST come sullo
STE**. La dispersione è del metodo — l'inviluppo di una percussione non ha un
istante di attacco esatto — non del sequencer.

Il riferimento è affidabile, e questo è stato verificato invece di darlo per
scontato: la stessa catena di registrazione, usata sul tono di prova a 220 Hz
suonato dal **DMA** (che non dipende dalla CPU, perché nessun interrupt tocca
i campioni mentre suonano), legge 219,94 Hz. L'orologio con cui Hatari scrive
il WAV sbaglia quindi dello 0,03%: è uno strumento di misura buono abbastanza
per quello che gli si chiede.

La stessa demo si può sentire **senza emulatore**, perché il mixer in C di
`audio.c` è il gemello dell'assembly che gira sullo STE:

```bash
make demowav        # build/DEMO-STE.WAV (6258 Hz, 4 voci)
                    # build/DEMO-ST.WAV  (4800 Hz, 2 voci)
```

Quello che manca, nel rendering sul PC, è la quantizzazione a cinque bit dello
YM: per sentire *quella* serve l'emulatore.

### Verificato: si avvia dal dischetto, protetto in scrittura

Tutte le prove qui sopra mettono il programma su un disco rigido finto
(l'emulazione GEMDOS di Hatari). Comodo, ma **non è così che il programma si
spedisce**, e un disco rigido su un 520ST del 1985 non c'era. Lo scenario
`floppy` toglie il disco rigido del tutto e lascia alla macchina una cosa
sola: il dischetto in A:, **protetto in scrittura** come un originale.

```bash
tools/emurun.sh floppy        # ST, 512 KB, solo A:, --protect-floppy on
```

TOS deve leggere il settore di avvio scritto a mano da `tools/mkfloppy.py`,
trovare la FAT, aprire la cartella radice, caricare 58 KB di PRG dal
controller del floppy emulato a velocità vera e passargli il controllo. Poi
si preme `D` e la barra spaziatrice, come sempre.

| | dal disco rigido finto (ST) | dal dischetto protetto (ST) |
|---|---|---|
| byte usciti dalla presa MIDI | 1064 | **1064** |
| note sui canali 1 / 2 / 3 | 41 / 63 / 43 | **41 / 63 / 43** |
| note rimaste accese | 0 | **0** |
| picco del suono registrato | 0,4117 | 0,4197 |
| colpi riconosciuti | 192 | 193 |
| memoria libera | 275K | 278K |

I byte sul filo sono **gli stessi**: il supporto non cambia una nota. I 3K di
memoria in più sono il buffer dell'emulazione GEMDOS che qui non c'è, e la
differenza di picco e di colpi è il rumore della misura, non del programma.

La protezione in scrittura non è un dettaglio da collezionisti: è la prova
che il programma non scrive mai sul proprio disco all'avvio. Se avesse avuto
bisogno di un file di configurazione, di un `.RSC` da riscrivere o di un file
temporaneo, qui si sarebbe fermato. Non ne ha bisogno perché non esistono
(§3.8, §3.9).

### Verificato: un banco di prova che gira *sulla* macchina

Le schermate dicono che l'interfaccia sta in piedi, non che il MIDI esce dal
filo giusto. Per quello c'è un secondo banco, `tools/mtest.c`, che **gira
sull'Atari** e usa gli stessi moduli del sequencer (`play.c`, `midi.c`,
`audio.c`, `clock.c`) senza GEM: stampa una riga per controllo con `Cconws`,
che Hatari riversa sul terminale del PC.

```bash
make collaudo
```

Fa nove giri: `midi`, `ste` e `falcon` (le tre macchine, con il MIDI
collegato a due file), `ymwav`, `stewav` e `falcwav`, che registrano in un WAV
il suono che esce davvero dall'uscita audio, poi `demo` e `demost`, che
caricano e suonano il brano dimostrativo con l'interfaccia vera, e infine
`floppy`, che fa la stessa cosa avviando dal dischetto protetto in scrittura,
senza disco rigido.
**140 controlli, tutti verdi.**

**Il MIDI in uscita** non si guarda a occhio: il banco suona una sequenza
decisa in anticipo e `tools/mididec.py` confronta i byte raccolti da
`--midi-out` uno per uno. Sono usciti esattamente questi, su ST e su STE:

```
C0 07  90 3C 64  3C 00  40 64  40 00  43 64  43 00  B0 07 5A  C0 2A
```

Quattro status byte per nove messaggi invece di nove: il **running status**
funziona sul filo, non solo nei test. Poi, allo stop, i 96 byte dello
«spegni tutto» su tutti e 16 i canali.

**Il MIDI in ingresso** arriva da un fifo che `tools/midifeed.py` riempie
mentre il programma registra, con la seconda nota mandata *senza* status byte,
che è il caso che in ingresso si sbaglia più spesso. Tornano quattro eventi
sulla traccia di registrazione, nei tick in cui sono arrivati, con le note che
hanno la durata giusta (75 tick per 0,4 s di pressione, a 192 tick al secondo).

> Un inciampo del banco, non del programma, raccontato perché mostra come si
> distingue l'uno dall'altro. Ogni tanto la prova falliva: arrivavano 13 byte
> invece di 14. La prima ipotesi — il byte perso era `0A`, che è il ritorno a
> capo — era quella sbagliata: al giro dopo sparì `3C`. Guardando tutti i
> casi insieme si vedeva la regola vera: **il byte perso è sempre il secondo
> di un messaggio da tre**, mai niente nei messaggi da due. È la firma di una
> sovrapposizione in ingresso, il secondo byte che si scrive sopra al primo
> prima che qualcuno l'abbia letto. E non entrava nemmeno nel buffer di TOS,
> quindi si perdeva **fuori** dall'Atari.
>
> Distanziare i byte di 2 ms non bastò, perché l'emulatore il fifo non lo
> legge byte per byte ma a intervalli: ci vuole una pausa più lunga di un
> quadro video. Con 30 ms la prova ha fatto tre giri puliti di fila, e il
> collaudo ha smesso di essere ballerino. Un collaudo ballerino non serve a
> niente: o dice la verità sempre, o non lo si può usare per decidere.

**Il suono** è stato registrato e misurato: il colpo di campione esce
dall'uscita audio con un'energia di picco pari al 31% del fondo scala e dura
0,34 s contro i 0,30 s del campione, coda del decadimento compresa.

Questo giro ha fatto venire fuori **altri tre difetti**, e due di questi
nessuna schermata li avrebbe mostrati:

| | che cosa succedeva | perché |
|---|---|---|
| 9 | uscendo dal programma mentre suonava, lo strumento restava a suonare per sempre | `main()` fermava il clock **prima** di spegnere le note: è il Timer A che travasa la coda MIDI nell'ACIA, e con il clock fermo i 96 byte dello «spegni tutto» restavano in coda. Ora le note si spengono prima, e si aspetta che la coda arrivi sul filo |
| 10 | su STE la macchina si fermava dentro `audio_load()`, senza bus error e senza bombe | il rifornimento del buffer del DMA stava nell'interrupt del sequencer e produceva 64 campioni per volta: 7030 cicli contro i 6667 di un periodo a 1200 Hz. L'interrupt rientrava appena uscito, e si fermava tutto — anche il Timer C, che è quello che conta il tempo di sistema |
| 12 | su Falcon il DMA girava ma non si sentiva niente | la matrice di commutazione non collegava la riproduzione al convertitore, e i registri compatibili STE da soli non la toccano: va chiesto all'XBIOS (vedi sotto) |
| 11 | su STE, con il DMA, non restava CPU per niente | il mixer era in C, e costava 588 cicli per campione di solo impalcato. Riscritto in assembly (`src/dmamix.S`) e spento quando non c'è niente da suonare: vedi sotto |

Il difetto 10 si risolve spostando il rifornimento **nel VBL**: 50 Hz (71 in
monocromatico) invece di 1200, e soprattutto livello 4 invece di 6, così il
clock MIDI lo può interrompere. È l'ordine di priorità che serve a un
sequencer: prima il tempo, poi il suono.

### Misurato: il DMA dello STE, e perché ha dovuto cambiare mestiere

La frase che c'era qui prima — «sullo STE il mixaggio avviene a blocchetti,
la CPU non vede più un interrupt per campione e le voci salgono a 4» — era
sbagliata nello stesso modo in cui era sbagliata la stima dei campioni su ST.
Il DMA toglie l'**interrupt** per campione, non il **costo del mixaggio**, e
il mixaggio è tutto il costo. Misurato sull'STE emulato a 6258 Hz, quattro
voci, contando i giri del primo piano, prima col mixer in C e poi con lo
stesso mixer scritto in assembly (`src/dmamix.S`):

| condizione | in C | in assembly |
|---|---|---|
| macchina libera | 74 088 giri | 74 472 giri |
| + rifornimento del DMA, voci **spente** | 40 230 — **46%** | 73 894 — **1%** |
| + clock del sequencer | 27 987 — 63% | 62 323 — 25% |
| + quattro voci che suonano | 317 — **~100%** | 30 783 — **59%** |

In C erano **588 cicli per campione di solo impalcato** — una chiamata a
funzione per campione, la distanza dal puntatore di lettura ricalcolata ogni
volta, la scrittura — più circa 166 cicli per ogni voce attiva. A 6258 Hz
sono 7,8 milioni di cicli al secondo su una macchina che ne ha 8, e 6258 Hz
è la frequenza **più bassa** che il DMA sa fare: non ci stava, e non ci
sarebbe stato a nessuna frequenza.

L'assembly toglie l'impalcato in tre mosse, ed è il motivo per cui esiste
`dmamix.S`:

1. **una voce alla volta scorrendo i campioni**, non un campione alla volta
   scorrendo le voci: posizione, passo, puntatore ai dati e riga della
   tabella dei volumi stanno nei registri per tutta la raffica, invece di
   essere riletti dalla memoria a ogni campione;
2. **la distanza dal DMA si calcola una volta per raffica**, non per
   campione — e questo si poteva fare anche in C;
3. **quando non c'è niente da suonare non si mixa**: il buffer resta
   azzerato, il DMA gira su mille byte di zeri, e il rifornimento costa solo
   la lettura del contatore. È lo stesso principio per cui su ST il Timer B
   si maschera da solo, ed è il motivo per cui il costo a riposo è 1% e non
   10%. Per un sequencer MIDI «niente da suonare» è quasi sempre.

Restano 41% di macchina per l'interfaccia mentre quattro voci suonano, e
**quattro voci a 8 bit veri su STE costano meno di quanto costino due voci a
cinque bit sull'ST** — che è come deve essere, visto che è per quello che
l'STE ha il DMA.

Il DMA è verificato dal banco e non solo dai numeri di costo: registro di
controllo a 3 (avviato, ciclico), registro di modo in mono alla frequenza
giusta, **6260 byte al secondo misurati** sul contatore di frame contro 6258
dichiarati, campioni diversi da zero nel buffer, distanza fra scrittura e
lettura mai scesa sotto 676 campioni su 768. E il suono registrato
dall'uscita audio ha la riga più forte dello spettro a **219 Hz** contro i
220 del campione di prova, con un'ampiezza due volte e mezzo quella dello
YM: sono 8 bit veri contro tre registri di volume.

Con `-DMT_STEDMA=0` si torna allo YM anche su STE, che è l'unico modo di
avere esattamente lo stesso suono su tutte le macchine.

### Verificato: anche su un Falcon emulato, e lì è un'altra storia

Il Falcon ha gli stessi registri DMA dello STE e il programma lo riconosce
dal cookie `_MCH`, quindi sembrava gratis. Non lo era: il banco passava tutti
i controlli — registro di controllo a 3, contatore di frame che avanza,
buffer pieno di campioni diversi da zero — e **dall'uscita audio usciva
silenzio**.

In mezzo fra il DMA e il convertitore, sul Falcon, c'è la *matrice di
commutazione*, che sull'ST e sull'STE non esiste. Letta come la lascia
EmuTOS: `$FF8932`, il registro delle destinazioni, era a **zero**. Nessuna
sorgente collegata a niente, e i campioni non arrivavano da nessuna parte.

Il collegamento si chiede all'XBIOS — `Devconnect(DMAPLAY, DAC, CLK25M,
CLK8K, 0)` — e non scrivendo a mano nella matrice: la codifica dei bit cambia
fra le revisioni, e sbagliarla vuol dire mandare il suono dentro il DSP o
dentro l'ingresso di registrazione. Due numeri che l'intestazione
`<mint/falcon.h>` ha risparmiato: il clock interno è `CLK25M = 0` e non 1
(1 è il clock *esterno*), e il gradino da 6146 Hz è marcato «invalid for
CODEC». Il più lento buono è 8195 Hz, e per quello sul Falcon si va a 8195
invece che a 6258.

Con quel collegamento il Falcon suona: **8165 byte al secondo misurati**
contro 8195 dichiarati, e la riga più forte dello spettro a 219 Hz. Costa
poco, perché un 68030 a 16 MHz non è un 68000 a 8:

| | ST | STE | Falcon |
|---|---|---|---|
| motore | YM2149 | DMA 8 bit | DMA 8 bit |
| frequenza | 4800 Hz | 6258 Hz | 8195 Hz |
| voci | 2 | 4 | 4 |
| rifornimento a riposo | — | 1% | 1% |
| sequencer che suona | 25% | 25% | 4% |
| con tutte le voci | 53% | 59% | 8% |


### Verificato a metà: la registrazione dal CODEC del Falcon

Il percorso è verificato nel meccanismo e non nel contenuto, ed è una
distinzione che conta. Sul Falcon emulato il banco registra mezzo secondo e
ne ricava **4175 campioni contro i 4097 attesi** a 8195 Hz: il DMA cattura
alla frequenza giusta, il buffer circolare si svuota senza perdere pezzi, e
allo stop la riproduzione riparte da sola — registro di controllo di nuovo a
3 e puntatore che avanza.

Quello che entra, però, è silenzio: Hatari è compilato senza PortAudio e un
ingresso audio non ce l'ha. La conversione dei campioni — canale sinistro,
arrotondamento, saturazione, soglia, buffer pieno — non si prova quindi
sull'emulatore ma **sul PC**, perché è codice portabile: sono diciassette dei
1184 controlli di `make test`, con i valori scritti a mano e verificati uno
per uno.

### Non verificato: quello che l'emulatore non emula

- **la porta cartuccia**: Hatari non ha un campionatore ST Replay da emulare,
  quindi su ST e STE la lettura del convertitore (§8) è l'unico percorso
  hardware mai eseguito
- **il segnale che entra nel CODEC del Falcon**: il meccanismo è provato, il
  contenuto no (vedi sopra)
- **uno strumento MIDI vero**: l'ACIA 6850 è emulata e i byte sono stati
  verificati uno per uno in uscita e in ingresso, ma dall'altra parte del cavo
  c'era un file, non una tastiera
- **una volta, un byte perso in ingresso**: al primo giro di quattro, il primo
  status byte della sequenza non è mai comparso nel buffer di TOS, e il
  programma ha fatto la cosa giusta — ha scartato i byte di dati rimasti senza
  status. Nei tre giri successivi, con il registratore dei byte grezzi
  acceso, sono arrivati tutti e 14: non è stato riprodotto, e non si sa se
  fosse la linea seriale emulata o l'avvio della porta

E soprattutto: **nessuna di queste prove è stata fatta su un Atari vero.**
Un emulatore è un modello, per quanto accurato; i tempi della MFP e del bus
video di Hatari sono fedeli ma non sono ferro.

---

## 6. Compilazione

### Sul PC: test e verifica (funziona subito)

```bash
make test
```

```bash
make lint
```

### Per Atari ST

Serve il cross-compilatore FreeMiNT con `gemlib`. Su Ubuntu e derivate:

```bash
sudo add-apt-repository ppa:vriviere/ppa && sudo apt install cross-mint-essential
```

```bash
make atari
```

Produce `dist/MIDITRAK.PRG`, circa 58 KB. Le opzioni che contano:

- `-m68000` — nessuna istruzione del 68020: gira su un 520ST del 1985
- `-Os` — la dimensione viene prima della velocità
- `-std=gnu89` — C89, ma con le estensioni GNU che gli header di gemlib e
  `osbind.h` pretendono (`static inline`, `__attribute__`). Con `-std=c89`
  puro gemlib non compila: `inline` non è una parola chiave
- `-nostdlib -nostartfiles` — avvio nostro al posto di quello della MiNTLib,
  che vale 113 KB (§4)

### Su un Atari ST emulato

```bash
make emu
```

Serve **Hatari** (`apt install hatari`) e una ROM **EmuTOS** da 512 KB, che è
software libero: <https://emutos.sourceforge.io>, file `emutos-512k-*.zip`.
Le ROM TOS originali sono coperte da copyright e non servono.

```bash
TOSROM=/percorso/etos512it.img make emu
```

Avvia il programma su una macchina ST da 512 KB in monocromatico e lascia le
schermate in `build/emu`. Con `SCEN=tutto` fa anche il giro delle viste e del
pannello della memoria. `make debug` produce la stessa cosa con le tracce
sulla console (§5).

### Sentire il brano dimostrativo senza un Atari

```bash
make demowav
```

Costruisce il brano e lo rende in due WAV, uno con la frequenza e le voci
dello STE e uno con quelle dello ST. `dist/demowav` accetta percorso,
frequenza e numero di voci, per provare altre combinazioni.

### Sentire anche le tracce MIDI, con l'emulatore

I campioni escono dall'emulatore come suono; basso, accordi e melodia escono
come **byte MIDI**, e senza uno strumento attaccato non si sentono. Sul PC lo
strumento si può mettere, e allora la demo si sente tutta.

```bash
mkfifo /tmp/midififo
tools/midibridge.py /tmp/midififo TiMidity &
timidity -iA -s 44100 &                       # con il soundfont GM
hatari ... --midi-out /tmp/midififo --midi-in /tmp/midiin
```

Il pezzo che manca, fra Hatari e un sintetizzatore, è che **Hatari su Linux
sa scrivere il MIDI solo dentro un file**: `--midi-out` vuole un nome di
file e ci versa i byte crudi. I sintetizzatori invece parlano la lingua del
sequencer di ALSA. La ricetta che si trova in giro è caricare il modulo
`snd-virmidi`, che crea un `/dev/snd/midiCxDy` su cui Hatari può scrivere —
funziona, ma vuole i permessi di amministratore, e per sentire una canzone
non è il caso.

`tools/midibridge.py` fa lo stesso lavoro **in spazio utente**: apre una
porta del sequencer come qualunque programma musicale, legge i byte dal fifo
e li consegna. La conversione da byte a eventi la fa `snd_midi_event_*` di
libasound, che è la parte da non riscrivere: conosce già il *running status*
e non si perde se in mezzo passa un byte di sistema — cioè i due casi in cui
un parser fatto in casa sbaglia.

Due trappole, trovate mettendolo in piedi:

- `--midi-out` **da solo** non basta: Hatari prova ad aprire anche un
  ingresso, non lo trova e spegne tutto il MIDI, uscita compresa. Serve un
  `--midi-in` qualsiasi, anche un fifo che non scrive nessuno.
- il fifo il ponte lo apre in **lettura e scrittura**: aperto in sola
  lettura, la `open` resterebbe ferma finché non arriva uno scrittore, e
  alla chiusura dell'emulatore arriverebbe la fine del file. Così invece il
  ponte sopravvive a un riavvio di Hatari.

Provato: `aseqdump` all'altro capo legge le note giuste, e registrando
l'uscita audio del PC mentre la demo suona si trovano **97 note su tre
canali** (27 basso, 42 accordi, 28 melodia, 97 spegnimenti: nessuna rimasta
accesa) con i program change 33, 4 e 81, sopra la batteria che arriva
dall'Atari.

### Il dischetto da 720 KB

```bash
make floppy         # build/STMIDITRAK.ST  (737280 byte, immagine grezza)
                    # build/STMIDITRAK.MSA (65 KB, la stessa compressa)
```

`tools/mkfloppy.py` costruisce l'immagine di un floppy Atari doppia faccia,
80 tracce, 9 settori: **la geometria che TOS formatta da sé dal 1985**. Il
`.ST` è l'immagine *grezza*, i settori uno dopo l'altro senza intestazione,
che è il formato che leggono Hatari, Steem, SainT e Aranym — e anche l'unico
che si possa riversare su un dischetto vero così com'è:

```bash
dd if=build/STMIDITRAK.ST of=/dev/sdX bs=512 conv=fsync
```

Un lettore da 1,44 MB del PC scrive un dischetto DD da 720 KB senza
accorgersi che non è roba sua; dall'altra parte c'è un ST che lo legge.
Il `.MSA` è la stessa immagine nel formato di Magic Shadow Archiver, per gli
emulatori più vecchi che non vogliono l'immagine grezza: occupa l'8%, perché
650 dei 720 KB sono vuoti.

Dentro ci stanno tre file: `MIDITRAK.PRG`, un `TEST8.WAV` da caricare in uno
slot per provare i campioni, e `LEGGIMI.TXT` in ASCII a 7 bit con i fine riga
CR+LF, che è l'unica cosa che il blocco note del TOS sa leggere.

**Perché scritta a mano invece di chiamare `mformat`.** Nei primi 30 byte il
settore di avvio dell'Atari e quello del DOS coincidono (è la stessa BPB del
DOS 2.0), ma i byte 8–10 sono il **numero di serie** che TOS legge per
accorgersi che hai cambiato dischetto, e le ultime due parole sono una
**somma di controllo**: se la somma di tutte le 256 parole a 16 bit del
settore fa esattamente `0x1234`, TOS considera il settore *eseguibile* e ci
salta dentro all'avvio. Qui non c'è codice di avvio, quindi quel valore va
evitato di proposito — `mkfloppy.py` cambia il numero di serie finché la
somma è un'altra. `mformat` non sa niente di tutto questo.

Il risultato regge tre letture indipendenti: `mdir` di mtools elenca i file,
`fsck.fat -n` non trova un errore nella struttura, e i file riestratti con
`mcopy` sono **byte per byte identici** agli originali. Il `.MSA` lo
ricontrolla lo script stesso: lo ridecodifica e pretende di ritrovare
l'immagine grezza, perché un `.MSA` sbagliato non si vede guardando il file,
si vede quando l'emulatore non parte, cioè quando il dischetto è già in mano
a qualcun altro. E poi, soprattutto, si avvia davvero su un ST emulato: §5.

L'immagine è **riproducibile**: stessi file e stesse date dentro, stessi
byte fuori. Anche
il numero di serie viene dalla data dei file e non dall'orologio, così due
build della stessa versione hanno la stessa somma di controllo.

> **ADF no.** ADF è il formato dell'Amiga: 901120 byte e file system
> AmigaDOS. Su un Atari non si monta e non si avvia. L'equivalente esatto per
> l'ST — immagine grezza, settore per settore, nessuna intestazione — è il
> `.ST`.

### Il collaudo dell'hardware, sull'emulatore

```bash
make collaudo
```

Compila il banco che gira sulla macchina (`make hwtest` da solo fa solo
quello) e fa **nove giri**: `midi`, `ste` e `falcon` (MIDI in uscita e in
ingresso più Timer B sulle tre macchine), `ymwav`, `stewav` e `falcwav` (il
suono registrato in un WAV), `demo` e `demost` (il brano dimostrativo con
l'interfaccia vera, su STE e su ST) e per ultimo `floppy`, che avvia dal
dischetto protetto in scrittura senza disco rigido. Un singolo giro si fa con
`tools/emurun.sh <scenario>`; con `MTCMD=OUT|IN|DMA` si sceglie una sola
prova, e con `TMAX=<secondi>` quanto aspettare prima di chiedere i registri
alla CPU emulata.

Se il tuo toolchain ha `ob_spec` come `long` semplice invece dell'unione di
gemlib, l'unico punto da cambiare è `mk()` in `src/menu.c`.

---

## 7. Uso

### Tasti

| tasto | azione |
|---|---|
| `SPAZIO` | play / stop |
| `RETURN` | torna al localizzatore sinistro |
| `R` | registra (sulla traccia selezionata) |
| `TAB` | alterna vista tracce / vista eventi |
| `↑` `↓` | traccia precedente / successiva |
| `←` `→` | battuta precedente / successiva (nella lista eventi: evento) |
| `M` / `S` | mute / solo della traccia |
| `L` / `C` | loop / metronomo |
| `D` | carica il brano dimostrativo (cancella quello in memoria) |
| `+` / `-` | tempo ±1 BPM |
| `I` / `INSERT` | inserisci evento |
| `E` | modifica l'evento sotto il cursore |
| `BACKSPACE` / `DELETE` | togli l'evento sotto il cursore |
| `F1`…`F10` | tracce, eventi, quantizza, trasponi, parametri, tempo, localizzatori, carica WAV, registra audio, memoria |

Nella vista tracce il clic sulle colonne **M** e **S** commuta mute e solo;
doppio clic apre la lista eventi.

### La prima volta: premi `D`, poi la barra spaziatrice

`D` (o `File → Brano dimostrativo`) carica in memoria otto battute già
pronte, con i campioni della batteria calcolati sul momento, e accende il
loop. La barra spaziatrice le fa partire. Sostituisce quello che c'è in
memoria, chiedendo conferma se non è salvato.

È anche il modo più rapido per rispondere alla domanda «l'audio di questa
macchina funziona?» prima di collegare qualunque cosa: se si sente la
batteria, il motore campioni gira; se uno strumento MIDI attaccato suona
basso, accordi e melodia, funziona anche la presa.

### I localizzatori sono l'intervallo di lavoro

I comandi di editing (taglia, copia, incolla, cancella, quantizza, trasponi,
velocity, durata) agiscono fra il **localizzatore sinistro e destro**, come su
Cubase. Se i localizzatori coincidono, agiscono su tutta la traccia.
Si impostano da *Opzioni → Localizzatori* (`F7`) e sono anche gli estremi del
loop.

### Formati di file

- `.MTS` — brano nativo. I campioni **non** sono dentro: il file annota il
  nome dei WAV usati, così un brano resta di poche decine di KB invece di
  centinaia. Attenzione: il nome viene scritto e riletto, ma **il
  ricaricamento automatico dei WAV non è ancora implementato** — dopo aver
  aperto un brano i campioni vanno ricaricati a mano con `F8` (§9).
- `.MID` — Standard MIDI File formato 0, 1 e 2 in lettura, formato 1 in
  scrittura, divisione 96.
- `.WAV` — PCM 8/16 bit, mono/stereo in lettura; 8 bit mono in scrittura.

---

## 8. Registrazione audio: leggere prima di provare

**L'Atari ST (520/1040) e anche lo STE non hanno ingresso audio.** Lo YM2149 e
il DMA dello STE sanno soltanto suonare. Non è una limitazione del programma:
non c'è il convertitore.

Per registrare serve un **campionatore 8 bit sulla porta cartuccia** — ST
Replay, Master Sound, ProSound e simili. Leggendo un byte dallo spazio della
cartuccia si ottiene il valore corrente del convertitore. Indirizzo e polarità
cambiano da marca a marca, quindi sono configurabili da *Campioni → Porta
campionatore*; il valore iniziale è `0xFA0000` con polarità unipolare.

Non esiste un modo affidabile di *accorgersi* che la cartuccia c'è: non ha
registri di identificazione e una lettura da uno spazio vuoto restituisce
valori casuali o `0xFF`. Per questo il pannello di registrazione mostra un
**misuratore di livello**: è lui a dire subito se sta arrivando segnale vero.

Sul **Falcon** la cartuccia non serve: c'è un CODEC a 16 bit vero, e il
programma lo usa. Funziona in modo completamente diverso, perché lì a
catturare è il DMA: riempie da solo un buffer circolare da mezzo secondo
mentre la CPU fa altro, e il primo piano lo svuota ogni decimo di secondo
convertendo in 8 bit mono. Dei sedici bit si tiene il canale sinistro e si
**arrotonda** invece di troncare — il byte basso dice da che parte sta il
campione fra i due valori a 8 bit vicini, e tenerne conto costa un confronto.
Non diventa un campione a 16 bit, perché gli slot sono a 8 bit per
costruzione, ma è mezzo bit di rumore di quantizzazione in meno, gratis.

C'è un prezzo, e viene dal ferro: sul Falcon il DMA è uno solo e il registro
del modo pure, quindi **non si può suonare in 8 bit mono e registrare in 16
bit stereo nello stesso momento**. Mentre si registra la riproduzione si
ferma, e allo stop torna da sola com'era. Sull'ST e sullo STE questo non
succede, perché la porta cartuccia con l'uscita audio non c'entra niente.

Sulle macchine senza CODEC il campione arriva dallo stesso Timer B che fa il replay — una sola sorgente di
clock, nessun problema di sincronia — e finisce in una corsa contigua di
blocchi del pool, cioè nello stesso formato di un campione caricato da WAV.
Conseguenza utile: a fine registrazione il buffer non viene copiato nello slot,
gli viene **consegnato**. Su 512 KB una copia da 100 KB non costerebbe solo
tempo, richiederebbe il doppio della memoria per un istante.

La registrazione parte **su soglia**: si arma e scatta quando il segnale supera
il livello scelto, così non si spreca memoria su mezzo secondo di silenzio
iniziale. Alla fine il silenzio in testa e in coda viene tagliato con una
`memmove` dentro lo stesso buffer, senza memoria aggiuntiva.

---

## 9. Limiti noti

- Niente *piano roll* grafico: l'editor di eventi è numerico. Una griglia
  grafica vorrebbe una bitmap di lavoro e il ridisegno continuo, cioè decine di
  KB e tempo di CPU che su un 8 MHz servono alla sequenza.
- La divisione SMPTE nei file MIDI non è gestita (viene rifiutata con un
  messaggio chiaro, non ignorata).
- I messaggi SysEx vengono saltati in importazione e non vengono esportati.
- Il contatore di battute assume il metro costante; i cambi di metro suonano
  ma la posizione visualizzata li ignora.
- Un evento per tick per traccia sotto il cursore: se più eventi condividono lo
  stesso tick, i comandi su evento agiscono sul primo.
- Su ST le voci di campione sono 2, su STE/Falcon sono 4 (il limite è la CPU,
  non la memoria). L'interrupt dello YM conosce a memoria che sono due:
  cambiarne il numero vuol dire mettere mano a `src/tbisr.S`. Il mixer del
  DMA invece le voci le conta a tempo di esecuzione.
- Su ST i campioni vanno a 4800 Hz e costano il 53% della macchina **mentre
  suonano** (§3.7). Non è un difetto da correggere, è quanto costa un
  convertitore fatto di tre registri di volume su un 68000 a 8 MHz.
- Su STE il DMA va a 6258 Hz, la più bassa delle quattro frequenze che sa
  fare, perché quattro voci a 12517 Hz costerebbero più del doppio e non ci
  starebbero (§5). Con `-DMT_DMARATE=0..3` si sceglie 6258, 12517, 25033 o
  50066 Hz, accettando che a salire resti sempre meno macchina; con
  `-DMT_STEDMA=0` si torna allo YM su tutte le macchine.
- Sul Falcon la frequenza è 8195 Hz e non si può scendere: i gradini più
  lenti del suo clock sono marcati non validi per il convertitore. Il DSP non
  è usato. Il CODEC a 16 bit invece sì, ma solo in ingresso: in uscita si
  suona in 8 bit mono come sulle altre macchine, perché i campioni negli slot
  sono a 8 bit.
- Sul Falcon non si può registrare mentre i campioni suonano: il DMA e il
  registro del modo sono condivisi fra ingresso e uscita (§8).
- Aprendo un `.MTS` **i campioni non si ricaricano da soli**: il file annota
  il nome dei WAV usati (e il programma lo rilegge), ma il caricamento
  automatico dalla cartella del brano non è implementato. Vanno ricaricati a
  mano con `F8`. Il brano dimostrativo non ne soffre, perché i suoi quattro
  suoni se li calcola.
- La mappa nota→slot non viene salvata nel `.MTS`: riparte da quella standard
  (do2…sol2 → slot 0…7) a ogni avvio, e il brano dimostrativo se la imposta
  da sé.
- Un salto di loop costa O(eventi prima del punto di loop) la prima volta,
  poi i cursori restano in cache e il salto diventa una copia di 32 strutture.

---

## 10. Mappa dei file

| file | righe | contenuto |
|---|---|---|
| `src/mt.h` | 189 | tipi, costanti, strutture, budget |
| `src/crt0.S` | 62 | avvio del programma, al posto di quello della MiNTLib |
| `src/minilib.c` | 112 | le sei funzioni di libreria che servono davvero |
| `src/tbisr.S` | 124 | **l'interrupt dei campioni sullo YM**, in assembly |
| `src/dmamix.S` | 152 | **il mixer del DMA dello STE**, in assembly |
| `src/pool.c` | 128 | arena unica, allocatore a bitmap |
| `src/song.c` | 393 | modello dati: catene di blocchi, inserimento, scansione |
| `src/edit.c` | 256 | quantizza, trasponi, velocity, durata, appunti |
| `src/play.c` | 422 | clock esatto, emissione eventi, loop, registrazione MIDI |
| `src/clock.c` | 126 | Timer A dell'MFP (e pompa software per i test) |
| `src/midi.c` | 169 | ACIA 6850, running status, code in/out |
| `src/audio.c` | 933 | slot, voci, tabelle YM2149 e volumi, DMA di STE e Falcon |
| `src/arec.c` | 346 | registrazione: cartuccia su ST e STE, CODEC sul Falcon |
| `src/wav.c` | 160 | lettura e scrittura WAV, conversione |
| `src/smf.c` | 510 | Standard MIDI File, lettura e scrittura |
| `src/sfile.c` | 213 | formato nativo `.MTS` |
| `src/demo.c` | 381 | **il brano dimostrativo**: pattern, note e i quattro suoni calcolati |
| `src/fio.c` | 33 | GEMDOS su Atari, POSIX sul PC |
| `src/str.c` | 115 | formattazione senza stdio |
| `src/dbg.c` `src/dbg.h` | 97 | tracce sulla console, misura del costo degli interrupt |
| `src/menu.c` | 200 | albero di menu AES costruito a mano |
| `src/gemui.c` | 690 | finestra, viste, pannelli, riga informazioni |
| `src/main.c` | 1087 | avvio, comandi, ciclo degli eventi |
| `host/test.c` | 1494 | 1184 controlli automatici |
| `host/gemshim.*` | 241 | AES/VDI simulati, per compilare e provare sul PC |
| `tools/emurun.sh` | 358 | avvia ST, STE o Falcon emulato; schermate, byte MIDI, suono |
| `tools/mtest.c` | 691 | **il banco di prova che gira sulla macchina**: ACIA, Timer B, DMA, CODEC |
| `tools/mididec.py` | 135 | confronta byte per byte il MIDI uscito dall'ACIA |
| `tools/midifeed.py` | 43 | versa nel MIDI in ingresso una sequenza decisa in anticipo |
| `tools/midisum.py` | 105 | conta le note uscite dalla presa e le note rimaste accese |
| `tools/demowav.c` | 79 | rende il brano dimostrativo in un WAV, sul PC |
| `tools/wavstat.py` | 139 | misura il suono registrato: ampiezza, durata, nota |
| `tools/mkwav.py` | 29 | genera il campione WAV che usa il banco |
| `tools/midibridge.py` | 140 | porta il MIDI dell'Atari emulato in un sintetizzatore del PC, senza root |
| `tools/mkfloppy.py` | 300 | **costruisce il dischetto**: FAT12, settore di avvio Atari, `.ST` e `.MSA` |
| `disco/LEGGIMI.TXT` | 53 | il leggimi che sta sul dischetto, ASCII a 7 bit e CR+LF |
| `guida/index.html` | — | la guida d'uso illustrata, con lo schema dei collegamenti |
| `index.html` | — | la radice del sito: manda a `guida/` |

---

## 11. Licenza

**GNU General Public License, versione 3** (vedi [`LICENSE`](LICENSE)).

```
MIDITRAK ST - sequencer MIDI multitraccia con campioni per Atari ST
Copyright (C) 2026 fabionet

Questo programma è software libero: puoi ridistribuirlo e/o modificarlo
secondo i termini della GNU General Public License come pubblicata dalla
Free Software Foundation, nella versione 3 della Licenza o (a tua scelta)
in una qualsiasi versione successiva.

Questo programma è distribuito nella speranza che sia utile, ma SENZA
ALCUNA GARANZIA, nemmeno la garanzia implicita di COMMERCIABILITÀ o di
IDONEITÀ A UNO SCOPO PARTICOLARE. Vedi la GNU General Public License per
i dettagli.

Insieme a questo programma dovresti aver ricevuto una copia della GNU
General Public License. In caso contrario: <https://www.gnu.org/licenses/>.
```

Che cosa vuol dire in pratica: puoi usarlo, studiarlo, modificarlo e
ridistribuirlo, anche a pagamento. Se distribuisci una versione modificata,
devi distribuire anche il sorgente con la stessa licenza.

Due cose che **non** sono in questo repository e hanno padroni diversi:

- **EmuTOS**, che serve per far girare gli scenari dell'emulatore, è software
  libero ma sta per conto suo: <https://emutos.sourceforge.io>
- le **ROM TOS originali** di Atari sono coperte da copyright e qui non
  servono: il collaudo gira tutto su EmuTOS.
