/*  audio.c - motore campioni.
 *
 *  Tre strade, scelte all'avvio in base alla macchina:
 *
 *  ATARI ST (520/1040) - lo YM2149 non ha DMA ne' convertitore: ha tre
 *      registri di volume a 4 bit. Il trucco storico (digi-drum) e'
 *      scrivere il campione nei volumi a frequenza audio. Scrivendo su
 *      TUTTI E TRE i canali e scegliendo la terna migliore si sommano tre
 *      DAC logaritmici e si arriva a circa 5 bit effettivi invece di 4.
 *      La terna per ciascuno dei 256 livelli viene cercata all'avvio
 *      provando le 4096 combinazioni: costa un batter d'occhio una volta
 *      sola e poi l'interrupt fa solo una lettura di tabella.
  *      Costo, MISURATO e non stimato: un interrupt per campione, e con
 *      l'interrupt scritto in assembly (tbisr.S) sono due voci a 4800 Hz
 *      per il 53% di un 68000 a 8 MHz. Si spegne da solo quando non c'e'
 *      niente da suonare.
 *
 *  STE / MEGA STE / FALCON - c'e' il DMA audio a 8 bit veri: quattro voci
 *      mixate a 6258 Hz. Il mixaggio NON sta nell'interrupt del sequencer
 *      ma nel VBL (vedi il commento sopra mt_vbl), e il mixer e' in
 *      assembly (dmamix.S) come quello dello YM. Costo misurato: 59% con
 *      quattro voci che suonano, 1% quando non suona niente.
 *
 *  HOST - nessun suono: conta gli attacchi, per i test.
 */
#include "audio.h"
#include "play.h"
#include "dbg.h"
#include "wav.h"
#include "arec.h"
#include "fio.h"
#include <string.h>

/* ------------------------------------------------------------ comune */

typedef struct {
    s8  *data;
    u32  len;
    u32  pos;          /* 16.16 */
    u32  step;         /* 16.16 */
    const s8 *vt;      /* riga di g_vtab: campione -> campione gia' scalato */
    u8   vol;          /* 0..127 */
    u8   on;
    u8   loop;
    u8   slot;
} Voice;

/* Volume a 8 gradini, 256 valori ciascuno: 2 KB di tabella per non fare
 * nemmeno una moltiplicazione dentro l'interrupt. Sul 68000 una muls costa
 * 70 cicli, e a 8 kHz con due voci sarebbero 1.1 milioni di cicli al
 * secondo, il 14% della macchina buttato in moltiplicazioni. */
#ifdef ATARI
/* tbisr.S conosce questi numeri a memoria: se la struttura cambia, qui si
 * rompe la compilazione invece di rompersi il suono. Solo per l'Atari:
 * sul PC i puntatori sono da 8 byte e la struttura e' per forza diversa. */
MT_SIZECHECK(chk_voice_size, Voice, 24);
typedef char chk_v_data[(__builtin_offsetof(Voice, data) ==  0) ? 1 : -1];
typedef char chk_v_len [(__builtin_offsetof(Voice, len)  ==  4) ? 1 : -1];
typedef char chk_v_pos [(__builtin_offsetof(Voice, pos)  ==  8) ? 1 : -1];
typedef char chk_v_step[(__builtin_offsetof(Voice, step) == 12) ? 1 : -1];
typedef char chk_v_vt  [(__builtin_offsetof(Voice, vt)   == 16) ? 1 : -1];
typedef char chk_v_on  [(__builtin_offsetof(Voice, on)   == 21) ? 1 : -1];
typedef char chk_v_loop[(__builtin_offsetof(Voice, loop) == 22) ? 1 : -1];
#endif

#define AU_VSTEPS 8
static s8 g_vtab[AU_VSTEPS][256];

static void vol_build(void)
{
    int q, i;
    for (q = 0; q < AU_VSTEPS; q++) {
        int gain = q * 16 + 15;                 /* 15..127 */
        for (i = 0; i < 256; i++) {
            int v = (int)(s8)(u8)i;
            g_vtab[q][i] = (s8)((v * gain) / 127);
        }
    }
}

static Slot  g_slot[MT_SLOTS];
/* non static: li legge anche tbisr.S, l'interrupt dei campioni */
Voice g_voice[AU_VOICES];
static u8    g_map[128];
static u16   g_rate = 12500;
static int   g_mach = 0;
/* non static: lo legge anche dmamix.S, il mixer del DMA */
int          g_nvoice = 1;
static int   g_ready = 0;

static const char *g_machname[3] = { "ST", "STE", "Falcon" };
static int g_engine;            /* 0 = YM a interrupt, 1 = DMA a blocchi */

u16  audio_rate(void)    { return g_rate; }
int  audio_machine(void) { return g_mach; }
int  audio_engine(void)  { return g_engine; }
const char *audio_machine_name(void)
{
    static char b[32];
    const char *m = g_machname[g_mach];
    const char *e = g_engine ? " (DMA 8 bit)" : " (YM2149)";
    int i = 0, j;
    for (j = 0; m[j] && i < 30; j++) b[i++] = m[j];
    for (j = 0; e[j] && i < 30; j++) b[i++] = e[j];
    b[i] = 0;
    return b;
}
Slot *audio_slot(int i)  { return (i >= 0 && i < MT_SLOTS) ? &g_slot[i] : 0; }

int audio_note_slot(u8 note) { return (note < 128) ? g_map[note] : AU_NOSLOT; }

void audio_set_map(u8 note, u8 slot)
{
    if (note < 128) g_map[note] = slot;
}

