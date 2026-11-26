/*  demo.c - il brano dimostrativo, quello che si sente senza avere
 *  niente attaccato alla macchina.
 *
 *  PERCHE' ESISTE. Un sequencer MIDI appena avviato e' muto per
 *  costruzione: manda note sulla presa MIDI, e se all'altro capo non c'e'
 *  uno strumento non si sente niente. Chi prova MIDITRAK per la prima
 *  volta su un Atari senza expander vedrebbe scorrere il cursore nel
 *  silenzio, e non saprebbe dire se il programma funziona o no. Il brano
 *  dimostrativo toglie l'equivoco: la batteria suona dai CAMPIONI, cioe'
 *  dall'altoparlante della macchina, e le tre tracce MIDI (basso,
 *  accordi, melodia) si aggiungono soltanto se c'e' qualcosa in ascolto
 *  sul filo. Senza strumenti si sente una batteria; con uno strumento si
 *  sente un pezzo.
 *
 *  PERCHE' NON E' UN FILE. Un .MTS dimostrativo andrebbe distribuito
 *  accanto al .PRG insieme a quattro WAV: cinque file da non perdere.
 *  Misurato: queste tabelle e questo codice pesano 3028 byte nel binario,
 *  cioe' quanto peserebbero i quattro WAV su disco (2,7 KB di dati piu'
 *  le intestazioni) - il vantaggio NON e' il risparmio di byte. Il
 *  vantaggio e' che il programma resta un unico file che gira anche da
 *  floppy protetto in scrittura, e che i suoni nascono GIA' alla
 *  frequenza del motore, che cambia da macchina a macchina (4800 Hz
 *  sullo ST col trucco dello YM, 6258 sullo STE col DMA): niente
 *  riconversione al caricamento e niente perdita di qualita'.
 *
 *  QUANTO COSTA IN MEMORIA, sullo STE a 6258 Hz: 3328 byte di campioni
 *  (13 blocchi) e 2048 di eventi (8 chunk per 247 eventi), cioe' 5,3 KB
 *  in tutto. Su un 520ST con 400 KB liberi e' l'1,3%.
 *
 *  TUTTO IN INTERI. Nessuna virgola mobile: il 68000 non ha l'unita' in
 *  virgola mobile e l'emulazione software si porterebbe dentro il binario
 *  qualche KB di libreria per calcolare quattro suoni percussivi. Il seno
 *  e' approssimato con due parabole (y = 4t(1-t) sulla semionda: a
 *  orecchio, su un suono di cassa, non si distingue da un seno vero),
 *  l'inviluppo e' una moltiplicazione e una divisione, il rumore e' un
 *  generatore congruenziale lineare.
 *
 *  IL BRANO. Otto battute in 4/4 a 112 bpm, giro di accordi La minore -
 *  Fa - Do - Sol, con l'ottava battuta che fa da riempimento; i
 *  localizzatori sono messi sulle otto battute e il loop e' acceso, cosi'
 *  premendo la barra spaziatrice il pezzo gira da solo. Quattro tracce
 *  usate su trentadue, circa 230 eventi: 2 KB di memoria.
 */
#include "demo.h"
#include "audio.h"
#include "str.h"
#include <string.h>

#define D_BARS    8
#define D_TK16    (MT_PPQN / 4)         /* un sedicesimo = 24 tick  */
#define D_TK8     (MT_PPQN / 2)         /* un ottavo     = 48 tick  */
#define D_TKBAR   (MT_PPQN * 4)         /* una battuta   = 384 tick */

#define T_DRUM    1
#define T_BASS    2
#define T_CHORD   3
#define T_LEAD    4

static int g_slots;

u32 demo_bars(void)  { return D_BARS; }
int demo_slots(void) { return g_slots; }

/* ------------------------------------------------- i quattro suoni */

static s8 sat(int v)
{
    if (v >  127) return  127;
    if (v < -128) return -128;
    return (s8)v;
}

static u32 g_seed = 0x13579BDFu;

static int rumore(void)
{
    g_seed = g_seed * 1103515245u + 12345u;
    return (int)((g_seed >> 20) & 0xFFu) - 128;
}

/* Seno approssimato: fase in 1024esimi di giro, risultato -127..127.
 * Sulla semionda y = 4t(1-t), che e' una parabola: il massimo errore
 * rispetto a un seno vero e' il 5% circa, e su una percussione non si
 * sente. Costa due moltiplicazioni e una divisione intera. */
