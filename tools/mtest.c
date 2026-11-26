/*  mtest.c - banco di prova SULLA MACCHINA: i percorsi che il PC non ha.
 *
 *  Il banco sul PC (host/test.c) prova la logica - eventi, tracce, clock,
 *  file, editing - e sono 1084 controlli. Due cose non le puo' provare,
 *  perche' sul PC non esistono: l'ACIA 6850 che porta il MIDI fuori e
 *  dentro, e il DMA audio dello STE. Questo programma prova quelle, usando
 *  gli stessi moduli del sequencer (play.c, midi.c, audio.c, clock.c) e
 *  niente GEM: stampa una riga per controllo con Cconws, che Hatari
 *  riversa sul terminale dell'host con --conout 2.
 *
 *  Righe che conta il copione (tools/emurun.sh):
 *      "OK  ..."   controllo passato
 *      "KO  ..."   controllo fallito
 *      "--  ..."   informazione, non e' un controllo
 *      "FINE ..."  ha finito
 *
 *  Quale prova fare si dice scrivendo una parola in C:\MTEST.CMD
 *  (OUT, IN, DMA, REC, TUTTO). Senza quel file fa tutto. REC prova
 *  l'ingresso audio, e ha senso solo sul Falcon.
 */
#include <osbind.h>
#include "mt.h"
#include "play.h"
#include "midi.h"
#include "audio.h"
#include "clock.h"
#include "arec.h"
#include "wav.h"
#include "fio.h"
#include "dbg.h"
#include <string.h>

/* lo azzera tbisr.S quando si maschera da solo */
extern volatile u8 mt_tbrun;

static Song   g_song;
static Player g_play;
static long   g_vuoto, g_t_inizio;
static void  *g_arena;
static int    g_n, g_bad;

/* ------------------------------------------------------------- stampa */

static void say(const char *s) { (void)Cconws(s); (void)Cconws("\r\n"); }

static void sayn(const char *s, long v)
{
    char t[12], b[14];
    int i = 0, j = 0;
    unsigned long u;

    if (v < 0) { b[j++] = '-'; u = (unsigned long)(-v); } else u = (unsigned long)v;
    if (!u) t[i++] = '0';
    while (u) { t[i++] = (char)('0' + (u % 10)); u /= 10; }
    while (i) b[j++] = t[--i];
    b[j] = 0;
    (void)Cconws(s); (void)Cconws(" "); say(b);
}

/* Quanto costa una condizione: il confronto fra i giri del primo piano con
 * e senza. E' la stessa misura con cui si e' tarato il Timer B su ST. */
static void quanto(const char *cosa, long giri)
{
    (void)Cconws("--  ");
    (void)Cconws(cosa);
    sayn(":  giri/mezzo sec", giri);
    if (g_vuoto > 0)
        sayn("--     costo percento", 100L - (giri * 100L) / g_vuoto);
}

static void sayhex(const char *s, const u8 *b, int n)
{
    static const char H[] = "0123456789ABCDEF";
    char r[4];
    int i;
    (void)Cconws(s);
    r[2] = 0;
    for (i = 0; i < n; i++) {
        r[0] = H[(b[i] >> 4) & 15];
        r[1] = H[b[i] & 15];
        (void)Cconws(" ");
        (void)Cconws(r);
    }
    (void)Cconws("\r\n");
}

static void ok(int cond, const char *what)
{
    g_n++;
    if (!cond) g_bad++;
    (void)Cconws(cond ? "OK  " : "KO  ");
    say(what);
}

static void okn(int cond, const char *what, long v)
{
    g_n++;
    if (!cond) g_bad++;
    (void)Cconws(cond ? "OK  " : "KO  ");
    sayn(what, v);
}

/* ---------------------------------------------------------- orologio */
/* _hz_200 sta a 0x4BA, in memoria bassa: in modo utente e' bus error,
 * quindi si legge con Supexec. Serve solo per aspettare, la precisione
 * di 1/200 di secondo e' piu' che sufficiente. */

static long g_t;
static long read200(void) { g_t = *(volatile long *)0x4BAL; return 0; }
static long now200(void)  { Supexec(read200); return g_t; }
static void wait200(long n)
{
    long fine = now200() + n;
    while (now200() < fine) ;
}