static void map_default(void)
{
    int i;
    for (i = 0; i < 128; i++) g_map[i] = AU_NOSLOT;
    /* mappa percussiva: do2 (36) ... sol2 (43) -> slot 0..7 */
    for (i = 0; i < MT_SLOTS; i++) g_map[36 + i] = (u8)i;
}

u32 audio_bytes_used(void)
{
    int i; u32 n = 0;
    for (i = 0; i < MT_SLOTS; i++)
        if (g_slot[i].block != MT_NIL) n += (u32)g_slot[i].nblk * MT_BLOCK;
    return n;
}

/* --------------------------------------------------- caricamento WAV */

void audio_unload(int sl)
{
    int v;
    Slot *s;
    if (sl < 0 || sl >= MT_SLOTS) return;
    s = &g_slot[sl];
    for (v = 0; v < AU_VOICES; v++)
        if (g_voice[v].on && g_voice[v].slot == (u8)sl) g_voice[v].on = 0;
    if (s->block != MT_NIL) pool_free(s->block, s->nblk);
    memset(s, 0, sizeof(*s));
    s->block = MT_NIL;
    s->vol = 100;
    s->root = 60;
}

int audio_load(int sl, const char *path, u16 target_rate)
{
    WavInfo wi;
    Slot *s;
    int h, rc;
    u32 want, nblk, got, i;
    s8 *dst;

    if (sl < 0 || sl >= MT_SLOTS) return WAV_ENOFILE;
    if (!target_rate) target_rate = g_rate;

    h = fio_open(path);
    if (h < 0) return WAV_ENOFILE;
    rc = wav_probe(h, &wi);
    if (rc != WAV_OK) { fio_close(h); return rc; }

    /* lunghezza attesa dopo la conversione, con un filo di margine */
    want = (u32)(((wi.frames / 64u) * target_rate) / (wi.rate / 64u ? wi.rate / 64u : 1)) + 64u;
    if (want > 4u * 1024u * 1024u) want = 4u * 1024u * 1024u;
    nblk = (want + MT_BLOCK - 1) / MT_BLOCK;
    if (nblk > pool_largest_run()) nblk = pool_largest_run();
    if (nblk == 0) { fio_close(h); return WAV_ENODATA; }
    if (nblk > 65000u) nblk = 65000u;

    audio_unload(sl);
    s = &g_slot[sl];
    s->block = pool_alloc((u16)nblk);
    if (s->block == MT_NIL) { fio_close(h); return WAV_ENODATA; }
    s->nblk = (u16)nblk;

    dst = (s8 *)pool_ptr(s->block);
    got = wav_convert(h, &wi, target_rate, dst, nblk * MT_BLOCK);
    fio_close(h);

    if (!got) { audio_unload(sl); return WAV_ENODATA; }

    /* restituisce i blocchi non usati */
    {
        u32 used = (got + MT_BLOCK - 1) / MT_BLOCK;
        if (used < nblk) {
            pool_free((u16)(s->block + used), (u16)(nblk - used));
            s->nblk = (u16)used;
        }
    }
    s->len  = got;
    s->rate = wi.rate;
    s->root = 60;
    s->vol  = 100;
    s->loop = 0;

    /* nome del file senza percorso, troncato */
    {
        const char *b = path, *q;
        for (q = path; *q; q++) if (*q == '\\' || *q == '/' || *q == ':') b = q + 1;
        for (i = 0; i < sizeof(s->name) - 1 && b[i]; i++) s->name[i] = b[i];
        s->name[i] = 0;
    }
    return WAV_OK;
}

/* ------------------------------------------------------------ voci */

void audio_stop_all(void)
{
    int v;
    for (v = 0; v < AU_VOICES; v++) g_voice[v].on = 0;
}

s8 *audio_slot_make(int sl, u32 len, const char *name)
{
    Slot *s;
    u32 nblk;
    int i;
    s8 *p;

    if (sl < 0 || sl >= MT_SLOTS || !len) return 0;
    nblk = (len + MT_BLOCK - 1) / MT_BLOCK;
    if (nblk > pool_largest_run() || nblk > 65000u) return 0;

    audio_unload(sl);
    s = &g_slot[sl];
    s->block = pool_alloc((u16)nblk);
    if (s->block == MT_NIL) return 0;
    s->nblk = (u16)nblk;
    s->len  = len;
    s->rate = g_rate;
    s->root = 60;
    s->vol  = 100;
    s->loop = 0;
    for (i = 0; i < (int)sizeof(s->name) - 1 && name[i]; i++) s->name[i] = name[i];
    s->name[i] = 0;
    p = (s8 *)pool_ptr(s->block);
    memset(p, 0, nblk * MT_BLOCK);
    return p;
}

void audio_trigger(u8 sl, u8 vel)
{
    int v, pick = -1;
    u32 oldest = 0;
    Slot *s;

    if (sl >= MT_SLOTS) return;
    s = &g_slot[sl];
    if (s->block == MT_NIL || !s->len) return;

    /* voce libera, altrimenti quella piu' avanti nel campione */
    for (v = 0; v < g_nvoice; v++) {
        if (!g_voice[v].on) { pick = v; break; }
        if (g_voice[v].pos >= oldest) { oldest = g_voice[v].pos; pick = v; }
    }
    if (pick < 0) return;

    g_voice[pick].data = (s8 *)pool_ptr(s->block);
    g_voice[pick].len  = s->len;
    g_voice[pick].pos  = 0;
    g_voice[pick].step = 1u << 16;
    g_voice[pick].vol  = (u8)(((u32)vel * s->vol) / 127u);
    g_voice[pick].vt   = g_vtab[g_voice[pick].vol >> 4];
    g_voice[pick].loop = s->loop;
    g_voice[pick].slot = sl;
    g_voice[pick].on   = 1;
    audio_wake();
#ifdef HOST
    { extern u32 au_trig; extern int au_last; au_trig++; au_last = sl; }
#endif
}

