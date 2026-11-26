/*  arec.c - registrazione audio.
 *
 *  Il campione arriva un byte per interrupt dallo stesso Timer B che fa il
 *  replay: una sola sorgente di clock per riproduzione e registrazione,
 *  quindi nessun problema di sincronia e nessun timer in piu' da rubare.
 *
 *  Il buffer di registrazione e' una corsa contigua di blocchi del pool,
 *  esattamente come un campione caricato da WAV. Conseguenza utile: a fine
 *  registrazione il buffer NON viene copiato nello slot, gli viene
 *  CONSEGNATO. Su una macchina da 512 KB una copia da 100 KB non solo
 *  costerebbe tempo, richiederebbe il doppio della memoria per un istante.
 *
 *  La registrazione parte su soglia (si arma, e scatta quando il segnale
 *  supera il livello scelto): su floppy e con 400 KB di RAM non si puo'
 *  buttare memoria su mezzo secondo di silenzio iniziale.
 */
#include "arec.h"
#include "audio.h"
#include "wav.h"
#include "fio.h"
#include <string.h>

#ifdef ATARI
#include <osbind.h>
#include <mint/falcon.h>
#endif

/* --------------------------------------------- il CODEC del Falcon
 *
 * Il Falcon, a differenza dell'ST e dello STE, un ingresso audio ce l'ha
 * davvero: un CODEC a 16 bit. Non si legge un campione alla volta come dal
 * campionatore a cartuccia - ci pensa il DMA, che riempie da solo un
 * buffer circolare mentre la CPU fa altro. Noi lo svuotiamo dal primo
 * piano, convertendo in 8 bit mono, che e' quello che gli slot vogliono.
 *
 * Mezzo secondo di buffer: a 8195 Hz in 16 bit stereo sono 32780 byte al
 * secondo, e il ciclo che svuota gira almeno ogni decimo di secondo. */
#define AR_CAPBYTE  16384u
#define AR_CAPBLK   ((u16)(AR_CAPBYTE / MT_BLOCK))
static u16  g_capblk = MT_NIL;
static s8  *g_capbuf;
static u32  g_caprd;                 /* quanto abbiamo gia' svuotato */
static int  g_codec;                 /* 1 = CODEC del Falcon, 0 = cartuccia */

static u16  g_blk = MT_NIL;
static u16  g_nblk;
static s8  *g_buf;
static u32  g_cap;
static volatile u32 g_len;
/* Lo stato e' una variabile globale, non static: l'interrupt dei campioni
 * deve poterla guardare senza chiamare una funzione. Una jsr+rts a 12 kHz
 * sono 400.000 cicli al secondo buttati su un 68000 che ne ha 8 milioni. */
volatile u8 arec_live;
#define g_state arec_live
static volatile u8  g_peak;
static u8   g_thresh;
static u32  g_port = AR_PORT_DEFAULT;
static u8   g_xor  = 0x80;       /* i convertitori a 8 bit sono unipolari */
static int  g_avail;
static const char *g_why = "non inizializzato";

#ifdef HOST
static AdcHook g_adc;
void arec_set_adc(AdcHook h) { g_adc = h; g_avail = (h != 0);
                               g_why = h ? "" : "nessun convertitore collegato"; }
#endif

void arec_set_port(u32 addr, u8 xorbyte) { g_port = addr; g_xor = xorbyte; }
u32  arec_port(void)     { return g_port; }
int  arec_available(void){ return g_avail; }
const char *arec_why(void) { return g_why; }
int  arec_state(void)    { return g_state; }
u32  arec_len(void)      { return g_len; }
u32  arec_capacity(void) { return g_cap; }
s8  *arec_data(void)     { return g_buf; }

u8 arec_peak(void)
{
    u8 p = g_peak;
    g_peak = 0;                  /* la lettura azzera: e' un VU, non un totale */
    return p;
}

int arec_init(void)
{
    g_state = AR_STOP;
    g_len = 0;
#ifdef ATARI
    /* Non esiste modo sicuro di ACCORGERSI di un campionatore sulla porta
     * cartuccia: non ha registri di identificazione e una lettura da uno
     * spazio vuoto restituisce valori casuali o 0xFF. Quindi si dichiara
     * disponibile e si lascia all'utente la prova del livello: il misuratore
     * nella finestra di registrazione dice subito se c'e' segnale vero.
     * Sul Falcon invece l'ingresso c'e' sul serio, ed e' il CODEC: niente
     * cartuccia da comprare. Lo si usa solo se il DMA audio e' acceso,
     * perche' e' quello che si prende in prestito; col motore YM
     * (-DMT_STEDMA=0) anche il Falcon registra dalla cartuccia. */
    g_codec = (audio_machine() == 2 && audio_engine() == 1);
    g_avail = 1;
    g_why = "";
#else
    if (!g_adc) { g_avail = 0; g_why = "nessun convertitore collegato"; }
#endif
    return g_avail;
}