/* ------------------------------------------------- sonde sull'hardware */

static u8  g_dmactrl, g_dmamode;
static u32 g_frame;
static u8  g_tacr, g_tadr, g_iera, g_imra;

/* La matrice di commutazione del Falcon ($FF8930 in avanti): sull'ST e
 * sull'STE non esiste, e leggerla darebbe bus error. Sul Falcon invece
 * decide dove va a finire il suono del DMA, e se nessuno la configura i
 * campioni non arrivano al convertitore. */
static u16 g_cbar[5];

static long crossbar_peek(void)
{
    g_cbar[0] = *(volatile u16 *)0xFFFF8930L;   /* sorgenti            */
    g_cbar[1] = *(volatile u16 *)0xFFFF8932L;   /* destinazioni        */
    g_cbar[2] = *(volatile u16 *)0xFFFF8934L;   /* divisori di clock   */
    g_cbar[3] = *(volatile u16 *)0xFFFF8936L;   /* tracce e ingresso   */
    g_cbar[4] = *(volatile u16 *)0xFFFF8938L;   /* guadagni            */
    return 0;
}

/* Com'e' messa la MFP prima che la prendiamo noi: su macchine diverse TOS
 * la lascia in stati diversi, e se il Timer A sta gia' correndo il
 * riferimento delle misure e' falsato. */
static long mfp_peek(void)
{
    g_tacr = *(volatile u8 *)0xFFFFFA19L;
    g_tadr = *(volatile u8 *)0xFFFFFA1FL;
    g_iera = *(volatile u8 *)0xFFFFFA07L;
    g_imra = *(volatile u8 *)0xFFFFFA13L;
    return 0;
}

static long dma_peek(void)
{
    g_dmactrl = *(volatile u8 *)0xFFFF8901L;
    g_dmamode = *(volatile u8 *)0xFFFF8921L;
    g_frame   = ((u32)*(volatile u8 *)0xFFFF8909L << 16) |
                ((u32)*(volatile u8 *)0xFFFF890BL << 8)  |
                 (u32)*(volatile u8 *)0xFFFF890DL;
    return 0;
}

/* I tre volumi dello YM si possono rileggere: su $FF8800 la lettura
 * restituisce il registro selezionato. L'interrupt dei campioni puo'
 * cambiare la selezione fra la scrittura e la lettura, quindi il valore
 * che torna e' "uno dei tre volumi": per sapere se l'interrupt sta
 * scrivendo davvero basta e avanza. */
static u8 g_ymv[3];

static long ym_peek(void)
{
    volatile u8 *sel = (volatile u8 *)0xFFFF8800L;
    *sel = 8;  g_ymv[0] = (u8)(*sel & 15);
    *sel = 9;  g_ymv[1] = (u8)(*sel & 15);
    *sel = 10; g_ymv[2] = (u8)(*sel & 15);
    return 0;
}

/* ==================================================== prova 1: MIDI out
 *
 * Una sequenza decisa in anticipo, su canale 1 (0 nel byte di status).
 * Quello che deve uscire dall'ACIA, byte per byte:
 *
 *   C0 07           program change all'avvio (traccia con prog = 7)
 *   90 3C 64        nota 60, velocity 100
 *   3C 00           spenta dopo 48 tick: running status, lo status manca
 *   40 64  40 00    nota 64
 *   43 64  43 00    nota 67
 *   B0 07 5A        controller 7 = 90
 *   C0 2A           program change 42
 *   poi midi_panic(): per 16 canali Bx 7B 00 e Bx 79 00
 *
 * Lo controlla tools/mididec.py sul file di --midi-out. */

static void build_out(void)
{
    Track *tr;
    Event e;

    song_init(&g_song);
    tr = &g_song.trk[1];
    tr->chan   = 0;
    tr->prog   = 7;
    tr->flags |= TRF_USED;

    memset(&e, 0, sizeof(e));
    e.kind = EV_NOTE; e.b = 100; e.dur = 48;
    e.a = 60; trk_append(tr, 0,   &e);
    e.a = 64; trk_append(tr, 96,  &e);
    e.a = 67; trk_append(tr, 192, &e);
    memset(&e, 0, sizeof(e));
    e.kind = EV_CTRL; e.a = 7; e.b = 90;
    trk_append(tr, 288, &e);
    memset(&e, 0, sizeof(e));
    e.kind = EV_PROG; e.a = 42;
    trk_append(tr, 336, &e);
    trk_recalc(tr);
}