/* --- tabella delle terne di volume per lo YM2149 --- */
u8 g_ymtab[256][3];     /* non static: lo legge tbisr.S */

void audio_ym_build(void)
{
    /* ampiezza relativa dei 16 livelli del DAC (circa 3 dB per passo) */
    static const u16 amp[16] = { 0, 6, 9, 13, 18, 25, 35, 50,
                                 71, 100, 141, 200, 283, 400, 566, 1000 };
    static s16 err[256];
    int a, b, c, i;
    u32 sum, lv;

    for (i = 0; i < 256; i++) { err[i] = 32767; g_ymtab[i][0] = g_ymtab[i][1] =
                                g_ymtab[i][2] = 0; }
    for (a = 0; a < 16; a++)
      for (b = a; b < 16; b++)
        for (c = b; c < 16; c++) {
            sum = (u32)amp[a] + amp[b] + amp[c];        /* 0..3000 */
            lv  = (sum * 255u) / 3000u;
            /* errore rispetto al livello ideale di quel bucket */
            {
                s32 ideal = (s32)((lv * 3000u) / 255u);
                s32 e = (s32)sum - ideal;
                if (e < 0) e = -e;
                if (e < err[lv]) {
                    err[lv] = (s16)e;
                    g_ymtab[lv][0] = (u8)a;
                    g_ymtab[lv][1] = (u8)b;
                    g_ymtab[lv][2] = (u8)c;
                }
            }
        }
    /* i livelli rimasti vuoti prendono il precedente (tabella monotona) */
    for (i = 1; i < 256; i++)
        if (err[i] == 32767) {
            g_ymtab[i][0] = g_ymtab[i - 1][0];
            g_ymtab[i][1] = g_ymtab[i - 1][1];
            g_ymtab[i][2] = g_ymtab[i - 1][2];
        }
}


const u8 *audio_ym_table(void)
{
    return &g_ymtab[0][0];
}

/* Somma delle tre ampiezze per un livello: serve a verificare che la
 * tabella sia monotona (se non lo fosse, il suono avrebbe inversioni di
 * fase udibilissime). */
u32 audio_ym_sum(int level)
{
    static const u16 amp[16] = { 0, 6, 9, 13, 18, 25, 35, 50,
                                 71, 100, 141, 200, 283, 400, 566, 1000 };
    if (level < 0 || level > 255) return 0;
    return (u32)amp[g_ymtab[level][0]] + amp[g_ymtab[level][1]] +
           amp[g_ymtab[level][2]];
}

#ifndef ATARI
/* Un campione mixato, -128..127. Sull'Atari questo lavoro lo fa
 * src/dmamix.S, un blocco per volta invece di un campione per volta: il
 * perche' e' scritto li' in cima, con i numeri. Qui resta la versione in
 * C, che e' quella che i 1084 controlli sul PC esercitano, e che resta la
 * descrizione leggibile di che cosa deve fare l'assembly. */
static s32 mix_one(void)
{
    s32 mix = 0;
    int v;
    for (v = 0; v < g_nvoice; v++) {
        Voice *vo = &g_voice[v];
        u32 idx;
        if (!vo->on) continue;
        idx = vo->pos >> 16;
        if (idx >= vo->len) {
            if (vo->loop) { vo->pos = 0; idx = 0; }
            else { vo->on = 0; continue; }
        }
        mix += vo->vt[(u8)vo->data[idx]];
        vo->pos += vo->step;
    }
    if (mix > 127) mix = 127;
    if (mix < -128) mix = -128;
    return mix;
}
#endif

/* ================================================== parte dipendente */
#ifdef ATARI
#include <osbind.h>
#include <mint/falcon.h>        /* Devconnect & c.: la matrice del Falcon */

#define PSG_SEL  (*(volatile u8 *)0xFFFF8800L)
#define PSG_DAT  (*(volatile u8 *)0xFFFF8802L)
#define MFP_IERA ((volatile u8 *)0xFFFFFA07L)
#define MFP_IMRA ((volatile u8 *)0xFFFFFA13L)
#define MFP_ISRA ((volatile u8 *)0xFFFFFA0FL)
#define MFP_TBCR ((volatile u8 *)0xFFFFFA1BL)
#define MFP_TBDR ((volatile u8 *)0xFFFFFA21L)
#define VEC_TIMERB ((volatile void **)0x120L)
/* Divisore del Timer B: la frequenza dei campioni e' 2457600/4/MT_TBDR, e il
 * divisore e' un registro a 8 bit, quindi si va da 2409 a 614400 Hz.
 *
 * La scelta non e' libera: ogni campione costa un interrupt, e l'interrupt e'
 * tempo tolto all'interfaccia. Misurato su ST emulato con questo programma,
 * due voci attive e l'interrupt scritto in assembly (tbisr.S):
 *
 *     MT_TBDR   Hz     CPU per i campioni   totale col sequencer (18%)
 *       196    3134          35%                      53%
 *       128    4800          53%                      71%
 *        98    6269          70%                      88%
 *        77    7979          89%                     107%  -> si pianta
 *
 * Fa 11% di macchina per ogni kHz. 4800 Hz e' il valore di partenza: suona
 * come un campionatore a cartuccia dell'epoca e lascia quasi un terzo della
 * CPU all'interfaccia mentre un colpo di batteria sta suonando. Chi vuole
 * piu' qualita' ricompili con -DMT_TBDR=98 e accetti che il ridisegno
 * singhiozzi durante i campioni.
 *
 * Quando non c'e' niente da suonare l'interrupt si spegne da solo e il
 * costo e' zero: per un sequencer MIDI e' il caso quasi sempre. */