static int seno(u32 fase)
{
    u32 h = fase & 511u;
    int v = (int)((h * (512u - h)) / 516u);
    return (fase & 512u) ? -v : v;
}

/* Cassa: seno che scende da 120 a 45 Hz mentre l'ampiezza si spegne con
 * legge quadratica, piu' 5 ms di rumore in testa che fanno il "colpo"
 * (senza, su un altoparlante piccolo, la cassa non si sente affatto). */
static void fai_cassa(s8 *p, u32 n, u32 rate)
{
    u32 i, fase = 0, att = rate / 200u;
    for (i = 0; i < n; i++) {
        u32 r = n - i;
        u32 f = 45u + (75u * r) / n;
        int env = (int)(((127u * r) / n) * r / n);
        int v = (seno((fase >> 6) & 1023u) * env) / 127;
        if (att && i < att) v += (rumore() * (int)(att - i)) / (int)(att * 3u);
        p[i] = sat(v);
        fase += (65536u * f) / rate;
    }
}

/* Rullante: corpo a 185 Hz (inviluppo quadratico) piu' rumore passa-alto
 * con inviluppo lineare, che dura di piu' ed e' la parte che si riconosce. */
static void fai_rullante(s8 *p, u32 n, u32 rate)
{
    u32 i, fase = 0, inc = (65536u * 185u) / rate;
    int prec = 0;
    for (i = 0; i < n; i++) {
        u32 r = n - i;
        int enb = (int)(((127u * r) / n) * r / n);
        int enn = (int)((127u * r) / n);
        int ru = rumore();
        int hp = (ru - prec) / 2;
        prec = ru;
        p[i] = sat((seno((fase >> 6) & 1023u) * enb) / 300 + (hp * enn) / 100);
        fase += inc;
    }
}

/* Charleston: solo rumore passa-alto (la differenza fra due campioni
 * consecutivi: un filtro a un polo che costa una sottrazione) con
 * inviluppo quadratico corto. */
static void fai_charleston(s8 *p, u32 n)
{
    u32 i;
    int prec = 0;
    for (i = 0; i < n; i++) {
        u32 r = n - i;
        int env = (int)(((110u * r) / n) * r / n);
        int ru = rumore();
        int hp = ru - prec;
        prec = ru;
        p[i] = sat((hp * env) / 220);
    }
}

/* Battito di mani: tre colpi secchi a 7 ms di distanza e poi una coda.
 * E' il modo classico di farlo, e serve perche' un colpo solo di rumore
 * suona come un charleston, non come delle mani. */
static void fai_battito(s8 *p, u32 n, u32 rate)
{
    u32 i, sp = rate * 7u / 1000u;
    int prec = 0;
    if (sp < 1u) sp = 1u;
    if (n < 5u * sp) sp = n / 5u ? n / 5u : 1u;
    for (i = 0; i < n; i++) {
        int env, ru = rumore(), hp;
        if (i < 3u * sp) {
            u32 d = i % sp;
            env = (int)((127u * (sp - d)) / sp);
        } else {
            u32 d = i - 3u * sp, l = n - 3u * sp;
            env = (int)(((100u * (l - d)) / l) * (l - d) / l);
        }
        hp = (ru - prec) / 2;
        prec = ru;
        p[i] = sat((hp * env) / 100);
    }
}

/* I quattro slot. Le lunghezze sono in millesimi di secondo, cosi' il
 * suono dura lo stesso su qualunque macchina anche se la frequenza del
 * motore cambia. */
static const struct { u16 ms; u8 vol; const char *nome; } d_smp[4] = {
    { 140, 118, "CASSA"   },
    { 120, 104, "RULLANTE"},
    {  45,  74, "CHARLEST"},
    { 130,  90, "BATTITO" }
};

static int fai_suoni(void)
{
    u32 rate = audio_rate();
    int i, fatti = 0;

    if (!rate) rate = 12500u;
    g_seed = 0x13579BDFu;                /* sempre gli stessi suoni */

    for (i = 0; i < 4; i++) {
        u32 n = (rate * d_smp[i].ms) / 1000u;
        s8 *p;
        if (n < 32u) n = 32u;
        p = audio_slot_make(i, n, d_smp[i].nome);
        if (!p) continue;
        switch (i) {
        case 0: fai_cassa(p, n, rate);      break;
        case 1: fai_rullante(p, n, rate);   break;
        case 2: fai_charleston(p, n);       break;
        default: fai_battito(p, n, rate);   break;
        }
        audio_slot(i)->vol = d_smp[i].vol;
        fatti++;
    }
    return fatti;
}