static void prova_out(void)
{
    long t0;

    say("");
    say("=== prova 1: il MIDI esce dall'ACIA ===");
    build_out();
    okn(g_song.trk[1].nev == 5, "eventi messi in traccia", (long)g_song.trk[1].nev);

    play_lock();
    play_locate(&g_play, &g_song, 0);
    play_unlock();
    play_start(&g_play, &g_song, 0);
    quanto("mentre il sequencer suona", dbg_bench());

    t0 = now200();
    while (g_play.tick < 1000 && now200() - t0 < 1200) ;
    okn(g_play.tick >= 1000, "il clock e' arrivato in fondo, tick", (long)g_play.tick);

    play_stop(&g_play, &g_song);
    t0 = now200();
    while (midi_tx_pending() && now200() - t0 < 200) ;
    okn(midi_tx_pending() == 0, "coda di trasmissione svuotata, byte rimasti",
        (long)midi_tx_pending());
    say("--  i byte usciti li controlla tools/mididec.py");
}

/* ===================================================== prova 2: MIDI in
 *
 * Registra per sette secondi quello che arriva da --midi-in. Il copione
 * aspetta la riga "PRONTO midi-in" e poi versa nel fifo:
 *   90 3C 64 / 3C 00   nota 60 velocity 100, tenuta
 *   40 50   / 40 00    nota 64 velocity 80 (running status in ingresso)
 *   B0 07 40           controller 7 (volume) = 64
 *   C0 05              program change 5
 * Devono tornare quattro eventi sulla traccia di registrazione, nei tick
 * in cui sono arrivati, con le note che hanno una durata. */

static void prova_in(void)
{
    Track  *tr;
    TrkIter it;
    Event  *e;
    long    t0;
    u32     nbyte = 0;
    int     nnote = 0, nctrl = 0, nprog = 0, senzadurata = 0;

    say("");
    say("=== prova 2: il MIDI entra dall'ACIA ===");
    song_init(&g_song);
    g_song.rec_track = 2;
    play_lock();
    play_locate(&g_play, &g_song, 0);
    play_unlock();
    play_start(&g_play, &g_song, 1);

    say("PRONTO midi-in");
    t0 = now200();
    {
        long secondi = 0, d;
        for (;;) {
            d = now200() - t0;
            if (d >= 1400) break;                 /* sette secondi */
            if (d / 200 > secondi) {
                secondi = d / 200;
                sayn("--  in ascolto da (secondi)", secondi);
#if defined(MTDEBUG) && defined(ATARI)
                if (audio_engine()) {
                    sayn("--    rifornimenti del DMA", (long)mt_dma_calls);
                    sayn("--    campioni prodotti",    (long)mt_dma_samples);
                    sayn("--    raffiche esaurite",    (long)mt_dma_full);
                    sayn("--    distanza minima",      (long)mt_dma_minahead);
                    sayn("--    distanza massima",     (long)mt_dma_maxahead);
                    audio_dbg_reset();
                }
#endif
            }
            nbyte += rec_drain(&g_play, &g_song);
        }
    }
    play_stop(&g_play, &g_song);
    nbyte += rec_drain(&g_play, &g_song);

    tr = &g_song.trk[2];
    {
        extern u8  mt_rxlog[];
        extern u16 mt_rxlogn;
        sayn("--  byte visti nel buffer di TOS", (long)mt_rxlogn);
        sayhex("--  e sono:", mt_rxlog, (int)mt_rxlogn);
    }
    okn(nbyte > 0, "byte arrivati dall'ACIA", (long)nbyte);
    okn(tr->nev == 4, "eventi registrati", (long)tr->nev);

    if (trk_first(tr, &it)) do {
        e = trk_event(&it);
        if (!e) break;
        sayn("--  evento al tick", (long)it.abs);
        sayn("--    tipo",        (long)e->kind);
        sayn("--    a",           (long)e->a);
        sayn("--    b",           (long)e->b);
        sayn("--    durata",      (long)e->dur);
        if      (e->kind == EV_NOTE) { nnote++; if (!e->dur) senzadurata++; }
        else if (e->kind == EV_CTRL)   nctrl++;
        else if (e->kind == EV_PROG)   nprog++;
    } while (trk_next(&it));

    okn(nnote == 2, "note registrate", (long)nnote);
    ok(senzadurata == 0, "ogni nota ha una durata");
    okn(nctrl == 1, "controller registrati", (long)nctrl);
    okn(nprog == 1, "program change registrati", (long)nprog);
}