#ifndef MT_TBDR
#define MT_TBDR 128
#endif
#define TB_BIT   0x01

#define DMA_CTRL ((volatile u8 *)0xFFFF8901L)
#define DMA_SH   ((volatile u8 *)0xFFFF8903L)
#define DMA_SM   ((volatile u8 *)0xFFFF8905L)
#define DMA_SL   ((volatile u8 *)0xFFFF8907L)
#define DMA_CH   ((volatile u8 *)0xFFFF8909L)
#define DMA_CM   ((volatile u8 *)0xFFFF890BL)
#define DMA_CL   ((volatile u8 *)0xFFFF890DL)
#define DMA_EH   ((volatile u8 *)0xFFFF890FL)
#define DMA_EM   ((volatile u8 *)0xFFFF8911L)
#define DMA_EL   ((volatile u8 *)0xFFFF8913L)
#define DMA_MODE ((volatile u8 *)0xFFFF8921L)

static u8 g_oldr7, g_oldr8, g_oldr9, g_oldr10;
static void *g_oldtb;
static u8 g_oldtbcr, g_oldtbdr;
static int g_tbon;                  /* il Timer B e' installato             */
volatile u8 mt_tbrun;               /* ...ed e' acceso: lo azzera tbisr.S   */

/* L'interrupt dei campioni sta in tbisr.S: e' uno dei due pezzi di questo
 * programma scritto in assembly, e il perche' e' spiegato li' in cima. */
extern void mt_tb_isr(void);

/* Riaccende l'interrupt: lo chiamano chi fa partire una voce e chi avvia
 * la registrazione. Costa due istruzioni, si puo' chiamare sempre. */
/* I registri della MFP stanno nella zona di I/O, che sull'ST da' bus error
 * se la si tocca in modo utente. Quindi audio_wake() si limita a lasciare un
 * biglietto, e l'interrupt del Timer A - che e' gia' in supervisore - lo
 * raccoglie al colpo successivo: al massimo 1/2400 di secondo dopo. */
static volatile u8 g_tbwant;

void audio_wake(void) { g_tbwant = 1; }

#ifdef MTDEBUG
/* Misura quanto costa davvero l'interrupt: accende due voci su un campione
 * finto che gira all'infinito, cosi' il caso peggiore (tutte le voci attive)
 * e' sotto misura. Il numero che conta e' il rapporto fra i giri di
 * dbg_bench() con e senza. Esiste solo nella versione con le tracce. */
static s8 g_fake[256];
void audio_cost_probe(int on)
{
    int v;
    for (v = 0; v < g_nvoice; v++) {
        Voice *vo = &g_voice[v];
        if (on) {
            vo->data = g_fake; vo->len = 256; vo->pos = 0;
            vo->step = 1u << 16; vo->vt = g_vtab[7];
            vo->loop = 1; vo->on = 1;
        } else {
            vo->on = 0; vo->loop = 0;
        }
    }
    if (on) audio_wake();
}
#endif

static long ym_install(void)
{
    PSG_SEL = 7;  g_oldr7 = 0;  PSG_DAT = 0x3F;   /* tono e rumore spenti */
    PSG_SEL = 8;  PSG_DAT = 0;
    PSG_SEL = 9;  PSG_DAT = 0;
    PSG_SEL = 10; PSG_DAT = 0;
    g_oldtb   = (void *)*VEC_TIMERB;
    g_oldtbcr = *MFP_TBCR;
    g_oldtbdr = *MFP_TBDR;
    *MFP_TBCR = 0;
    *VEC_TIMERB = (void *)mt_tb_isr;
    *MFP_TBDR = (u8)MT_TBDR;
    *MFP_TBCR = 1;           /* prescaler /4 */
    *MFP_IERA |= TB_BIT;
    *MFP_IMRA |= TB_BIT;
    mt_tbrun = 1;
    return 0;
}

static long ym_remove(void)
{
    *MFP_TBCR = 0;
    *MFP_IERA &= (u8)~TB_BIT;
    *MFP_IMRA &= (u8)~TB_BIT;
    *VEC_TIMERB = g_oldtb;
    *MFP_TBCR = g_oldtbcr;
    *MFP_TBDR = g_oldtbdr;
    PSG_SEL = 8;  PSG_DAT = 0;
    PSG_SEL = 9;  PSG_DAT = 0;
    PSG_SEL = 10; PSG_DAT = 0;
    PSG_SEL = 7;  PSG_DAT = 0x3F;
    (void)g_oldr8; (void)g_oldr9; (void)g_oldr10;
    return 0;
}

/* --- DMA dello STE --- */
#define AU_BUFSZ 1024                /* potenza di 2 */
#define AU_AVANTI ((AU_BUFSZ * 3) / 4)   /* quanto stare avanti al DMA */

/* Il mixer del DMA, in src/dmamix.S: scrive n campioni contigui a partire
 * da dst, sommando tutte le voci attive e facendo avanzare le posizioni. */
extern void mt_dmamix(s8 *dst, u32 n);

/* L'accumulatore a 16 bit di dmamix.S: la memoria la diamo noi, perche' su
 * un ST il DMA non si usa e 1,5 KB di BSS morti su 512 KB si sentono.
 * AU_MIXMAX dev'essere lo stesso numero di MIXMAX in dmamix.S, e la
 * raffica non puo' superarlo: per costruzione n <= AU_AVANTI. */
