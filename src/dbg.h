/* dbg.h - tracce sulla console, solo per la prova sull'emulatore.
 *
 * Senza -DMTDEBUG non resta nulla nel programma: ne' codice ne' stringhe.
 * Con -DMTDEBUG ogni traccia esce da Cconws, cioe' dalla console del BIOS,
 * che Hatari sa intercettare (--conout 2) e riversare sul terminale del PC.
 * E' l'unico modo per vedere "dove e' arrivato" un programma GEM che non
 * puo' scrivere a video, perche' il video e' la sua interfaccia.
 */
#ifndef MT_DBG_H
#define MT_DBG_H

#ifdef MTDEBUG
#ifdef ATARI

#include <osbind.h>

void dbg_s(const char *s);
void dbg_n(const char *s, long v);

/* Quanto lavoro riesce a fare il programma principale in mezzo secondo.
 * Si misura prima con gli interrupt spenti e poi accesi: il rapporto dice
 * quanta CPU si e' presa l'interrupt. E' l'unico numero che conta quando
 * si decide una frequenza di campionamento su una macchina a 8 MHz. */
long dbg_bench(void);

#define DBG(s)      dbg_s(s)
#define DBGN(s, v)  dbg_n((s), (long)(v))

#else  /* prova sul PC: le tracce vanno su stderr */
#include <stdio.h>
#define DBG(s)      fprintf(stderr, "%s\n", (s))
#define DBGN(s, v)  fprintf(stderr, "%s %ld\n", (s), (long)(v))
#define dbg_bench() 0L
#endif

#else  /* niente MTDEBUG: spariscono del tutto */
#define DBG(s)
#define DBGN(s, v)
#endif

#endif