int arec_prepare(u32 maxbytes)
{
    u32 nb;
    arec_free();
    if (!maxbytes) return 0;
    nb = (maxbytes + MT_BLOCK - 1) / MT_BLOCK;
    if (nb > pool_largest_run()) nb = pool_largest_run();
    if (!nb) return 0;
    if (nb > 65000u) nb = 65000u;
    g_blk = pool_alloc((u16)nb);
    if (g_blk == MT_NIL) return 0;
    g_nblk = (u16)nb;
    g_buf = (s8 *)pool_ptr(g_blk);
    g_cap = nb * MT_BLOCK;
    g_len = 0;
    g_peak = 0;
    g_state = AR_STOP;

    if (g_codec) {
        g_capblk = pool_alloc(AR_CAPBLK);
        if (g_capblk == MT_NIL) { arec_free(); return 0; }
        g_capbuf = (s8 *)pool_ptr(g_capblk);
    }
    return 1;
}

void arec_free(void)
{
    arec_stop();
    if (g_blk != MT_NIL) pool_free(g_blk, g_nblk);
    g_blk = MT_NIL;
    g_nblk = 0;
    g_buf = 0;
    g_cap = g_len = 0;
    if (g_capblk != MT_NIL) pool_free(g_capblk, AR_CAPBLK);
    g_capblk = MT_NIL;
    g_capbuf = 0;
    g_caprd = 0;
}

void arec_start(u8 threshold)
{
    if (!g_buf || !g_avail) return;
    g_len = 0;
    g_peak = 0;
    g_thresh = threshold;

#ifdef ATARI
    if (g_codec) {
        /* Prende in prestito il DMA: la riproduzione si ferma, perche' il
         * modo e la matrice sono condivisi. Se non c'e' niente da
         * prendere si ripiega sulla cartuccia. */
        if (!g_capbuf || !audio_rec_prendi()) {
            g_codec = 0;
        } else {
            memset(g_capbuf, 0, AR_CAPBYTE);
            g_caprd = 0;
            Sndstatus(SND_RESET);
            Soundcmd(ADCINPUT, 0);              /* 0 = microfono / linea */
            Devconnect(ADC, DMAREC, CLK25M, CLK8K, 0);
            Setmode(STEREO16);
            Setbuffer(1, (long)g_capbuf, (long)(g_capbuf + AR_CAPBYTE));
            Buffoper(SB_REC_ENA | SB_REC_RPT);
        }
    }
#endif
    g_state = threshold ? AR_ARM : AR_REC;
    audio_wake();              /* l'interrupt si era spento da solo */
}

void arec_stop(void)
{
    if (g_state == AR_STOP) return;
    g_state = AR_STOP;
#ifdef ATARI
    if (g_codec) { Buffoper(0); audio_rec_rendi(); }
#endif
}

int arec_codec(void) { return g_codec; }

/* ------------------------------------------------- dentro l'interrupt */

void arec_service(void)
{
    u8  raw;
    s8  v;
    u8  mag;

    if (g_state != AR_ARM && g_state != AR_REC) return;

#ifdef ATARI
    raw = *(volatile u8 *)g_port;
#else
    raw = g_adc ? g_adc() : 128;
#endif
    v = (s8)(raw ^ g_xor);               /* da unipolare a segnato */

    mag = (u8)((v < 0) ? -(int)v : (int)v);
    if (mag > g_peak) g_peak = mag;

    if (g_state == AR_ARM) {
        if (mag < g_thresh) return;      /* ancora silenzio: non consumiamo RAM */
        g_state = AR_REC;
    }

    g_buf[g_len++] = v;
    if (g_len >= g_cap) g_state = AR_FULL;
}

/* ---------------------------------------- dal CODEC: 16 bit -> 8 bit
 *
 * Converte i frame che lascia il DMA - 16 bit, stereo, byte alto per primo
 * come vuole il 68000 - in quello che vogliono gli slot, cioe' 8 bit mono
 * con segno, e li accoda applicando soglia e picco esattamente come fa
 * arec_service() con il campionatore a cartuccia.
 *
 * Dei sedici bit si tiene il canale sinistro e si ARROTONDA invece di
 * troncare: il byte basso dice da che parte sta il campione fra i due
 * valori a 8 bit vicini, e tenerne conto costa un confronto. Non diventa
 * un campione a 16 bit - gli slot sono a 8 bit per costruzione - ma e'
 * mezzo bit di rumore di quantizzazione in meno, gratis.
 *
 * Sta qui, fuori dalla parte che dipende dalla macchina, apposta: cosi' la
 * provano anche i controlli sul PC, dove un CODEC non c'e'. */