/* ================================================= prova 3: i campioni
 *
 * Carica un WAV dal disco (quindi prova anche wav.c e fio.c su TOS) e lo
 * fa partire. Su ST guarda il Timer B; su STE guarda il DMA. */

static void prova_st(Slot *s)
{
    int  i, visto = 0;
    u8   picco = 0;
    long durata;

    wait200(2);                 /* il Timer A raccoglie il biglietto */
    ok(mt_tbrun != 0, "il Timer B si e' riaccesso da solo");

    for (i = 0; i < 300; i++) {
        Supexec(ym_peek);
        if (g_ymv[0] | g_ymv[1] | g_ymv[2]) visto = 1;
        if (g_ymv[0] > picco) picco = g_ymv[0];
        if (g_ymv[1] > picco) picco = g_ymv[1];
        if (g_ymv[2] > picco) picco = g_ymv[2];
    }
    ok(visto, "l'interrupt sta scrivendo i volumi dello YM");
    sayn("--  volume massimo riletto (0-15)", (long)picco);

    /* il campione finisce: l'interrupt deve spegnersi da solo */
    durata = (long)(s->len / (audio_rate() / 200u)) + 60L;
    wait200(durata);
    ok(mt_tbrun == 0, "finito il campione, il Timer B si e' mascherato");
}

/* Quanto consuma davvero il DMA: si segue il contatore di frame per un
 * quinto di secondo contando i giri del buffer. Serve perche' tutto il
 * dimensionamento del rifornimento dipende da questo numero, e dichiararlo
 * non basta: il registro di modo potrebbe voler dire un'altra cosa. */
static u32 dma_rate_misurata(void)
{
#if defined(MTDEBUG) && defined(ATARI)
    u32 sz = audio_dbg_bufsz();
    u32 tot = 0, prec, ora;
    long t0;

    Supexec(dma_peek);
    prec = g_frame & (sz - 1u);
    t0 = now200();
    while (now200() - t0 < 40) {
        u32 passo;
        Supexec(dma_peek);
        ora = g_frame & (sz - 1u);
        passo = (ora - prec) & (sz - 1u);   /* il giro del buffer, da solo */
        /* I tre byte del contatore non si leggono insieme: ogni tanto si
         * prende un valore a meta' strada, che salta indietro o avanti di
         * un centinaio di byte. Fra due letture consecutive il DMA avanza
         * di meno di un byte, quindi tutto cio' che e' grosso e' sporco e
         * si butta - senza spostare il riferimento, cosi' il pezzo di
         * strada vero lo conta la lettura buona che viene dopo. Senza
         * questo filtro la misura dava 11370 byte/s al posto di 6258. */
        if (passo <= sz / 4u) {
            tot += passo;
            prec = ora;
        }
    }
    return tot * 5u;
#else
    return 0;
#endif
}

/* Misure da fare PRIMA di caricare il campione: se il rifornimento del DMA
 * costa piu' del periodo dell'interrupt, il primo piano non gira piu' e non
 * si arriva nemmeno a stampare il risultato. */