#define AU_MIXMAX 768
/* blocchi del pool: il buffer circolare piu' l'accumulatore a 16 bit */
#define AU_DMABLK ((u16)((AU_BUFSZ + AU_MIXMAX * 2 + MT_BLOCK - 1) / MT_BLOCK))
extern s8 *mt_mixbuf;
typedef char chk_mixmax[(AU_AVANTI <= AU_MIXMAX) ? 1 : -1];

/* QUANTO VELOCE FAR ANDARE IL DMA. Il convertitore dello STE sa fare
 * 6258, 12517, 25033 e 50066 Hz, e non costa niente a nessuno: la musica
 * la paga la CPU, che il buffer lo deve riempire lei.
 *
 * Misurato sull'STE emulato, quattro voci, mixaggio in C, con le voci
 * perfino SPENTE (cioe' il solo impalcato: una chiamata a funzione per
 * campione, la distanza dal puntatore di lettura e la scrittura):
 *
 *     frequenza   costo del rifornimento
 *       12517 Hz          92%     <- non ci sta: restava l'8% per tutto
 *        6258 Hz          vedi la misura stampata da tools/mtest.c
 *
 * Fa circa 590 cicli per campione. Non e' il mixaggio, e' l'impalcato:
 * per questo si parte dalla frequenza piu' bassa, che da' comunque 8 bit
 * veri e quattro voci, cioe' meglio dei 4800 Hz a cinque bit e due voci
 * dell'ST. Chi scrivera' il mixer in assembly (come tbisr.S) potra'
 * ricompilare con -DMT_DMARATE=1 e tornare a 12,5 kHz. */
#ifndef MT_DMARATE
#define MT_DMARATE 0
#endif
static const u16 g_dmahz[4] = { 6258, 12517, 25033, 50066 };

/* SU STE SI PARTE CON LO YM, NON CON IL DMA.
 *
 * Il DMA c'e' e funziona: il banco di prova sulla macchina verifica i
 * registri, il contatore di frame, la frequenza vera (6230 byte/s misurati
 * contro 6258 dichiarati) e che il buffer non vada mai in secca. Quello che
 * non funziona e' il mixaggio in C. Misurato sull'STE emulato, a 6258 Hz,
 * contando i giri del primo piano:
 *
 *     macchina libera                        74088 giri
 *     + rifornimento, voci SPENTE            40230 giri   -46%
 *     + clock del sequencer                  27987 giri   -63%
 *     + quattro voci che suonano               317 giri   -100%
 *
 * Fanno 588 cicli per campione di solo impalcato (una chiamata a funzione
 * per campione, la distanza dal puntatore di lettura, la scrittura) piu'
 * circa 166 cicli per ogni voce attiva. A 6258 Hz sono 7,8 milioni di
 * cicli al secondo su una macchina che ne ha 8: non ci sta, e non ci sta a
 * nessuna delle quattro frequenze che il DMA sa fare, perche' 6258 e' la
 * piu' bassa.
 *
 * Col mixer scritto in assembly (src/dmamix.S) i conti tornano. Stessa
 * macchina, stessa frequenza, stesse quattro voci:
 *
 *     rifornimento, voci spente      46%  ->  10%
 *     + clock del sequencer          63%  ->  25%
 *     + quattro voci che suonano    ~100% ->  59%
 *
 * e il 10% a riposo e' sceso praticamente a zero, perche' quando non c'e'
 * niente da suonare il buffer resta azzerato e non lo si riscrive. Quattro
 * voci a 8 bit veri su STE costano meno di quanto costino due voci a
 * cinque bit sull'ST, che e' come deve essere.
 *
 * Con -DMT_STEDMA=0 si torna allo YM anche su STE, che e' l'unico modo di
 * avere lo stesso suono su tutte e due le macchine. */
#ifndef MT_STEDMA
#define MT_STEDMA 1
#endif
static u16  g_dmablk = MT_NIL;
static s8  *g_dmabuf;
static u32  g_wr;
static u32  g_zeri;         /* campioni di silenzio gia' scritti di fila */
static int  g_dmaon;

/* C'e' almeno una voce accesa? Costa quattro byte letti, e si paga una
 * volta per raffica invece che una volta per campione. */
static int voci_attive(void)
{
    int v;
    for (v = 0; v < g_nvoice; v++)
        if (g_voice[v].on) return 1;
    return 0;
}

static long dma_install(void)
{
    u32 a = (u32)g_dmabuf, e = a + AU_BUFSZ;
    *DMA_CTRL = 0;
    *DMA_SH = (u8)(a >> 16); *DMA_SM = (u8)(a >> 8); *DMA_SL = (u8)a;
    *DMA_EH = (u8)(e >> 16); *DMA_EM = (u8)(e >> 8); *DMA_EL = (u8)e;
    *DMA_MODE = (u8)(0x80 | MT_DMARATE);        /* mono, vedi MT_DMARATE */
    *DMA_CTRL = 3;                   /* avvio, modo ciclico */
    return 0;
}
static long dma_remove(void) { *DMA_CTRL = 0; return 0; }

/* IL FALCON NON E' UNO STE CON PIU' MEGABYTE.
 *
 * I registri compatibili STE ci sono e funzionano - il banco di prova sul
 * Falcon emulato li legge giusti, il contatore di frame avanza, il buffer
 * si riempie - ma in mezzo fra il DMA e il convertitore c'e' la matrice di
 * commutazione, che sull'ST e sull'STE non esiste. Se nessuno collega la
 * riproduzione DMA al convertitore, i campioni non arrivano da nessuna
 * parte: dall'uscita audio esce silenzio, e tutti i controlli sui registri
 * passano lo stesso. Verificato leggendo la matrice come la lascia EmuTOS:
 * $FF8932, il registro delle destinazioni, era a zero.
 *
 * Il collegamento si chiede all'XBIOS e non scrivendo a mano nella
 * matrice: Devconnect e' documentato, la codifica dei bit della matrice
 * cambia fra le revisioni, e sbagliarla vuol dire mandare il suono dentro
 * il DSP o dentro l'ingresso di registrazione.
 *
 * La frequenza non e' la stessa dello STE: il Falcon divide il suo clock
 * da 25,175 MHz, e il gradino piu' vicino a 6258 Hz e' 25175000/(256*16),
 * cioe' 6146 Hz. Un paio di punti percentuali piu' in basso, che
 * all'orecchio non si sentono, ma il ricampionamento deve saperlo. */
