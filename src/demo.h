/*  demo.h - il brano dimostrativo, costruito in memoria.
 *
 *  Non e' un file da distribuire accanto al programma: il brano e i suoi
 *  quattro suoni percussivi si CALCOLANO quando serve (vedi demo.c).
 */
#ifndef DEMO_H
#define DEMO_H
#include "mt.h"

/* Svuota il brano, ne costruisce uno dimostrativo di 8 battute e prepara
 * i campioni della batteria negli slot 0-3, rimettendo a posto anche la
 * mappa nota->slot. Torna 1 se e' andata, 0 se la memoria si e' esaurita
 * per strada: in quel caso resta in memoria la parte di brano che c'era
 * entrata, che e' piu' onesto che cancellare tutto senza spiegazioni, e
 * chi chiama lo dice all'utente. */
int demo_make(Song *s);

/* Quanti campioni ha davvero preparato l'ultima demo_make(): 4 se c'era
 * memoria per tutti. Serve all'interfaccia per dirlo all'utente. */
int demo_slots(void);

/* Battute del brano dimostrativo. */
u32 demo_bars(void);
#endif