/* ------------------------------------------------------- il brano */

/* Un carattere per ogni sedicesimo: 'x' colpo forte, 'o' colpo piano,
 * '.' silenzio. Quattro disegni di battuta, usati nell'ordine di d_ord:
 * la quarta e' il riempimento dell'ultima battuta. */
static const char *const d_cassa[4] = {
    "x.......x..x....",
    "x.......x..x..x.",
    "x...x...x..x....",
    "x..x....x.x.x..."
};
static const char *const d_rull[4] = {
    "....x.......x...",
    "....x.......x..o",
    "....x......xx...",
    "....x...o..xx.xo"
};
static const char *const d_char[4] = {
    "o.o.o.o.o.o.o.o.",
    "o.o.o.o.o.o.o.oo",
    "o.oxo.o.o.oxo.o.",
    "oxoxoxoxoxoxoxox"
};
static const char *const d_batt[4] = {
    "................",
    "............x...",
    "....x...........",
    "............x..x"
};
static const u8 d_ord[D_BARS] = { 0, 1, 0, 2, 0, 1, 0, 3 };

/* Le note dei quattro suoni. Non sono le quattro di fila della mappa
 * standard (36..39) ma quelle della batteria General MIDI: cassa 36,
 * rullante 38, charleston chiuso 42, battito 39. Cosi' la traccia suona
 * giusta anche se la si porta sull'uscita MIDI o si esporta il brano in un
 * file .MID, e la mappa nota->slot la rimette a posto demo_make(): la demo
 * NON deve dipendere dalla mappa che l'utente aveva impostato prima, o i
 * colpi uscirebbero dagli slot sbagliati. */
#define N_CASSA  36
#define N_RULL   38
#define N_CHAR   42
#define N_BATT   39

/* basso: tonica, tonica, quinta, ottava - e un giro di accordi La minore */
static const u8  b_root[D_BARS] = { 45, 41, 48, 43, 45, 41, 48, 43 };
static const u8  b_step[4] = { 0, 3, 4, 6 };
static const u8  b_off [4] = { 0, 0, 7, 12 };
static const u16 b_dur [4] = { 96, 40, 40, 40 };
static const u8  b_vel [4] = { 98, 80, 86, 76 };

static const u8 c_voce[4][3] = { { 57, 60, 64 },     /* La minore */
                                 { 53, 57, 60 },     /* Fa        */
                                 { 55, 60, 64 },     /* Do        */
                                 { 55, 59, 62 } };   /* Sol       */
static const u8 c_ord[D_BARS] = { 0, 1, 2, 3, 0, 1, 2, 3 };

/* melodia: battuta, ottavo dentro la battuta, nota, durata in ottavi */
static const u8 m_mel[][4] = {
    { 0, 0, 69, 2 }, { 0, 2, 72, 1 }, { 0, 3, 71, 1 }, { 0, 4, 69, 2 },
    { 1, 0, 72, 2 }, { 1, 2, 71, 1 }, { 1, 3, 69, 1 }, { 1, 4, 65, 3 },
    { 2, 0, 67, 1 }, { 2, 1, 69, 1 }, { 2, 2, 72, 2 }, { 2, 4, 76, 3 },
    { 3, 0, 74, 2 }, { 3, 2, 72, 1 }, { 3, 3, 71, 1 }, { 3, 4, 67, 2 },
    { 4, 0, 69, 2 }, { 4, 2, 72, 1 }, { 4, 3, 74, 1 }, { 4, 4, 76, 3 },
    { 5, 0, 77, 2 }, { 5, 2, 76, 1 }, { 5, 3, 74, 1 }, { 5, 4, 72, 2 },
    { 6, 0, 76, 1 }, { 6, 1, 74, 1 }, { 6, 2, 72, 2 }, { 6, 4, 71, 2 },
    { 6, 6, 69, 2 },
    { 7, 0, 71, 2 }, { 7, 2, 67, 2 }, { 7, 4, 69, 4 }
};
#define M_NOTE (int)(sizeof(m_mel) / sizeof(m_mel[0]))

static int metti(Track *tr, u32 at, u8 kind, u8 a, u8 b, u16 dur)
{
    Event e;
    e.delta = 0;
    e.dur   = dur;
    e.kind  = kind;
    e.a     = a;
    e.b     = b;
    e.flag  = 0;
    return trk_append(tr, at, &e);
}