void arec_feed16(const u8 *src, u32 frames)
{
    u32 i;

    if (!g_buf) return;
    for (i = 0; i < frames; i++) {
        int alto  = (int)(s8)src[i * 4u];
        u8  basso = src[i * 4u + 1u];
        int v = alto + ((basso >= 128u) ? 1 : 0);
        u8  mag;

        if (v > 127) v = 127;
        mag = (u8)((v < 0) ? -v : v);
        if (mag > g_peak) g_peak = mag;

        if (g_state == AR_ARM) {
            if (mag < g_thresh) continue;
            g_state = AR_REC;
        } else if (g_state != AR_REC) {
            return;
        }
        g_buf[g_len++] = (s8)v;
        if (g_len >= g_cap) { g_state = AR_FULL; return; }
    }
}

/* Svuota quello che il DMA ha catturato da quando siamo passati di qui.
 * Gira nel primo piano, non in un interrupt: chiama l'XBIOS, e il buffer
 * di mezzo secondo da' tutto il tempo che serve. */
void arec_drain(void)
{
#ifdef ATARI
    SndBufPtr p;
    u32 wr, disp, primo;

    if (!g_codec || !g_capbuf) return;
    if (g_state != AR_ARM && g_state != AR_REC) return;
    if (Buffptr((long)&p) < 0) return;

    wr = (u32)((s8 *)p.record - g_capbuf);
    if (wr >= AR_CAPBYTE) return;            /* non sta scrivendo da noi */
    wr &= ~3u;                               /* al frame intero */
    disp = (wr - g_caprd) & (AR_CAPBYTE - 1u);
    if (!disp) return;

    primo = AR_CAPBYTE - g_caprd;            /* fino alla fine del giro */
    if (primo > disp) primo = disp;
    arec_feed16((const u8 *)(g_capbuf + g_caprd), primo / 4u);
    if (disp > primo) arec_feed16((const u8 *)g_capbuf, (disp - primo) / 4u);
    g_caprd = (g_caprd + disp) & (AR_CAPBYTE - 1u);

    if (g_state == AR_FULL) { Buffoper(0); audio_rec_rendi(); }
#endif
}

/* ------------------------------------------------- dopo lo stop */

/* Taglia silenzio all'inizio e alla fine. Ritorna la nuova lunghezza.
 * Lo spostamento in avanti e' una memmove dentro lo stesso buffer: non
 * serve memoria aggiuntiva. */
u32 arec_trim(u8 floor_level)
{
    u32 a = 0, b;
    if (!g_buf || !g_len) return 0;
    b = g_len;
    while (a < b) {
        s8 v = g_buf[a];
        u8 m = (u8)((v < 0) ? -(int)v : (int)v);
        if (m > floor_level) break;
        a++;
    }
    while (b > a) {
        s8 v = g_buf[b - 1];
        u8 m = (u8)((v < 0) ? -(int)v : (int)v);
        if (m > floor_level) break;
        b--;
    }
    if (a > 0 && b > a) memmove(g_buf, g_buf + a, b - a);
    g_len = (b > a) ? (b - a) : 0;
    return g_len;
}

/* Consegna il buffer allo slot: nessuna copia, passa la proprieta' dei
 * blocchi. I blocchi eccedenti tornano al pool. */
int arec_to_slot(int slot, u32 rate)
{
    Slot *sl = audio_slot(slot);
    u32 used;

    if (!sl || g_blk == MT_NIL || !g_len) return 0;
    audio_unload(slot);

    used = (g_len + MT_BLOCK - 1) / MT_BLOCK;
    if (used < g_nblk) pool_free((u16)(g_blk + used), (u16)(g_nblk - used));

    sl->block = g_blk;
    sl->nblk  = (u16)used;
    sl->len   = g_len;
    sl->rate  = rate;
    sl->root  = 60;
    sl->vol   = 100;
    sl->loop  = 0;
    memcpy(sl->name, "REGISTRATO", 11);

    g_blk = MT_NIL;              /* la proprieta' e' passata allo slot */
    g_nblk = 0; g_buf = 0; g_cap = 0; g_len = 0;
    g_state = AR_STOP;
    return 1;
}

int arec_save_wav(const char *path, u32 rate)
{
    if (!g_buf || !g_len) return 0;
    return wav_write8(path, g_buf, g_len, rate);
}