/* I nomi e i numeri vengono da <mint/falcon.h>, non a memoria: il clock
 * interno e' CLK25M = 0 (e non 1, che sarebbe il clock esterno), e il
 * gradino piu' lento buono e' CLK8K = 8195 Hz - quelli sotto l'intestazione
 * li marca "invalid for CODEC". Sullo STE si scende a 6258, sul Falcon no:
 * sono 2000 campioni al secondo in piu' da mixare, che su un 68030 a 16 MHz
 * non sono un problema. */
#define FALC_RATE     8195

static int falcon_start(void)
{
    u32 a = (u32)g_dmabuf;
    if (Locksnd() < 0) return 0;               /* suona gia' qualcun altro */
    Sndstatus(SND_RESET);
    Devconnect(DMAPLAY, DAC, CLK25M, CLK8K, 0);
    Setmode(MONO8);
    Setbuffer(0, (long)a, (long)(a + AU_BUFSZ));
    Buffoper(SB_PLA_ENA | SB_PLA_RPT);         /* suona, in ciclo */
    return 1;
}

static void falcon_stop(void)
{
    Buffoper(0);
    Unlocksnd();
}

/* IL DMA E' UNO SOLO, E IL MODO PURE.
 *
 * Sul Falcon non si puo' suonare in 8 bit mono e registrare in 16 bit
 * stereo nello stesso momento: il registro del modo e la matrice sono
 * condivisi fra riproduzione e registrazione. Quando il registratore
 * (arec.c) chiede la macchina, la riproduzione si ferma; quando ha finito,
 * si rimette tutto com'era. Sull'ST e sullo STE questo non serve, perche'
 * li' si registra dalla porta cartuccia, che col suono in uscita non
 * c'entra niente e puo' andare insieme. */
static int g_sospeso;

int audio_rec_prendi(void)
{
    if (!g_dmaon || g_mach != 2 || g_sospeso) return 0;
    g_sospeso = 1;
    Buffoper(0);
    return 1;
}

void audio_rec_rendi(void)
{
    if (!g_sospeso) return;
    g_sospeso = 0;
    memset(g_dmabuf, 0, AU_BUFSZ);      /* il registratore l'ha usato */
    g_wr = 0;
    g_zeri = AU_BUFSZ;
    Sndstatus(SND_RESET);
    Devconnect(DMAPLAY, DAC, CLK25M, CLK8K, 0);
    Setmode(MONO8);
    Setbuffer(0, (long)g_dmabuf, (long)(g_dmabuf + AU_BUFSZ));
    Buffoper(SB_PLA_ENA | SB_PLA_RPT);
}

/* IL RIFORNIMENTO DEL DMA STA NEL VBL, NON NELL'INTERRUPT DEL SEQUENCER.
 *
 * Prima stava nel Timer A, a PLAY_HZ = 1200 Hz, e la macchina si fermava.
 * Misurato sull'STE emulato: un campione mixato costa circa 110 cicli, e
 * l'interrupt del sequencer ha 6667 cicli di tempo (833 us a 8 MHz). Il DMA
 * ne consuma 10,4 per periodo, ma ogni chiamata paga anche il costo fisso
 * di leggere i tre registri del contatore di frame, che sono in zona di
 * I/O e sono lenti: a 1200 chiamate al secondo quel costo fisso da solo
 * mangia il 7% della macchina, e in tutto il rifornimento ne mangiava il
 * 28% a sequencer fermo. Con il sequencer acceso l'interrupt non riusciva
 * piu' a finire dentro il proprio periodo: rientrava appena uscito, il
 * primo piano non girava piu' e nemmeno il Timer C, che e' quello che
 * incrementa l'orologio di sistema. Nessun bus error, nessuna bomba: la
 * macchina semplicemente si fermava.
 *
 * In un interrupt a 1200 Hz non c'e' una via d'uscita: chiamandolo spesso
 * si paga il costo fisso, chiamandolo raro la raffica sfonda il periodo.
 * Il posto giusto e' il VBL: 50 Hz (71 in monocromatico), cioe' 20 ms di
 * tempo per una raffica di 250 campioni che costa 3,4 ms, e soprattutto e'
 * di livello 4, percio' il Timer A lo interrompe. L'ordine di priorita'
 * diventa quello che serve a un sequencer: prima il tempo del MIDI, poi il
 * suono dei campioni. */
#define AU_VBLHZ 50                 /* il caso peggiore: in mono sono 71 */
static u32 g_chunk = 384;


#define VBL_NUM   ((volatile short *)0x454L)
#define VBL_QUEUE ((volatile void ***)0x456L)

static void  **g_vblslot;

static void mt_vbl(void)
{
    audio_service();
}

/* Girano in supervisore: la coda del VBL sta in memoria bassa. */
static long vbl_install(void)
{
    volatile void **q = *VBL_QUEUE;
    short n = *VBL_NUM, i;
    g_vblslot = 0;
    for (i = 1; i < n; i++)             /* la casella 0 e' di TOS */
        if (!q[i]) {
            q[i] = (void *)mt_vbl;
            g_vblslot = (void **)&q[i];
            return 0;
        }
    return -1;
}