static void prepara(Track *tr, const char *nome, u8 chan, u8 prog, u8 port)
{
    scpy(tr->name, nome, MT_NAMELEN);
    tr->chan  = chan;
    tr->prog  = prog;
    tr->port  = port;
    tr->flags = TRF_USED;
}

/* un colpo di batteria: 'x' forte, 'o' piano, '.' niente */
static int colpo(Track *tr, u32 at, const char *pat, int st, u8 nota,
                 u8 forte, u8 piano)
{
    char c = pat[st];
    if (c == 'x') return metti(tr, at, EV_NOTE, nota, forte, D_TK16);
    if (c == 'o') return metti(tr, at, EV_NOTE, nota, piano, D_TK16);
    return 1;
}

int demo_make(Song *s)
{
    int b, st, i, ok = 1;
    u32 at;

    /* prima si libera, poi si alloca: i campioni devono trovare la memoria
     * del brano precedente gia' restituita, non doverci convivere */
    for (i = 0; i < MT_TRACKS; i++) trk_clear(&s->trk[i]);
    edit_clip_forget();
    song_init(s);

    g_slots = fai_suoni();
    audio_set_map(N_CASSA, 0);
    audio_set_map(N_RULL,  1);
    audio_set_map(N_CHAR,  2);
    audio_set_map(N_BATT,  3);

    scpy(s->name, "DEMO", 16);
    s->tempo16    = 112 * 16;
    s->loop_start = 0;
    s->loop_end   = D_BARS * D_TKBAR;
    s->loop_on    = 1;

    prepara(&s->trk[T_DRUM],  "Batteria", 9, 255, PORT_SMPL);
    prepara(&s->trk[T_BASS],  "Basso",    0,  33, PORT_MIDI);
    prepara(&s->trk[T_CHORD], "Accordi",  1,   4, PORT_MIDI);
    prepara(&s->trk[T_LEAD],  "Melodia",  2,  81, PORT_MIDI);

    /* traccia master: il tempo scritto come evento, cosi' si vede nella
     * vista eventi ed esce anche nel MIDI file esportato */
    ok &= metti(&s->trk[0], 0, EV_TEMPO, 0, 0, (u16)(112 * 16));
    ok &= metti(&s->trk[0], 0, EV_SIG, 4, 4, 0);

    /* batteria: battuta per battuta e passo per passo, cosi' i tick
     * crescono sempre e ogni evento entra in coda a costo costante */
    for (b = 0; b < D_BARS; b++) {
        const char *pc = d_cassa[d_ord[b]], *pr = d_rull[d_ord[b]];
        const char *ph = d_char[d_ord[b]],  *pb = d_batt[d_ord[b]];
        for (st = 0; st < 16; st++) {
            Track *tr = &s->trk[T_DRUM];
            at = (u32)b * D_TKBAR + (u32)st * D_TK16;
            ok &= colpo(tr, at, pc, st, N_CASSA, 115, 84);
            ok &= colpo(tr, at, pr, st, N_RULL,  110, 70);
            ok &= colpo(tr, at, ph, st, N_CHAR,   96, 58);
            ok &= colpo(tr, at, pb, st, N_BATT,  100, 72);
        }
    }

    /* basso */
    for (b = 0; b < D_BARS; b++)
        for (i = 0; i < 4; i++) {
            at = (u32)b * D_TKBAR + (u32)b_step[i] * D_TK8;
            ok &= metti(&s->trk[T_BASS], at, EV_NOTE,
                        (u8)(b_root[b] + b_off[i]), b_vel[i], b_dur[i]);
        }

    /* accordi: due colpi per battuta, sul primo e sul terzo quarto */
    for (b = 0; b < D_BARS; b++)
        for (st = 0; st < 2; st++) {
            const u8 *v = c_voce[c_ord[b]];
            at = (u32)b * D_TKBAR + (u32)st * (D_TKBAR / 2);
            for (i = 0; i < 3; i++)
                ok &= metti(&s->trk[T_CHORD], at, EV_NOTE, v[i],
                            (u8)(st ? 64 : 74), (u16)(D_TKBAR / 2 - 8));
        }

    /* melodia */
    for (i = 0; i < M_NOTE; i++) {
        at = (u32)m_mel[i][0] * D_TKBAR + (u32)m_mel[i][1] * D_TK8;
        ok &= metti(&s->trk[T_LEAD], at, EV_NOTE, m_mel[i][2], 92,
                    (u16)(m_mel[i][3] * D_TK8 - 6));
    }

    for (i = 0; i < MT_TRACKS; i++) trk_recalc(&s->trk[i]);
    s->dirty = 0;
    return ok;
}
