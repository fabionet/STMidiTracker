/*  midi.c - trasmissione e ricezione MIDI sull'ACIA 6850 dell'Atari ST.
 *
 *  USCITA. Il primo piano non tocca mai l'hardware: accoda i byte in un
 *  anello e l'interrupt del Timer A li versa nell'ACIA quando il registro
 *  di trasmissione e' libero. Cosi' un accordo di 10 note non blocca la
 *  GUI per 3 ms (a 31250 baud un byte costa 320 us) e la temporizzazione
 *  resta nelle mani dell'interrupt.
 *
 *  RUNNING STATUS. Se lo status byte e' uguale al precedente non viene
 *  ritrasmesso: su una sequenza di note dello stesso canale si risparmia
 *  un terzo della banda, che e' la risorsa piu' scarsa del MIDI.
 *
 *  INGRESSO. Non intercettiamo il vettore della tastiera/MIDI (e' condiviso
 *  con l'IKBD e sbagliarlo blocca la macchina): leggiamo il buffer che TOS
 *  riempie da se' (Iorec(2)) dall'interno dell'interrupt del Timer A, e
 *  marchiamo ogni byte col tick corrente. L'errore di marcatura e' al
 *  massimo un periodo di Timer A (0,42 ms a 2400 Hz), sotto la soglia
 *  percepibile e sotto la risoluzione di un tick a 120 BPM (5,2 ms).
 */
#include "midi.h"
#include <string.h>

#ifdef ATARI
#include <osbind.h>
#define ACIA_CTRL  (*(volatile u8 *)0xFFFFFC04L)
#define ACIA_DATA  (*(volatile u8 *)0xFFFFFC06L)
#define ACIA_RDRF  0x01
#define ACIA_TDRE  0x02
/* struttura IOREC restituita da Iorec() */
typedef struct {
    char *ibuf;
    short ibufsiz, ibufhd, ibuftl, ibuflow, ibufhi;
} IOREC;
static IOREC *g_mrec;
#endif

static u8  g_txq[MIDI_TXQ];
static volatile u16 g_txhd, g_txtl;
static u8  g_rxb[MIDI_RXQ];
static u32 g_rxt[MIDI_RXQ];
static volatile u16 g_rxhd, g_rxtl;
static u8  g_laststat;

#ifdef MTDEBUG
/* I primi byte arrivati dall'ingresso, nell'ordine in cui li ha visti
 * questo programma leggendo il buffer di TOS. Serve a sapere da che parte
 * sta un byte che manca: se non e' qui si e' perso prima di noi (nell'ACIA
 * o nel buffer di TOS), se c'e' si e' perso dopo, nella ricostruzione dei
 * messaggi. Lo guarda il banco di prova, tools/mtest.c. */
u8  mt_rxlog[48];
u16 mt_rxlogn;
#endif

#ifdef HOST
static MidiHook g_hook;
void midi_set_hook(MidiHook h) { g_hook = h; }
#endif

void midi_init(void)
{
    g_txhd = g_txtl = g_rxhd = g_rxtl = 0;
    g_laststat = 0;
#ifdef ATARI
    g_mrec = (IOREC *)Iorec(2);          /* 2 = MIDI */
#endif
}

void midi_clear_rs(void) { g_laststat = 0; }

int midi_tx(u8 b)
{
    u16 n = (u16)((g_txhd + 1) & (MIDI_TXQ - 1));
    if (n == g_txtl) return 0;           /* piena: byte scartato */
    g_txq[g_txhd] = b;
    g_txhd = n;
    return 1;
}

u32 midi_tx_pending(void)
{
    return (u32)((g_txhd - g_txtl) & (MIDI_TXQ - 1));
}

void midi_raw(u8 st, u8 d1, u8 d2, int nbytes)
{
    midi_tx(st);
    if (nbytes > 1) midi_tx(d1);
    if (nbytes > 2) midi_tx(d2);
    g_laststat = (st < 0xF0) ? st : 0;
}

void midi_msg(u8 st, u8 d1, u8 d2, int nbytes)
{
    if (st != g_laststat || st >= 0xF0) {
        midi_tx(st);
        g_laststat = (st < 0xF0) ? st : 0;
    }
    if (nbytes > 1) midi_tx(d1);
    if (nbytes > 2) midi_tx(d2);
}

void midi_panic(void)
{
    int c;
    midi_clear_rs();
    for (c = 0; c < 16; c++) {
        midi_raw((u8)(0xB0 | c), 123, 0, 3);   /* all notes off  */
        midi_raw((u8)(0xB0 | c), 121, 0, 3);   /* reset controllers */
    }
    midi_clear_rs();
}

/* ------------------------------------------------- servizio interrupt */

void midi_service(u32 tick)
{
#ifdef ATARI
    /* 1) travaso in uscita finche' l'ACIA accetta */
    while (g_txtl != g_txhd && (ACIA_CTRL & ACIA_TDRE)) {
        ACIA_DATA = g_txq[g_txtl];
        g_txtl = (u16)((g_txtl + 1) & (MIDI_TXQ - 1));
    }
    /* 2) prelievo dal buffer di TOS, con marca temporale */
    if (g_mrec) {
        while (g_mrec->ibufhd != g_mrec->ibuftl) {
            u16 n;
            short h = (short)(g_mrec->ibufhd + 1);
            if (h >= g_mrec->ibufsiz) h = 0;
            g_mrec->ibufhd = h;
#ifdef MTDEBUG
            if (mt_rxlogn < 48u) mt_rxlog[mt_rxlogn++] = (u8)g_mrec->ibuf[h];
#endif
            n = (u16)((g_rxhd + 1) & (MIDI_RXQ - 1));
            if (n == g_rxtl) break;                 /* coda piena */
            g_rxb[g_rxhd] = (u8)g_mrec->ibuf[h];
            g_rxt[g_rxhd] = tick;
            g_rxhd = n;
        }
    }
#else
    (void)tick;
    while (g_txtl != g_txhd) {
# ifdef HOST
        if (g_hook) g_hook(g_txq[g_txtl]);
# endif
        g_txtl = (u16)((g_txtl + 1) & (MIDI_TXQ - 1));
    }
#endif
}

int midi_rx_get(u8 *b, u32 *tick)
{
    if (g_rxtl == g_rxhd) return 0;
    *b = g_rxb[g_rxtl];
    if (tick) *tick = g_rxt[g_rxtl];
    g_rxtl = (u16)((g_rxtl + 1) & (MIDI_RXQ - 1));
    return 1;
}

#ifdef HOST
void midi_rx_push(u8 b, u32 tick)
{
    u16 n = (u16)((g_rxhd + 1) & (MIDI_RXQ - 1));
    if (n == g_rxtl) return;
    g_rxb[g_rxhd] = b;
    g_rxt[g_rxhd] = tick;
    g_rxhd = n;
}
#endif