static void prova_ste_prima(void)
{
#if defined(MTDEBUG) && defined(ATARI)
    u32 rate;
    long vuoto, con;

    Supexec(dma_peek);
    okn(g_dmactrl == 3, "DMA avviato in modo ciclico, $FF8901", (long)g_dmactrl);
    if (audio_machine() == 2) {
        /* Sul Falcon il modo e la frequenza non stanno in $FF8921: li
         * decide la matrice, e il registro compatibile STE non vuol dire
         * piu' niente. Qui lo si stampa e basta; a dire se la frequenza e'
         * giusta ci pensa la misura sul contatore di frame, che e' un
         * orologio hardware e vale su tutte e tre le macchine. */
        sayn("--  $FF8921 (sullo Falcon non e' significativo)", (long)g_dmamode);
    } else {
        static const u16 hz[4] = { 6258, 12517, 25033, 50066 };
        okn((g_dmamode & 0x80) != 0, "il DMA e' in mono, $FF8921", (long)g_dmamode);
        okn(audio_rate() == hz[g_dmamode & 3],
            "la frequenza dichiarata e' quella scritta nel registro",
            (long)hz[g_dmamode & 3]);
    }
    sayn("--  campioni mixati per colpo di clock", (long)audio_dbg_chunk());
    if (audio_machine() == 2) {
        Supexec(crossbar_peek);
        sayn("--  matrice del Falcon, sorgenti    $FF8930", (long)g_cbar[0]);
        sayn("--  matrice del Falcon, destinazioni $FF8932", (long)g_cbar[1]);
        sayn("--  matrice del Falcon, clock        $FF8934", (long)g_cbar[2]);
        sayn("--  matrice del Falcon, tracce       $FF8936", (long)g_cbar[3]);
        sayn("--  matrice del Falcon, guadagni     $FF8938", (long)g_cbar[4]);
    }

    audio_dbg_fill(0);                  /* niente mixaggio: misura pulita */
    rate = dma_rate_misurata();
    sayn("--  byte al secondo misurati sul contatore di frame", (long)rate);
    okn(rate > (u32)audio_rate() - (u32)audio_rate() / 8u &&
        rate < (u32)audio_rate() + (u32)audio_rate() / 8u,
        "il DMA consuma byte alla frequenza dichiarata", (long)rate);
    vuoto = dbg_bench();
    sayn("--  giri/mezzo sec col solo clock del sequencer", vuoto);

    audio_dbg_fill(1);                  /* rifornimento acceso, zero voci */
    con = dbg_bench();
    sayn("--  giri/mezzo sec col rifornimento acceso", con);
    if (vuoto > 0)
        sayn("--  costo del rifornimento a vuoto, percento",
             (long)(100L - (con * 100L) / vuoto));
    ok(con > vuoto / 4, "il rifornimento a vuoto lascia girare il primo piano");
#endif
}

/* Misure e controlli con le voci in corsa. */
static void prova_ste_dopo(void)
{
#if defined(MTDEBUG) && defined(ATARI)
    const s8 *buf;
    u32 sz, nz = 0, mini, massi;
    u32 f1, f2;
    long con;
    int i;

    con = dbg_bench();
    sayn("--  giri/mezzo sec con quattro voci che suonano", con);

    Supexec(dma_peek);
    f1 = g_frame;
    wait200(20);
    Supexec(dma_peek);
    f2 = g_frame;
    ok(f1 != f2, "il puntatore di lettura del DMA avanza");

    buf = audio_dbg_dmabuf();
    sz  = audio_dbg_bufsz();
    for (i = 0; i < (int)sz; i++) if (buf[i]) nz++;
    okn(nz > 0, "byte diversi da zero nel buffer del DMA", (long)nz);

    /* la scrittura deve restare davanti alla lettura: se la distanza
     * arriva a zero il DMA ripassa su campioni vecchi e si sente */
    mini = sz; massi = 0;
    for (i = 0; i < 200; i++) {
        u32 a;
        Supexec(audio_dbg_probe);
        a = audio_dbg_ahead();
        if (a < mini)  mini = a;
        if (a > massi) massi = a;
    }
    okn(mini > 0, "distanza minima scrittura-lettura", (long)mini);
    okn(massi < sz, "distanza massima", (long)massi);

    wait200(200);           /* un secondo di suono, per chi registra il WAV */
#else
    say("--  le sonde sul DMA ci sono solo compilando con -DMTDEBUG");
#endif
}

