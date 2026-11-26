/*  audio.h - motore campioni. */
#ifndef AUDIO_H
#define AUDIO_H
#include "mt.h"

#define AU_VOICES   4           /* voci mixate (STE/Falcon); 1-2 su ST   */
#define AU_NOSLOT   0xFF

/* informazioni su uno slot campione */
typedef struct {
    u16  block;                 /* primo blocco nel pool, MT_NIL = vuoto */
    u16  nblk;                  /* blocchi occupati                      */
    u32  len;                   /* byte utili (campioni a 8 bit)         */
    u32  rate;                  /* frequenza originale del file          */
    u8   root;                  /* nota di riferimento                   */
    u8   vol;                   /* 0..127                                */
    u8   loop;                  /* 1 = ciclico                           */
    u8   rsv;
    char name[14];
} Slot;

int   audio_init(u16 rate);
void  audio_exit(void);
u16   audio_rate(void);
int   audio_machine(void);              /* 0 = ST, 1 = STE/MegaSTE, 2 = Falcon */
int   audio_engine(void);                /* 0 = YM a interrupt, 1 = DMA     */
const char *audio_machine_name(void);

Slot *audio_slot(int i);
int   audio_load(int slot, const char *path, u16 target_rate);
/* Prepara uno slot vuoto, alla frequenza del motore, e ne restituisce il
 * buffer perche' qualcuno lo riempia: lo usa il brano dimostrativo, che i
 * suoi quattro suoni se li calcola invece di leggerli da un file. Torna 0
 * se la memoria non basta. */
s8   *audio_slot_make(int slot, u32 len, const char *name);
void  audio_unload(int slot);
u32   audio_bytes_used(void);

/* Chiede che l'interrupt dei campioni torni acceso: si spegne da solo
 * quando non ha niente da fare. E' una sola scrittura di un byte, quindi si
 * puo' chiamare da qualunque parte, anche da dentro un interrupt. Il lavoro
 * vero (toccare i registri della MFP, che e' roba da modo supervisore) lo
 * fa audio_tick(). */
void  audio_wake(void);

/* Da chiamare a ogni colpo del clock del sequencer, cioe' da dentro
 * l'interrupt del Timer A, che gira gia' in modo supervisore. Applica le
 * richieste di audio_wake() e, sulle macchine col DMA, rifornisce il buffer
 * tenendosi avanti al puntatore di lettura. */
void  audio_tick(void);

void  audio_trigger(u8 slot, u8 vel);
void  audio_stop_all(void);
void  audio_service(void);              /* dall'interrupt di replay */

/* Il registratore del Falcon prende in prestito il DMA, perche' la
 * macchina ne ha uno solo e non puo' suonare e registrare in modi diversi.
 * Tornano 0 / non fanno niente dove non serve. */
int   audio_rec_prendi(void);
void  audio_rec_rendi(void);

/* Tabella delle terne di volume dello YM2149: 256 livelli x 3 nibble.
 * Calcolata all'avvio provando le 4096 combinazioni dei tre canali. */
void  audio_ym_build(void);
const u8 *audio_ym_table(void);
u32   audio_ym_sum(int level);

int   audio_note_slot(u8 note);         /* mappa percussiva nota -> slot */
void  audio_set_map(u8 note, u8 slot);

#if defined(MTDEBUG) && defined(ATARI)
/* Finestre sul DMA per il banco di prova sulla macchina (tools/mtest.c).
 * Il buffer e il puntatore di scrittura sono static dentro audio.c, e il
 * banco deve poterli guardare dal primo piano. audio_dbg_probe() legge i
 * registri del DMA, che stanno nella zona di I/O: va chiamata con Supexec. */
long      audio_dbg_probe(void);
void      audio_dbg_fill(int on);
void      audio_dbg_reset(void);
extern u32 mt_dma_calls, mt_dma_samples, mt_dma_full;
extern u32 mt_dma_minahead, mt_dma_maxahead;
u32       audio_dbg_chunk(void);
u32       audio_dbg_ahead(void);
u32       audio_dbg_read(void);
const s8 *audio_dbg_dmabuf(void);
u32       audio_dbg_bufsz(void);
#endif

#ifdef HOST
/* Mixa n campioni nel buffer: sul PC non c'e' hardware da alimentare, ma
 * mix_one() e' il gemello in C di dmamix.S, quindi quello che esce da qui
 * e' quello che esce dal DMA dello STE. Serve per ascoltare la demo senza
 * emulatore e per controllare che i colpi cadano dove dice il foglio. */
u32   audio_render(s8 *dst, u32 n);
/* Quante voci mixare: sul PC si imposta a mano per imitare lo ST, che ne
 * ha due, invece dello STE, che ne ha quattro. */
void  audio_voices(int n);
u32   audio_trig_count(void);
void  audio_trig_reset(void);
int   audio_last_slot(void);
#endif
#endif
