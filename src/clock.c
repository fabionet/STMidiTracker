/*  clock.c - interrupt di sequenza sul Timer A dell'MFP 68901.
 *
 *  Perche' il Timer A: il Timer C e' il clock di sistema a 200 Hz (troppo
 *  grossolano: 5 ms, quanto un tick intero a 120 BPM) e lo usa TOS; il
 *  Timer D e' la baud rate della RS-232; il Timer B serve al replay dei
 *  campioni. Il Timer A e' libero su tutte le macchine ST.
 *
 *  Taratura: clock MFP 2.4576 MHz, prescaler /64, dato 16
 *      2457600 / 64 / 16 = 2400 Hz  ->  417 us di risoluzione
 *  Il costo dell'interrupt a vuoto e' una somma e un confronto; il lavoro
 *  vero (emissione eventi) avviene solo ai passaggi di tick, cioe' 192
 *  volte al secondo a 120 BPM con 96 PPQN.
 */
#include "mt.h"
#include "play.h"
#include "midi.h"

#ifdef ATARI
#include <osbind.h>

#define MFP_IERA  ((volatile u8 *)0xFFFFFA07L)
#define MFP_IMRA  ((volatile u8 *)0xFFFFFA13L)
#define MFP_ISRA  ((volatile u8 *)0xFFFFFA0FL)
#define MFP_TACR  ((volatile u8 *)0xFFFFFA19L)
#define MFP_TADR  ((volatile u8 *)0xFFFFFA1FL)
#define VEC_TIMERA ((volatile void **)0x134L)
#define TA_BIT    0x20

static Player *g_p;
static Song   *g_s;
static void   *g_oldvec;
static u8      g_oldtacr, g_oldtadr, g_oldiera, g_oldimra;
static u16     g_hz;
static int     g_on;

static void __attribute__((interrupt_handler)) ta_isr(void)
{
    *MFP_ISRA = (u8)~TA_BIT;          /* fine servizio sul canale Timer A */
    if (g_p && g_s) play_service(g_p, g_s);
}

/* Le due routine seguenti girano in modo supervisore via Supexec(). */
static long ta_install(void)
{
    g_oldvec  = (void *)*VEC_TIMERA;
    g_oldtacr = *MFP_TACR;
    g_oldtadr = *MFP_TADR;
    g_oldiera = *MFP_IERA;
    g_oldimra = *MFP_IMRA;

    *MFP_TACR  = 0;                   /* timer fermo durante la modifica */
    *MFP_IERA &= (u8)~TA_BIT;
    *VEC_TIMERA = (void *)ta_isr;
    *MFP_TADR  = (u8)(g_hz ? g_hz : 16);
    *MFP_TACR  = 5;                   /* prescaler /64 (delay mode)      */
    *MFP_IERA |= TA_BIT;
    *MFP_IMRA |= TA_BIT;
    return 0;
}

static long ta_remove(void)
{
    *MFP_TACR  = 0;
    *MFP_IERA  = (u8)(g_oldiera & ~TA_BIT);
    *MFP_IMRA  = (u8)(g_oldimra & ~TA_BIT);
    *VEC_TIMERA = g_oldvec;
    *MFP_TACR  = g_oldtacr;
    *MFP_TADR  = g_oldtadr;
    *MFP_IERA  = g_oldiera;
    *MFP_IMRA  = g_oldimra;
    return 0;
}

/* divisore del Timer A per ottenere la frequenza richiesta col prescaler /64 */
static u8 divisor_for(u16 hz)
{
    long d;
    if (!hz) hz = PLAY_HZ;
    d = 2457600L / 64L / (long)hz;
    if (d < 1)   d = 1;
    if (d > 255) d = 255;
    return (u8)d;
}

int clock_start(Player *p, Song *s, u16 hz)
{
    if (g_on) return 1;
    g_p = p; g_s = s;
    g_hz = divisor_for(hz);
    Supexec(ta_install);
    g_on = 1;
    return 1;
}

void clock_stop(void)
{
    if (!g_on) return;
    Supexec(ta_remove);
    g_on = 0;
    g_p = 0; g_s = 0;
}

u16 clock_real_hz(void)
{
    return (u16)(2457600L / 64L / (long)(g_hz ? g_hz : 16));
}

#else   /* ------------------------------------------- versione per host */

static Player *g_p;
static Song   *g_s;

int clock_start(Player *p, Song *s, u16 hz)
{
    g_p = p; g_s = s; (void)hz;
    return 1;
}
void clock_stop(void) { g_p = 0; g_s = 0; }
u16  clock_real_hz(void) { return PLAY_HZ; }

/* pompa software: avanza l'equivalente di n interrupt (usata dai test) */
void clock_pump(u32 n)
{
    while (n-- && g_p && g_s) play_service(g_p, g_s);
}
#endif