static void prova_suono(void)
{
    Slot *s;
    int rc, v;

    say("");
    say("=== prova 3: i campioni ===");
    say(audio_machine_name());
    sayn("--  macchina (0 ST, 1 STE, 2 Falcon)", (long)audio_machine());
    sayn("--  motore del suono (0 YM, 1 DMA)", (long)audio_engine());
    sayn("--  frequenza dei campioni", (long)audio_rate());
    sayn("--  frequenza del sequencer", (long)clock_real_hz());

    if (audio_engine()) prova_ste_prima();

    rc = audio_load(0, "C:\\TEST8.WAV", 0);
    okn(rc == WAV_OK, "campione caricato dal WAV, codice", (long)rc);
    s = audio_slot(0);
    okn(s && s->len > 0, "byte di campione in memoria", s ? (long)s->len : 0L);
    if (!s || !s->len) return;

    /* Chi registra il suono dall'esterno (tools/emurun.sh, scenari ymwav e
     * stewav) ha bisogno di sapere quando comincia: lo dice qui e poi
     * aspetta un secondo e mezzo, che e' il tempo di far partire la
     * registrazione sull'host. */
    say("PRONTO suono");
    wait200(300);

    if (!audio_engine()) {
        audio_trigger(0, 100);      /* una volta sola: deve anche finire */
        prova_st(s);
    } else {
        s->loop = 1;                /* in ciclo: la misura ha tempo */
        for (v = 0; v < AU_VOICES; v++) audio_trigger(0, 100);
        prova_ste_dopo();
        audio_stop_all();
    }
}

/* =============================================== prova 4: l'ingresso
 *
 * Sul Falcon si registra dal CODEC: il DMA riempie da solo un buffer
 * circolare e il primo piano lo svuota. Qui si verifica che catturi alla
 * frequenza giusta e che la riproduzione torni al suo posto quando ha
 * finito. Il CONTENUTO non si puo' verificare: Hatari e' compilato senza
 * PortAudio, quindi un ingresso audio non ce l'ha e quello che entra e'
 * silenzio. La conversione dei campioni, che e' l'altra meta' del lavoro,
 * la provano i controlli sul PC (host/test.c). */
static void prova_rec(void)
{
    long t0;
    u32  preso, atteso;

    say("");
    say("=== prova 4: registrazione dall'ingresso ===");
    ok(arec_available(), "l'ingresso e' dichiarato disponibile");
    sayn("--  sorgente (0 cartuccia, 1 CODEC)", (long)arec_codec());
    if (!arec_codec()) {
        say("--  su questa macchina si registra dalla porta cartuccia,");
        say("--  che l'emulatore non ha: niente da provare qui");
        return;
    }

    ok(arec_prepare(32768u), "buffer di registrazione pronto");
    arec_start(0);
    okn(arec_state() == AR_REC, "registrazione avviata, stato", (long)arec_state());

    /* Si svuota ogni dieci millesimi, come fa il ciclo della finestra di
     * registrazione: chiamare arec_drain() a raffica vuol dire martellare
     * l'XBIOS per niente, e il buffer di mezzo secondo e' li' apposta. */
    t0 = now200();
    while (now200() - t0 < 100) { arec_drain(); wait200(2); }
    arec_stop();

    preso  = arec_len();
    atteso = (u32)audio_rate() / 2u;
    sayn("--  campioni catturati", (long)preso);
    sayn("--  attesi in mezzo secondo", (long)atteso);
    okn(preso > atteso - atteso / 6u && preso < atteso + atteso / 6u,
        "il DMA ha catturato alla frequenza giusta", (long)preso);
    say("--  il contenuto e' silenzio: Hatari non emula un ingresso audio");

    Supexec(dma_peek);
    okn(g_dmactrl == 3, "la riproduzione e' ripartita dopo lo stop",
        (long)g_dmactrl);
    {
        u32 f1, f2;
        f1 = g_frame;
        wait200(10);
        Supexec(dma_peek);
        f2 = g_frame;
        ok(f1 != f2, "e il puntatore del DMA avanza di nuovo");
    }
    ok(arec_to_slot(1, audio_rate()), "il registrato finisce in uno slot");
    arec_free();
}

/* ------------------------------------------------------------- avvio */

