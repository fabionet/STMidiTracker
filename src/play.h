/*  play.h - motore di riproduzione e registrazione. */
#ifndef PLAY_H
#define PLAY_H
#include "mt.h"

/* Frequenza dell'interrupt che fa andare avanti il sequencer.
 *
 * Non e' la risoluzione della musica (quella e' MT_PPQN): e' quante volte al
 * secondo il programma si sveglia per guardare se c'e' un tick da suonare.
 * Piu' e' alta, meno sbava il MIDI; ma ogni interrupt e' tempo tolto
 * all'interfaccia. Misurato su ST emulato: circa il 15% della macchina per
 * ogni kHz. A 1200 Hz lo sbavamento massimo e' 0,83 ms - sotto la soglia
 * in cui un orecchio umano sente qualcosa - e il costo e' il 18%.
 * A 300 BPM con 96 impulsi per nota ci sono 480 tick al secondo, quindi
 * 1200 Hz lascia comunque due interrupt e mezzo per tick. */
#ifndef PLAY_HZ
#define PLAY_HZ     1200
#endif

#define PS_STOP     0
#define PS_PLAY     1
#define PS_REC      2

typedef struct {
    u32 at;                     /* tick in cui va spenta        */
    u8  st;                     /* status (0x90|canale)         */
    u8  note;
    u8  rsv1, rsv2;
} PendOff;

typedef struct {
    u8      state;
    u8      solo;               /* almeno una traccia in solo   */
    u8      loopvalid;          /* cursori di loop in cache     */
    u8      noff;
    u32     tick;
    u32     acc, num, den;      /* clock a numeratore esatto    */
    u16     tempo16;
    u16     hz;
    u16     click_ctr;
    u16     click_beat;
    TrkIter cur[MT_TRACKS];
    TrkIter loopcur[MT_TRACKS];
    u8      live[MT_TRACKS];
    u8      looplive[MT_TRACKS];
    PendOff off[MT_MAXNOFF];
    u32     rec_notes;          /* note registrate nell'ultima passata */
} Player;

void play_init(Player *p, Song *s, u16 hz);
void play_set_tempo(Player *p, Song *s, u16 tempo16);
void play_locate(Player *p, Song *s, u32 tick);
void play_start(Player *p, Song *s, int rec);
void play_stop(Player *p, Song *s);
void play_service(Player *p, Song *s);     /* dall'interrupt, a hz Hz */
void play_all_off(Player *p);
void play_refresh(Player *p, Song *s);     /* dopo un editing */
u32  play_bar(Player *p, Song *s, u32 tick, u16 *beat, u16 *tk);

void play_lock(void);
void play_unlock(void);

void rec_reset(void);
u32  rec_drain(Player *p, Song *s);        /* dal primo piano */
#endif