static long vbl_remove(void)
{
    if (g_vblslot) { *g_vblslot = 0; g_vblslot = 0; }
    return 0;
}

static u32 dma_index(void)
{
    u32 a = ((u32)*DMA_CH << 16) | ((u32)*DMA_CM << 8) | (u32)*DMA_CL;
    return (a - (u32)g_dmabuf) & (AU_BUFSZ - 1);
}

/* Accende il percorso DMA. Torna 0 se non ce la fa, e allora si suona con
 * lo YM: meglio due voci a cinque bit che il silenzio. */
static int dma_start(void)
{
    g_rate = (g_mach == 2) ? FALC_RATE : g_dmahz[MT_DMARATE & 3];
    g_nvoice = AU_VOICES;

    /* un solo blocco di memoria per due cose: il buffer circolare che
     * legge il DMA e, subito dopo, l'accumulatore del mixer */
    g_dmablk = pool_alloc(AU_DMABLK);
    if (g_dmablk == MT_NIL) return 0;
    g_dmabuf = (s8 *)pool_ptr(g_dmablk);
    memset(g_dmabuf, 0, (u32)AU_DMABLK * MT_BLOCK);
    mt_mixbuf = g_dmabuf + AU_BUFSZ;
    g_wr = 0;
    g_zeri = AU_BUFSZ;                  /* la memoria e' gia' azzerata */

    {   /* una volta e mezzo quello che il DMA consuma fra due VBL */
        u32 per_vbl = (u32)g_rate / (u32)AU_VBLHZ;
        g_chunk = per_vbl + per_vbl / 2u + 2u;
    }
    DBGN("audio: campioni per VBL", (long)g_chunk);

    if (g_mach == 2) {
        if (!falcon_start()) goto rinuncia;
    } else {
        Supexec(dma_install);
    }
    g_dmaon = 1;

    if (Supexec(vbl_install) != 0) {    /* coda del VBL piena */
        DBG("audio: nessuna casella libera nel VBL");
        if (g_mach == 2) falcon_stop(); else Supexec(dma_remove);
        g_dmaon = 0;
        goto rinuncia;
    }
    return 1;

rinuncia:
    pool_free(g_dmablk, AU_DMABLK);
    g_dmablk = MT_NIL;
    mt_mixbuf = 0;
    return 0;
}

int audio_init(u16 rate)
{
    long mch = 0;
    int i;

    for (i = 0; i < MT_SLOTS; i++) { g_slot[i].block = MT_NIL; g_slot[i].vol = 100;
                                     g_slot[i].root = 60; }
    map_default();
    audio_stop_all();

    /* cookie _MCH: 0 = ST, 0x00010000 = STE, 0x00030000 = Falcon */
    {
        long *cj;
        long ssp = Super(0L);
        cj = *(long **)0x5A0L;
        if (cj) {
            while (cj[0]) {
                if (cj[0] == 0x5F4D4348L) { mch = cj[1]; break; }  /* '_MCH' */
                cj += 2;
            }
        }
        Super((void *)ssp);
    }
    DBGN("audio: cookie _MCH", mch);
    g_mach = (mch >= 0x00030000L) ? 2 : ((mch >= 0x00010000L) ? 1 : 0);
    vol_build();

    g_engine = (g_mach != 0 && MT_STEDMA) ? 1 : 0;
    if (g_engine && !dma_start()) {
        DBG("audio: il DMA non parte, si ripiega sullo YM");
        g_engine = 0;
    }
    if (!g_engine) {
        g_rate = (u32)(2457600L / 4L / MT_TBDR);
        g_nvoice = 2;
        DBG("audio: ym_build...");
        audio_ym_build();
        DBG("audio: ym_install...");
        Supexec(ym_install);
        DBG("audio: timer B acceso");
        g_tbon = 1;
    }
    (void)rate;
    g_ready = 1;
    return 1;
}

void audio_exit(void)
{
    int i;
    audio_stop_all();
    if (g_tbon) { Supexec(ym_remove); g_tbon = 0; }
    if (g_dmaon) {
        Supexec(vbl_remove);
        if (g_mach == 2) falcon_stop(); else Supexec(dma_remove);
        g_dmaon = 0;
    }
    if (g_dmablk != MT_NIL) { pool_free(g_dmablk, AU_DMABLK);
                              g_dmablk = MT_NIL; mt_mixbuf = 0; }
    for (i = 0; i < MT_SLOTS; i++) audio_unload(i);
    g_ready = 0;
}

/* Chiamata dall'interrupt del sequencer: siamo in supervisore e possiamo
 * toccare la MFP. Fa solo una cosa, e deve costare quasi niente: riaccende
 * il Timer B se qualcuno l'ha chiesto da modo utente. Il rifornimento del
 * DMA NON si fa qui (vedi il commento sopra mt_vbl): sta nel VBL. */
void audio_tick(void)
{
    if (g_tbwant) {
        g_tbwant = 0;
        if (g_tbon && !mt_tbrun) { mt_tbrun = 1; *MFP_IMRA |= TB_BIT; }
    }
}

#ifdef MTDEBUG
/* Con il rifornimento spento si puo' misurare quanto consuma il DMA senza
 * che il mixaggio dia il suo contributo: vedi tools/mtest.c. */
static int g_dbg_nofill;
void audio_dbg_fill(int on) { g_dbg_nofill = !on; }

/* Contatori dentro l'interrupt: quante volte e' stato chiamato il
 * rifornimento, quanti campioni ha prodotto, quante volte ha esaurito la
 * raffica (segno che non sta stando dietro al DMA) e dove e' arrivata la
 * distanza dal puntatore di lettura. Li legge tools/mtest.c. */