int main(void)
{
    long big;
    char cmd[12];
    int  h, n = 0;

    say("");
    say("MIDITRAK ST - banco di prova sulla macchina");

    big = Malloc(-1L);
    if (big < (long)MT_ARENA_MIN) { say("KO  memoria insufficiente"); return 1; }
    big -= 16384L;
    if (big > (long)MT_ARENA_MAX) big = (long)MT_ARENA_MAX;
    g_arena = (void *)Malloc(big);
    if (!g_arena || !pool_init(g_arena, (u32)big)) { say("KO  arena non creata"); return 1; }
    sayn("--  arena, blocchi da 256 byte", (long)pool_total());

    song_init(&g_song);
    midi_init();
    audio_init(0);
    arec_init();
    play_init(&g_play, &g_song, PLAY_HZ);

    Supexec(mfp_peek);
    sayn("--  MFP prima di noi: TACR", (long)g_tacr);
    sayn("--  MFP prima di noi: TADR", (long)g_tadr);
    sayn("--  MFP prima di noi: IERA", (long)g_iera);
    sayn("--  MFP prima di noi: IMRA", (long)g_imra);

    /* Il primo giro di misura si butta sempre: finche' la macchina non e'
     * a regime il numero non vale niente. */
    (void)dbg_bench();
    sayn("--  giri/mezzo sec prima del clock", dbg_bench());

    clock_start(&g_play, &g_song, PLAY_HZ);
    g_t_inizio = now200();

    /* IL RIFERIMENTO SI PRENDE QUI, a clock acceso e sequencer fermo, non
     * prima. Motivo: su Falcon le misure prese prima di clock_start danno
     * la meta' di quelle prese dopo, e non e' la CPU che accelera - e'
     * l'orologio di sistema che prima non e' attendibile. Che dopo lo sia
     * non e' un'opinione: la frequenza del DMA misurata usando _hz_200
     * come base dei tempi torna a 6220 byte/s contro i 6258 che il
     * convertitore consuma davvero, e quello e' un orologio hardware.
     * Tutti i costi qui sotto sono quindi riferiti alla macchina a riposo
     * col clock acceso, che e' poi la condizione in cui sta un sequencer
     * quando non suona. */
    (void)dbg_bench();
#if defined(MTDEBUG) && defined(ATARI)
    if (audio_engine()) {
        audio_dbg_fill(0);            /* senza nemmeno il rifornimento */
        g_vuoto = dbg_bench();
        sayn("--  giri/mezzo sec a riposo, clock acceso", g_vuoto);
        audio_dbg_fill(1);
        quanto("col rifornimento del DMA nel VBL", dbg_bench());
    } else
#endif
    {
        g_vuoto = dbg_bench();
        sayn("--  giri/mezzo sec a riposo, clock acceso", g_vuoto);
    }
    sayn("--  clock del sequencer, Hz", (long)clock_real_hz());
    /* per ritrovare una funzione se la macchina si blocca: la differenza
     * fra questo indirizzo e quello in build/MTEST.map e' la rilocazione */
    sayn("--  indirizzo di midi_service", (long)(void *)&midi_service);

    memset(cmd, 0, sizeof(cmd));
    h = fio_open("C:\\MTEST.CMD");
    if (h >= 0) { n = (int)fio_read(h, cmd, 8); fio_close(h); }
    if (n < 1) cmd[0] = 'T';
    for (n = 0; n < 8; n++) if (cmd[n] < 'A') { cmd[n] = 0; break; }
    cmd[0] = (char)(cmd[0] & ~0x20);        /* maiuscolo */
    (void)Cconws("--  prova richiesta: "); say(cmd);

    if (cmd[0] == 'O' || cmd[0] == 'T') prova_out();
    if (cmd[0] == 'I' || cmd[0] == 'T') prova_in();
    if (cmd[0] == 'D' || cmd[0] == 'T') prova_suono();
    if (cmd[0] == 'R' || cmd[0] == 'T') prova_rec();

    /* stesso ordine di main.c: le note prima del clock, e si aspetta che
     * la coda arrivi sul filo */
    play_stop(&g_play, &g_song);
    {
        long t0 = now200();
        while (midi_tx_pending() && now200() - t0 < 100) ;
    }
    clock_stop();
    audio_exit();
    arec_free();
    if (g_arena) Mfree(g_arena);

    say("");
    sayn("--  tempo di sistema trascorso, in 200esimi", now200() - g_t_inizio);
    sayn("--  controlli", (long)g_n);
    sayn("--  falliti",   (long)g_bad);
    say(g_bad ? "FINE con errori" : "FINE tutto a posto");
    return g_bad ? 1 : 0;
}