u32 mt_dma_calls, mt_dma_samples, mt_dma_full;
u32 mt_dma_minahead = 0xFFFFFFFFu, mt_dma_maxahead;
void audio_dbg_reset(void)
{
    mt_dma_calls = mt_dma_samples = mt_dma_full = mt_dma_maxahead = 0;
    mt_dma_minahead = 0xFFFFFFFFu;
}
#endif

/* Su STE: mixa un blocchetto tenendosi avanti al DMA. Su ST non serve
 * (ci pensa l'interrupt del Timer B, un campione alla volta). */
void audio_service(void)
{
    u32 rd, ahead, n, primo;
    if (!g_dmaon || g_sospeso) return;
#ifdef MTDEBUG
    if (g_dbg_nofill) return;           /* il banco di prova misura */
#endif
    rd = dma_index();
    ahead = (g_wr - rd) & (AU_BUFSZ - 1);
#ifdef MTDEBUG
    mt_dma_calls++;
    if (ahead < mt_dma_minahead) mt_dma_minahead = ahead;
    if (ahead > mt_dma_maxahead) mt_dma_maxahead = ahead;
#endif
    /* Quanti campioni servono si decide UNA VOLTA, non a ogni campione:
     * ricalcolare la distanza dentro il ciclo vuol dire pagare un
     * sottrazione a 32 bit, una mascheratura e un confronto per ogni
     * campione prodotto, e a 12 kHz sono cicli che la macchina non ha. */
    if (ahead >= AU_AVANTI) return;
    n = AU_AVANTI - ahead;
    if (n > g_chunk) n = g_chunk;
#ifdef MTDEBUG
    mt_dma_samples += n;
    if (n >= g_chunk) mt_dma_full++;
#endif
    /* Il buffer del DMA e' circolare, l'assembly scrive dritto: la raffica
     * si spezza in due tratti contigui, e il giro del buffer lo fa il C,
     * che lo sa fare meglio e lo fa una volta per raffica, non per
     * campione. */
    primo = AU_BUFSZ - g_wr;
    if (primo > n) primo = n;

    /* Se non c'e' niente da suonare non si mixa: si azzera, e solo finche'
     * non si e' azzerato tutto il giro del buffer. Dopo, il DMA gira su
     * mille byte di zeri - che e' silenzio - e il rifornimento costa solo
     * la lettura del contatore. Senza questo si pagherebbe il 10% della
     * macchina per non far sentire niente, e per un sequencer MIDI "niente
     * da suonare" e' quasi sempre. E' lo stesso principio per cui su ST il
     * Timer B si maschera da solo. */
    if (!voci_attive()) {
        if (g_zeri < AU_BUFSZ) {
            memset(&g_dmabuf[g_wr], 0, primo);
            if (n > primo) memset(&g_dmabuf[0], 0, n - primo);
            g_zeri += n;
        }
        g_wr = (g_wr + n) & (AU_BUFSZ - 1);
        return;
    }
    g_zeri = 0;

    mt_dmamix(&g_dmabuf[g_wr], primo);
    if (n > primo) mt_dmamix(&g_dmabuf[0], n - primo);
    g_wr = (g_wr + n) & (AU_BUFSZ - 1);
}

#ifdef MTDEBUG
/* Vedi audio.h: sonde per il banco di prova. dma_index() tocca i registri
 * del DMA, percio' questa va chiamata con Supexec; le altre due leggono
 * normale memoria e si possono chiamare da dove si vuole. */
static u32 g_dbg_ahead, g_dbg_read;

long audio_dbg_probe(void)
{
    g_dbg_read  = g_dmaon ? dma_index() : 0;
    g_dbg_ahead = (g_wr - g_dbg_read) & (AU_BUFSZ - 1);
    return 0;
}
u32       audio_dbg_ahead(void)  { return g_dbg_ahead; }
u32       audio_dbg_read(void)   { return g_dbg_read; }
const s8 *audio_dbg_dmabuf(void) { return g_dmabuf; }
u32       audio_dbg_bufsz(void)  { return AU_BUFSZ; }
u32       audio_dbg_chunk(void)  { return g_chunk; }
#endif

#else   /* ---------------------------------------------------- host */

u32 au_trig;
int au_last = -1;
u32 audio_trig_count(void) { return au_trig; }
void audio_trig_reset(void) { au_trig = 0; au_last = -1; }
int  audio_last_slot(void) { return au_last; }

int audio_init(u16 rate)
{
    int i;
    for (i = 0; i < MT_SLOTS; i++) { g_slot[i].block = MT_NIL; g_slot[i].vol = 100;
                                     g_slot[i].root = 60; }
    map_default();
    audio_stop_all();
    g_rate = rate ? rate : 12500;
    g_nvoice = AU_VOICES;
    g_mach = 0;
    vol_build();
    audio_ym_build();          /* calcolate anche qui, per poterle provare */
    g_ready = 1;
    return 1;
}
void audio_wake(void) { }      /* senza hardware non c'e' niente da svegliare */
void audio_tick(void) { }
void audio_exit(void)
{
    int i;
    for (i = 0; i < MT_SLOTS; i++) audio_unload(i);
    g_ready = 0;
}
void audio_service(void)
{
    /* nessun hardware: consuma comunque le voci, cosi' i test vedono
     * avanzare e terminare i campioni come sulla macchina vera */
    int n = 64;
    while (n--) { arec_service(); (void)mix_one(); }
}
void audio_voices(int n)
{
    if (n >= 1 && n <= AU_VOICES) g_nvoice = n;
}

u32 audio_render(s8 *dst, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++) dst[i] = (s8)mix_one();
    return n;
}
#endif
