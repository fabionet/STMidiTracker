/*  host/test.c - banco di prova del nucleo portabile.
 *  Gira su Linux/gcc: verifica pool, modello dati, editing, SMF, WAV e
 *  formato nativo senza bisogno di un Atari o di un emulatore.
 *      make host && ./dist/mttest
 */
#include "mt.h"
#include "smf.h"
#include "wav.h"
#include "sfile.h"
#include "play.h"
#include "midi.h"
#include "audio.h"
#include "clock.h"
#include "arec.h"
#include "str.h"
#include "menu.h"
#include "demo.h"
#include "fio.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int g_fail = 0, g_run = 0;

#define CHECK(c,msg) do {                                             \
        g_run++;                                                      \
        if (!(c)) { printf("  FALLITO: %s  (%s:%d)\n", msg,           \
                           __FILE__, __LINE__); g_fail++; }           \
    } while (0)

#define CHECKEQ(got,exp,msg) do {                                     \
        long _g = (long)(got), _e = (long)(exp);                      \
        g_run++;                                                      \
        if (_g != _e) { printf("  FALLITO: %s  atteso %ld, ottenuto %ld"\
                        "  (%s:%d)\n", msg, _e, _g, __FILE__, __LINE__);\
                        g_fail++; }                                   \
    } while (0)

static unsigned char g_arena[600 * 1024];
static s8 g_rend[320 * 1024];     /* 8 battute di suono mixato */
static Song g_song;

static void arena_reset(void)
{
    memset(g_arena, 0, sizeof(g_arena));
    if (!pool_init(g_arena, sizeof(g_arena))) { printf("pool_init KO\n"); exit(1); }
    edit_clip_forget();        /* gli indici vecchi non valgono piu' */
    song_init(&g_song);
}

static Event mknote(u8 pitch, u8 vel, u16 dur)
{
    Event e;
    memset(&e, 0, sizeof(e));
    e.kind = EV_NOTE; e.a = pitch; e.b = vel; e.dur = dur;
    return e;
}

/* elenco dei tick di una traccia, per confronti */
static int collect(Track *tr, u32 *out, u8 *pitch, int max)
{
    TrkIter it; Event *e; int n = 0;
    if (trk_first(tr, &it)) do {
        e = trk_event(&it);
        if (e->kind == EV_NOP) continue;
        if (n < max) { out[n] = it.abs; if (pitch) pitch[n] = e->a; }
        n++;
    } while (trk_next(&it));
    return n;
}

/* ---------------------------------------------------------------- pool */
static void t_pool(void)
{
    u16 a, b, c;
    u32 tot;
    printf("pool: allocatore a blocchi\n");
    arena_reset();
    tot = pool_total();
    CHECK(tot > 1000, "arena da 600 KB -> oltre 1000 blocchi");
    CHECKEQ(pool_used(), 0, "parte vuota");

    a = pool_alloc(1); b = pool_alloc(1); c = pool_alloc(4);
    CHECK(a != MT_NIL && b != MT_NIL && c != MT_NIL, "tre allocazioni riuscite");
    CHECK(a != b, "blocchi distinti");
    CHECKEQ(pool_used(), 6, "6 blocchi occupati");
    CHECK(pool_ptr(a) != pool_ptr(b), "puntatori distinti");
    CHECK((char *)pool_ptr(c) - (char *)pool_ptr(a) != 0, "corsa contigua a parte");

    pool_free(b, 1);
    CHECKEQ(pool_used(), 5, "liberato un blocco");
    CHECKEQ(pool_alloc(1), b, "il blocco liberato viene riusato");

    pool_free(a, 1); pool_free(b, 1); pool_free(c, 4);
    CHECKEQ(pool_used(), 0, "tutto liberato");
    CHECKEQ(pool_largest_run(), tot, "nessuna frammentazione residua");

    /* esaurimento controllato */
    { u32 n = 0; while (pool_alloc(1) != MT_NIL) n++;
      CHECKEQ(n, tot, "si allocano esattamente tutti i blocchi");
      CHECKEQ(pool_alloc(1), MT_NIL, "poi fallisce senza crollare"); }
}

/* ------------------------------------------------------------ modello */
static void t_track(void)
{
    Track *tr;
    Event e;
    u32 tick[64]; u8 pit[64];
    int n, i;
    TrkIter it;

    printf("song: inserimento, ordine, cancellazione\n");
    arena_reset();
    tr = &g_song.trk[1];

    /* inserimento in coda: 100 note a distanza di una croma */
    for (i = 0; i < 100; i++) {
        e = mknote((u8)(60 + (i % 12)), 100, 24);
        CHECK(trk_append(tr, (u32)i * 48u, &e), "append");
    }
    CHECKEQ(tr->nev, 100, "100 eventi");
    CHECKEQ(trk_chunks(tr), (100 + 30) / 31, "chunk allocati = ceil(100/31)");
    CHECKEQ(tr->len, 99u * 48u + 24u, "lunghezza = ultimo evento + durata");
    CHECKEQ(tr->last, 99u * 48u, "ultimo tick");

    /* scansione: i tick devono tornare esatti */
    n = collect(tr, tick, pit, 64);
    CHECKEQ(n, 100, "la scansione trova 100 eventi");
    CHECKEQ(tick[0], 0, "primo a 0");
    CHECKEQ(tick[1], 48, "secondo a 48");
    CHECKEQ(tick[63], 63u * 48u, "sessantaquattresimo al posto giusto");

    /* inserimento in mezzo, fuori ordine */
    e = mknote(72, 90, 12);
    CHECK(trk_insert(tr, 25, &e), "insert a 25");
    e = mknote(73, 90, 12);
    CHECK(trk_insert(tr, 1, &e), "insert a 1");
    CHECKEQ(tr->nev, 102, "102 eventi");
    n = collect(tr, tick, pit, 64);
    CHECKEQ(tick[0], 0,  "ordine: 0");
    CHECKEQ(tick[1], 1,  "ordine: 1");
    CHECKEQ(tick[2], 25, "ordine: 25");
    CHECKEQ(tick[3], 48, "ordine: 48");
    CHECKEQ(pit[1], 73,  "la nota a 1 e' quella giusta");
    CHECKEQ(pit[2], 72,  "la nota a 25 e' quella giusta");

    /* i tick non devono essere cambiati per gli eventi successivi */
    for (i = 3; i < 64; i++)
        if (tick[i] != (u32)(i - 2) * 48u) { CHECK(0, "tick spostati dall'insert"); break; }
    CHECK(i == 64, "insert non sposta gli eventi seguenti");

    /* cancellazione: l'evento a 25 */
    CHECK(trk_seek(tr, 25, &it), "seek 25");
    CHECKEQ(it.abs, 25, "seek trova 25");
    trk_delete(tr, &it);
    CHECKEQ(tr->nev, 101, "101 eventi dopo delete");
    n = collect(tr, tick, pit, 64);
    CHECKEQ(tick[2], 48, "dopo il delete il successivo resta a 48");

    /* cancellare tutto deve restituire la memoria */
    trk_clear(tr);
    CHECKEQ(tr->nev, 0, "traccia svuotata");
    CHECKEQ(pool_used(), 0, "nessun blocco trattenuto");
}

static void t_bigdelta(void)
{
    Track *tr;
    Event e;
    TrkIter it;
    u32 big = 200000u;      /* oltre i 65535 tick rappresentabili */

    printf("song: salti oltre 16 bit (eventi NOP di riempimento)\n");
    arena_reset();
    tr = &g_song.trk[1];

    e = mknote(60, 100, 24);
    CHECK(trk_append(tr, 0, &e), "nota a 0");
    e = mknote(62, 100, 24);
    CHECK(trk_append(tr, big, &e), "nota a 200000");

    CHECK(trk_seek(tr, big, &it), "seek al tick lontano");
    CHECKEQ(it.abs, big, "il tick assoluto e' ricostruito esatto");
    CHECKEQ(trk_event(&it)->a, 62, "ed e' la nota giusta");
    CHECKEQ(tr->last, big, "last aggiornato");

    /* inserimento nel mezzo del vuoto */
    e = mknote(64, 100, 24);
    CHECK(trk_insert(tr, 100000u, &e), "insert nel vuoto");
    CHECK(trk_seek(tr, 100000u, &it), "seek a 100000");
    CHECKEQ(it.abs, 100000u, "posizione esatta");
    CHECK(trk_seek(tr, big, &it), "il lontano e' ancora al suo posto");
    CHECKEQ(it.abs, big, "e non si e' spostato");
}

/* ------------------------------------------------------------ editing */
static void t_edit(void)
{
    Track *tr;
    Event e;
    u32 tick[32]; u8 pit[32];
    int n;

    printf("edit: quantizza, trasponi, velocity, cancella, appunti\n");
    arena_reset();
    tr = &g_song.trk[1];

    /* quattro note sbilenche attorno ai quarti (96 tick) */
    e = mknote(60, 100, 48); trk_append(tr, 3, &e);
    e = mknote(62, 100, 48); trk_append(tr, 90, &e);
    e = mknote(64, 100, 48); trk_append(tr, 197, &e);
    e = mknote(65, 100, 48); trk_append(tr, 300, &e);

    CHECKEQ(edit_quantize(tr, 0, 0xFFFFFFFFu, 96, 100, 0), 4, "4 note spostate");
    n = collect(tr, tick, pit, 32);
    CHECKEQ(n, 4, "sempre 4 note");
    CHECKEQ(tick[0], 0,   "3 -> 0");
    CHECKEQ(tick[1], 96,  "90 -> 96");
    CHECKEQ(tick[2], 192, "197 -> 192");
    CHECKEQ(tick[3], 288, "300 -> 288");

    /* quantizzazione al 50% */
    trk_clear(tr);
    e = mknote(60, 100, 48); trk_append(tr, 20, &e);
    edit_quantize(tr, 0, 0xFFFFFFFFu, 96, 50, 0);
    collect(tr, tick, pit, 32);
    CHECKEQ(tick[0], 10, "20 con forza 50% -> 10 (a meta' strada da 0)");

    /* trasposizione con saturazione */
    trk_clear(tr);
    e = mknote(60, 100, 48); trk_append(tr, 0, &e);
    e = mknote(125, 100, 48); trk_append(tr, 96, &e);
    CHECKEQ(edit_transpose(tr, 0, 0xFFFFFFFFu, 12, 0), 2, "2 note trasposte");
    collect(tr, tick, pit, 32);
    CHECKEQ(pit[0], 72, "60 + 12 = 72");
    CHECKEQ(pit[1], 127, "125 + 12 saturato a 127");

    /* velocity */
    CHECKEQ(edit_velocity(tr, 0, 0xFFFFFFFFu, -200, 0), 2, "velocity al minimo");
    { TrkIter it; trk_first(tr, &it); CHECKEQ(trk_event(&it)->b, 1, "velocity >= 1"); }

    /* durata al 50% */
    edit_length(tr, 0, 0xFFFFFFFFu, 50, 0);
    { TrkIter it; trk_first(tr, &it); CHECKEQ(trk_event(&it)->dur, 24, "48 -> 24"); }

    /* cancellazione per intervallo */
    trk_clear(tr);
    { int i; for (i = 0; i < 16; i++) { e = mknote((u8)(60 + i), 100, 24);
                                       trk_append(tr, (u32)i * 96u, &e); } }
    CHECKEQ(edit_delete_range(tr, 96 * 4, 96 * 8, 0), 4, "cancellate 4 note (battuta 2)");
    CHECKEQ(tr->nev, 12, "restano 12 note");
    n = collect(tr, tick, pit, 32);
    CHECKEQ(tick[3], 96 * 3, "prima della zona: invariato");
    CHECKEQ(tick[4], 96 * 8, "dopo la zona: NON si sposta");

    /* copia e incolla */
    CHECK(edit_copy(tr, 0, 96 * 4), "copia della prima battuta");
    CHECKEQ(edit_clip_count(), 4, "4 eventi negli appunti");
    CHECKEQ(edit_clip_len(), 96u * 4u, "lunghezza appunti = 1 battuta");
    CHECK(edit_paste(tr, 96 * 4, 0), "incolla sulla battuta 2 (vuota)");
    CHECKEQ(tr->nev, 16, "tornano 16 note");
    n = collect(tr, tick, pit, 32);
    CHECKEQ(tick[4], 96 * 4, "la copia parte a battuta 2");
    CHECKEQ(pit[4], 60, "ed e' la prima nota copiata");

    /* incolla sostitutivo: non deve accumulare */
    CHECK(edit_paste(tr, 96 * 4, 0), "secondo incolla, modo sostituisci");
    CHECKEQ(tr->nev, 16, "sostituisce, non somma");
    CHECK(edit_paste(tr, 96 * 4, 1), "terzo incolla, modo sovrapponi");
    CHECKEQ(tr->nev, 20, "sovrappone: +4");
}

static void t_stress(void)
{
    Track *tr;
    Event e;
    u32 i, n = 0, seed = 12345u;
    TrkIter it;
    u32 prev;
    int ordered = 1;

    printf("stress: 6000 inserimenti casuali, verifica ordine e tenuta\n");
    arena_reset();
    tr = &g_song.trk[1];

    for (i = 0; i < 6000u; i++) {
        seed = seed * 1103515245u + 12345u;
        e = mknote((u8)(36 + (seed >> 16) % 60), 100, 24);
        if (!trk_insert(tr, ((seed >> 8) % 20000u), &e)) break;
        n++;
    }
    CHECKEQ(n, 6000, "tutti gli inserimenti riusciti");
    CHECKEQ(tr->nev, n, "contatore eventi coerente");

    prev = 0;
    if (trk_first(tr, &it)) do {
        if (it.abs < prev) { ordered = 0; break; }
        prev = it.abs;
    } while (trk_next(&it));
    CHECK(ordered, "la traccia resta ordinata nel tempo");

    { u32 c = trk_chunks(tr), used = pool_used();
      CHECK(c <= used, "chunk contati <= blocchi occupati");
      printf("    6000 note: %u chunk, %u KB, riempimento medio %u%%\n",
             c, (unsigned)(c * MT_BLOCK / 1024),
             (unsigned)(n * 100u / (c * MT_EVPERCHUNK))); }

    trk_clear(tr);
    CHECKEQ(pool_used(), 0, "memoria restituita tutta");
}


/* =========================================== cattura dell'uscita MIDI */

#define CAPMAX 4096
static u8  g_cap[CAPMAX];
static u32 g_ncap;

static void cap_hook(u8 b) { if (g_ncap < CAPMAX) g_cap[g_ncap++] = b; }
static void cap_reset(void) { g_ncap = 0; }

/* Espande il running status: restituisce il numero di messaggi logici e
 * li scrive in msg[] come terne (status, d1, d2). */
static int cap_decode(u8 *msg, int max)
{
    u32 i = 0;
    int n = 0;
    u8  st = 0;
    while (i < g_ncap && n < max) {
        u8 b = g_cap[i];
        if (b >= 0x80) { st = b; i++; }
        if (!st) { i++; continue; }
        if ((st & 0xF0) == 0xC0 || (st & 0xF0) == 0xD0) {
            if (i >= g_ncap) break;
            msg[n * 3] = st; msg[n * 3 + 1] = g_cap[i++]; msg[n * 3 + 2] = 0;
        } else {
            if (i + 1 >= g_ncap) break;
            msg[n * 3] = st; msg[n * 3 + 1] = g_cap[i]; msg[n * 3 + 2] = g_cap[i + 1];
            i += 2;
        }
        n++;
    }
    return n;
}

static int count_msg(u8 want_st, int want_d1, int want_d2)
{
    static u8 m[3 * 512];
    int n = cap_decode(m, 512), i, c = 0;
    for (i = 0; i < n; i++) {
        if (m[i * 3] != want_st) continue;
        if (want_d1 >= 0 && m[i * 3 + 1] != (u8)want_d1) continue;
        if (want_d2 >= 0 && m[i * 3 + 2] != (u8)want_d2) continue;
        c++;
    }
    return c;
}

/* ------------------------------------------------------------- WAV */

static void le16(u8 *p, unsigned v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void le32(u8 *p, unsigned v) { p[0] = (u8)v; p[1] = (u8)(v >> 8);
                                      p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

/* scrive un WAV di prova: onda quadra, parametri a scelta */
static int make_wav(const char *path, unsigned rate, int bits, int chans,
                    unsigned frames)
{
    u8 h[44];
    unsigned i, c, dlen = frames * (unsigned)chans * (unsigned)(bits / 8);
    int fd = fio_create(path);
    if (fd < 0) return 0;
    memcpy(h, "RIFF", 4);      le32(h + 4, 36 + dlen);
    memcpy(h + 8, "WAVEfmt ", 8); le32(h + 16, 16);
    le16(h + 20, 1); le16(h + 22, (unsigned)chans);
    le32(h + 24, rate);
    le32(h + 28, rate * (unsigned)chans * (unsigned)(bits / 8));
    le16(h + 32, (unsigned)(chans * (bits / 8)));
    le16(h + 34, (unsigned)bits);
    memcpy(h + 36, "data", 4); le32(h + 40, dlen);
    fio_write(fd, h, 44);
    for (i = 0; i < frames; i++) {
        for (c = 0; c < (unsigned)chans; c++) {
            int v = ((i / 8) & 1) ? 100 : -100;
            if (bits == 8) { u8 b = (u8)(v + 128); fio_write(fd, &b, 1); }
            else { u8 b[2]; le16(b, (unsigned)(v * 256) & 0xFFFF); fio_write(fd, b, 2); }
        }
    }
    fio_close(fd);
    return 1;
}

static void t_wav(void)
{
    WavInfo wi;
    static s8 out[8192];
    int h;
    u32 n;

    printf("wav: lettura RIFF e conversione a 8 bit mono\n");

    /* 8 bit mono 22050, mezzo secondo */
    CHECK(make_wav("/tmp/mt_a.wav", 22050, 8, 1, 11025), "scrittura wav 8/mono");
    h = fio_open("/tmp/mt_a.wav");
    CHECK(h >= 0, "apertura");
    CHECKEQ(wav_probe(h, &wi), WAV_OK, "probe ok");
    CHECKEQ(wi.rate, 22050, "frequenza");
    CHECKEQ(wi.bits, 8, "bit");
    CHECKEQ(wi.chans, 1, "canali");
    CHECKEQ(wi.frames, 11025, "frame");
    n = wav_convert(h, &wi, 11025, out, sizeof(out));
    CHECK(n > 5400 && n < 5600, "22050 -> 11025 dimezza i campioni");
    CHECK(out[0] < -50, "primo campione negativo come la sorgente");
    fio_close(h);

    /* 16 bit stereo 44100 */
    CHECK(make_wav("/tmp/mt_b.wav", 44100, 16, 2, 4410), "scrittura wav 16/stereo");
    h = fio_open("/tmp/mt_b.wav");
    CHECKEQ(wav_probe(h, &wi), WAV_OK, "probe ok (16 bit stereo)");
    CHECKEQ(wi.bits, 16, "bit");
    CHECKEQ(wi.chans, 2, "canali");
    CHECKEQ(wi.frames, 4410, "frame");
    n = wav_convert(h, &wi, 12538, out, sizeof(out));
    CHECK(n > 1200 && n < 1320, "44100 -> 12538 riduce a circa un quarto");
    fio_close(h);

    /* file non WAV */
    { int fd = fio_create("/tmp/mt_c.wav"); fio_write(fd, "non un wav!!", 12);
      fio_close(fd); }
    h = fio_open("/tmp/mt_c.wav");
    CHECKEQ(wav_probe(h, &wi), WAV_ENOTRIFF, "un file qualunque viene rifiutato");
    fio_close(h);

    /* troncato a meta': non deve leggere oltre la fine */
    CHECK(make_wav("/tmp/mt_d.wav", 11025, 8, 1, 1000), "wav da troncare");
    { int fd = fio_open("/tmp/mt_d.wav"); s32 sz = fio_size(fd); fio_close(fd);
      CHECK(sz == 1044, "dimensione attesa"); }
    { /* taglia il file a 500 byte */
      int fd = fio_open("/tmp/mt_d.wav"); u8 tmp[500];
      int n2 = (int)fio_read(fd, tmp, 500); int fo;
      fio_close(fd);
      fo = fio_create("/tmp/mt_d.wav"); fio_write(fo, tmp, n2); fio_close(fo); }
    h = fio_open("/tmp/mt_d.wav");
    CHECKEQ(wav_probe(h, &wi), WAV_OK, "intestazione ancora valida");
    CHECK(wi.datalen <= 456, "la lunghezza dati viene corretta sul file reale");
    n = wav_convert(h, &wi, 11025, out, sizeof(out));
    CHECK(n <= 456, "la conversione si ferma ai dati esistenti");
    fio_close(h);
}

/* --------------------------------------------------- formato nativo */

static void t_sfile(void)
{
    Event e;
    Track *tr;
    u32 tick[32], tick2[32];
    u8  pit[32], pit2[32];
    int n1, n2, i;

    printf("mts: salvataggio e ricarica del formato nativo\n");
    arena_reset();
    audio_init(12538);

    tr = &g_song.trk[3];
    tr->flags |= TRF_USED;
    tr->chan = 7;
    tr->transpose = -5;
    tr->velscale = 80;
    memcpy(tr->name, "BASSO", 6);
    for (i = 0; i < 20; i++) {
        e = mknote((u8)(40 + i), (u8)(60 + i), (u16)(24 + i));
        trk_append(tr, (u32)i * 72u, &e);
    }
    e = mknote(0, 0, 0); e.kind = EV_TEMPO; e.dur = 140 * 16;
    trk_append(&g_song.trk[0], 0, &e);
    g_song.tempo16 = 140 * 16;
    g_song.sig_num = 3; g_song.sig_den = 4;
    g_song.loop_on = 1; g_song.loop_start = 96; g_song.loop_end = 96 * 9;
    memcpy(g_song.name, "PROVA", 6);
    n1 = collect(tr, tick, pit, 32);

    CHECKEQ(sf_save("/tmp/mt_song.mts", &g_song), SF_OK, "salvataggio");

    arena_reset();
    CHECKEQ(sf_load("/tmp/mt_song.mts", &g_song), SF_OK, "ricarica");
    tr = &g_song.trk[3];
    CHECKEQ(tr->nev, 20, "20 eventi ricaricati");
    CHECKEQ(tr->chan, 7, "canale conservato");
    CHECKEQ((int)(s8)tr->transpose, -5, "trasposizione conservata (con segno)");
    CHECKEQ(tr->velscale, 80, "velscale conservato");
    CHECK(!strcmp(tr->name, "BASSO"), "nome traccia conservato");
    CHECKEQ(g_song.tempo16, 140 * 16, "tempo conservato");
    CHECKEQ(g_song.sig_num, 3, "metro conservato");
    CHECKEQ(g_song.loop_end, 96u * 9u, "loop conservato");
    CHECK(!strcmp(g_song.name, "PROVA"), "nome brano conservato");
    CHECKEQ(g_song.trk[0].nev, 1, "evento di tempo sulla master");

    n2 = collect(tr, tick2, pit2, 32);
    CHECKEQ(n2, n1, "stesso numero di eventi");
    for (i = 0; i < n1; i++)
        if (tick[i] != tick2[i] || pit[i] != pit2[i]) break;
    CHECKEQ(i, n1, "tick e altezze identici all'originale");

    CHECKEQ(sf_load("/tmp/mt_nonesiste.mts", &g_song), SF_ENOFILE, "file assente segnalato");
    CHECKEQ(sf_load("/tmp/mt_c.wav", &g_song), SF_EMAGIC, "file estraneo rifiutato");
}

/* ------------------------------------------------------------- SMF */

static void t_smf(void)
{
    Event e;
    Track *tr;
    u32 tick[64], tick2[64];
    u8  pit[64], pit2[64];
    int n1, n2, i;
    u16 dur[64];

    printf("smf: esportazione e reimportazione Standard MIDI File\n");
    arena_reset();

    tr = &g_song.trk[1];
    tr->flags |= TRF_USED;
    tr->chan = 2;
    memcpy(tr->name, "PIANO", 6);
    for (i = 0; i < 24; i++) {
        e = mknote((u8)(60 + (i % 13)), (u8)(40 + i * 3), (u16)(12 + i * 4));
        trk_append(tr, (u32)i * 48u, &e);
    }
    /* un controller e un pitch bend, per verificarne la sopravvivenza */
    memset(&e, 0, sizeof(e)); e.kind = EV_CTRL; e.a = 7; e.b = 99;
    trk_insert(tr, 96, &e);
    memset(&e, 0, sizeof(e)); e.kind = EV_PBEND; e.a = 0; e.b = 70;
    trk_insert(tr, 192, &e);
    g_song.tempo16 = 100 * 16;

    n1 = 0;
    { TrkIter it; Event *p;
      if (trk_first(tr, &it)) do {
          p = trk_event(&it);
          if (p->kind != EV_NOTE) continue;
          tick[n1] = it.abs; pit[n1] = p->a; dur[n1] = p->dur; n1++;
      } while (trk_next(&it) && n1 < 64); }
    CHECKEQ(n1, 24, "24 note di partenza");

    CHECKEQ(smf_save("/tmp/mt_out.mid", &g_song), SMF_OK, "esportazione");

    arena_reset();
    CHECKEQ(smf_load("/tmp/mt_out.mid", &g_song), SMF_OK, "reimportazione");

    /* la traccia 1 del file ri-importato e' la prima con eventi */
    tr = 0;
    for (i = 1; i < MT_TRACKS; i++)
        if (g_song.trk[i].nev) { tr = &g_song.trk[i]; break; }
    CHECK(tr != 0, "una traccia con eventi e' stata creata");
    if (tr) {
        n2 = 0;
        { TrkIter it; Event *p;
          if (trk_first(tr, &it)) do {
              p = trk_event(&it);
              if (p->kind != EV_NOTE) continue;
              tick2[n2] = it.abs; pit2[n2] = p->a; n2++;
          } while (trk_next(&it) && n2 < 64); }
        CHECKEQ(n2, 24, "24 note ritrovate");
        for (i = 0; i < n2 && i < n1; i++)
            if (tick[i] != tick2[i] || pit[i] != pit2[i]) break;
        CHECKEQ(i, n1, "posizioni e altezze identiche dopo il giro completo");
        CHECKEQ(tr->chan, 2, "canale MIDI conservato");
        CHECK(!strcmp(tr->name, "PIANO"), "nome traccia conservato nel meta evento");
        /* durata della prima nota */
        { TrkIter it; trk_first(tr, &it);
          CHECKEQ(trk_event(&it)->dur, dur[0], "durata della prima nota conservata"); }
        /* controller e bend */
        { TrkIter it; Event *p; int nc = 0, nb = 0;
          if (trk_first(tr, &it)) do { p = trk_event(&it);
              if (p->kind == EV_CTRL && p->a == 7 && p->b == 99) nc++;
              if (p->kind == EV_PBEND && p->b == 70) nb++;
          } while (trk_next(&it));
          CHECKEQ(nc, 1, "il controller 7 e' sopravvissuto");
          CHECKEQ(nb, 1, "il pitch bend e' sopravvissuto"); }
    }
    CHECKEQ(g_song.tempo16, 100 * 16, "tempo riletto dal meta evento");

    /* formato 0: un solo MTrk con due canali -> due tracce */
    {
        u8 mid[] = {
            'M','T','h','d', 0,0,0,6, 0,0, 0,1, 0,96,
            'M','T','r','k', 0,0,0,0,
            /* ch 1 nota 60 on/off, ch 10 nota 38 on/off */
            0x00, 0x90, 60, 100,
            0x30, 0x80, 60, 64,
            0x00, 0x99, 38, 110,
            0x18, 0x89, 38, 64,
            0x00, 0xFF, 0x2F, 0x00
        };
        int fd;
        mid[20] = 0; mid[21] = (u8)(sizeof(mid) - 22);  /* lunghezza MTrk */
        fd = fio_create("/tmp/mt_f0.mid");
        fio_write(fd, mid, (s32)sizeof(mid));
        fio_close(fd);
    }
    arena_reset();
    CHECKEQ(smf_load("/tmp/mt_f0.mid", &g_song), SMF_OK, "importazione formato 0");
    { int used = 0, ch1 = -1, ch10 = -1;
      for (i = 1; i < MT_TRACKS; i++) if (g_song.trk[i].nev) {
          used++;
          if (g_song.trk[i].chan == 0) ch1 = i;
          if (g_song.trk[i].chan == 9) ch10 = i;
      }
      CHECKEQ(used, 2, "il formato 0 viene smistato su 2 tracce");
      CHECK(ch1 >= 0 && ch10 >= 0, "una traccia per canale 1 e una per canale 10");
      if (ch1 >= 0) { TrkIter it; trk_first(&g_song.trk[ch1], &it);
          CHECKEQ(trk_event(&it)->a, 60, "nota del canale 1");
          CHECKEQ(trk_event(&it)->dur, 48, "durata ricostruita dalla coppia on/off"); }
      if (ch10 >= 0) { TrkIter it; trk_first(&g_song.trk[ch10], &it);
          CHECKEQ(trk_event(&it)->a, 38, "nota del canale 10");
          CHECKEQ(trk_event(&it)->dur, 24, "durata ricostruita"); } }
}

/* -------------------------------------------------- riproduzione */

static Player g_pl;

static void t_play(void)
{
    Event e;
    Track *tr;
    int i;

    printf("play: clock, note off, mute, solo, loop, campioni\n");
    arena_reset();
    midi_init();
    midi_set_hook(cap_hook);
    audio_init(12538);

    tr = &g_song.trk[1];
    tr->flags |= TRF_USED;
    tr->chan = 0;
    e = mknote(60, 100, 48);
    trk_append(tr, 0, &e);
    e = mknote(64, 100, 48);
    trk_append(tr, 96, &e);

    play_init(&g_pl, &g_song, PLAY_HZ);
    clock_start(&g_pl, &g_song, PLAY_HZ);

    /* Precisione del clock: un secondo di interrupt a 120 BPM deve dare
      * esattamente 192 tick (120*96/60), qualunque sia PLAY_HZ. Scritto
      * cosi' la prova vale anche se si cambia la frequenza di sequenza. */
    g_song.tempo16 = 120 * 16;
    play_locate(&g_pl, &g_song, 0);
    play_set_tempo(&g_pl, &g_song, 120 * 16);
    cap_reset();
    play_start(&g_pl, &g_song, 0);
    clock_pump(PLAY_HZ);
    CHECKEQ(g_pl.tick, 192, "un secondo a 120 BPM/96 PPQN = 192 tick esatti");

    /* le due note devono essere partite e la prima essere stata spenta */
    CHECKEQ(count_msg(0x90, 60, 100), 1, "note on 60");
    CHECKEQ(count_msg(0x90, 60, 0), 1, "note off 60 (velocity 0)");
    CHECKEQ(count_msg(0x90, 64, 100), 1, "note on 64");
    CHECKEQ(count_msg(0x90, 64, 0), 1, "note off 64");
    CHECK(g_pl.noff == 0, "nessuno spegnimento rimasto pendente");

    /* il running status deve risparmiare byte: 4 messaggi in 3+2+2+2 byte */
    CHECKEQ(g_ncap, 9, "running status attivo: 9 byte per 4 messaggi");

    play_stop(&g_pl, &g_song);

    /* tempo doppio: meta' degli interrupt per gli stessi tick */
    play_locate(&g_pl, &g_song, 0);
    play_set_tempo(&g_pl, &g_song, 240 * 16);
    play_start(&g_pl, &g_song, 0);
    clock_pump(PLAY_HZ / 2);
    CHECKEQ(g_pl.tick, 192, "a 240 BPM bastano mezzo secondo di interrupt");
    play_stop(&g_pl, &g_song);

    /* mute */
    tr->flags |= TRF_MUTE;
    play_locate(&g_pl, &g_song, 0);
    play_set_tempo(&g_pl, &g_song, 120 * 16);
    cap_reset();
    play_start(&g_pl, &g_song, 0);
    clock_pump(2400);
    CHECKEQ(count_msg(0x90, 60, 100), 0, "traccia mutata: nessuna nota");
    play_stop(&g_pl, &g_song);
    tr->flags &= (u8)~TRF_MUTE;

    /* solo su un'altra traccia */
    g_song.trk[2].flags |= TRF_SOLO | TRF_USED;
    play_locate(&g_pl, &g_song, 0);
    cap_reset();
    play_start(&g_pl, &g_song, 0);
    clock_pump(2400);
    CHECKEQ(count_msg(0x90, 60, 100), 0, "solo altrove: la traccia 1 tace");
    play_stop(&g_pl, &g_song);
    g_song.trk[2].flags &= (u8)~TRF_SOLO;

    /* loop di una battuta: la nota a 0 deve ripartire */
    g_song.loop_on = 1;
    g_song.loop_start = 0;
    g_song.loop_end = 96;
    play_refresh(&g_pl, &g_song);
    play_locate(&g_pl, &g_song, 0);
    cap_reset();
    play_start(&g_pl, &g_song, 0);
    clock_pump(PLAY_HZ);
    CHECKEQ(count_msg(0x90, 60, 100), 2, "in 192 tick il loop di 96 suona 2 volte");
    CHECKEQ(count_msg(0x90, 64, 100), 0, "la nota fuori dal loop non suona");
    CHECK(g_pl.loopvalid, "i cursori di loop sono in cache dopo il primo giro");
    play_stop(&g_pl, &g_song);
    g_song.loop_on = 0;

    /* trasposizione e velscale di traccia */
    tr->transpose = 12;
    tr->velscale = 32;              /* meta' */
    play_locate(&g_pl, &g_song, 0);
    cap_reset();
    play_start(&g_pl, &g_song, 0);
    clock_pump(200);
    CHECKEQ(count_msg(0x90, 72, 50), 1, "nota trasposta di un'ottava e velocity dimezzata");
    play_stop(&g_pl, &g_song);
    tr->transpose = 0; tr->velscale = 64;

    /* campioni: traccia su porta campioni, nota 36 -> slot 0 */
    CHECKEQ(audio_load(0, "/tmp/mt_a.wav", 12538), WAV_OK, "campione caricato");
    CHECK(audio_slot(0)->len > 1000, "il campione ha dati");
    CHECKEQ(audio_note_slot(36), 0, "nota 36 mappata sullo slot 0");
    tr->port = PORT_SMPL;
    trk_clear(tr);
    for (i = 0; i < 4; i++) { e = mknote(36, 100, 24); trk_append(tr, (u32)i * 48u, &e); }
    audio_trig_reset();
    play_locate(&g_pl, &g_song, 0);
    cap_reset();
    play_start(&g_pl, &g_song, 0);
    clock_pump(2400);
    CHECKEQ(audio_trig_count(), 4, "4 attacchi di campione");
    CHECKEQ(count_msg(0x90, 36, -1), 0, "la traccia campioni non manda note MIDI");
    play_stop(&g_pl, &g_song);
    tr->port = PORT_MIDI;

    /* memoria dei campioni contabilizzata e restituita */
    CHECK(audio_bytes_used() > 0, "memoria campioni contabilizzata");
    audio_unload(0);
    CHECKEQ(audio_bytes_used(), 0, "slot liberato");

    clock_stop();
}

static void t_record(void)
{
    Track *tr;
    printf("rec: ingresso MIDI con running status -> eventi con durata\n");
    arena_reset();
    midi_init();
    midi_set_hook(cap_hook);
    audio_init(12538);

    g_song.rec_track = 5;
    play_init(&g_pl, &g_song, PLAY_HZ);
    clock_start(&g_pl, &g_song, PLAY_HZ);
    play_locate(&g_pl, &g_song, 0);
    play_start(&g_pl, &g_song, 1);
    rec_reset();

    /* due note suonate: la seconda in running status (status omesso) */
    midi_rx_push(0x90, 24); midi_rx_push(60, 24); midi_rx_push(100, 24);
    midi_rx_push(62, 48);   midi_rx_push(90, 48);          /* running status */
    midi_rx_push(60, 72);   midi_rx_push(0, 72);           /* off nota 60    */
    midi_rx_push(62, 120);  midi_rx_push(0, 120);          /* off nota 62    */
    CHECK(rec_drain(&g_pl, &g_song) > 0, "byte consumati");

    tr = &g_song.trk[5];
    CHECKEQ(tr->nev, 2, "2 note registrate");
    CHECK((tr->flags & TRF_USED) != 0, "la traccia risulta usata");
    { TrkIter it; Event *e;
      trk_first(tr, &it);
      e = trk_event(&it);
      CHECKEQ(it.abs, 24, "prima nota al tick di arrivo");
      CHECKEQ(e->a, 60, "altezza");
      CHECKEQ(e->b, 100, "velocity");
      CHECKEQ(e->dur, 48, "durata = 72 - 24");
      trk_next(&it);
      e = trk_event(&it);
      CHECKEQ(it.abs, 48, "seconda nota (running status)");
      CHECKEQ(e->a, 62, "altezza");
      CHECKEQ(e->dur, 72, "durata = 120 - 48"); }

    /* i messaggi realtime non devono sporcare la registrazione */
    midi_rx_push(0xF8, 130);
    midi_rx_push(0xFE, 130);
    rec_drain(&g_pl, &g_song);
    CHECKEQ(tr->nev, 2, "clock e active sensing ignorati");

    play_stop(&g_pl, &g_song);
    clock_stop();
}


/* ------------------------------------------- registrazione audio */

/* convertitore simulato: 200 campioni di silenzio, poi un'onda quadra,
 * poi di nuovo silenzio. Serve a provare soglia e taglio. */
static u32 g_adcpos;
static u8 fake_adc(void)
{
    u32 i = g_adcpos++;
    if (i < 200) return 128;                       /* silenzio   */
    if (i < 1200) return ((i / 10) & 1) ? 228 : 28; /* +-100      */
    return 128;                                    /* silenzio   */
}

static void t_arec(void)
{
    WavInfo wi;
    int h;
    u32 n;

    printf("arec: registrazione audio da campionatore (ADC simulato)\n");
    arena_reset();
    audio_init(12538);

    arec_set_adc(0);
    CHECKEQ(arec_init(), 0, "senza convertitore la registrazione e' indisponibile");
    CHECK(arec_why()[0] != 0, "e viene detto il perche'");

    arec_set_adc(fake_adc);
    CHECKEQ(arec_init(), 1, "col convertitore collegato e' disponibile");

    CHECK(arec_prepare(8192), "buffer da 8 KB allocato nel pool");
    CHECKEQ(arec_capacity(), 8192, "capacita' in byte");
    CHECK(pool_used() >= 32, "i blocchi risultano occupati");

    /* registrazione con soglia: i primi 200 campioni muti non entrano */
    g_adcpos = 0;
    arec_start(20);
    CHECKEQ(arec_state(), AR_ARM, "armata, in attesa di segnale");
    { int k; for (k = 0; k < 40; k++) audio_service(); }   /* 40*64 campioni */
    CHECKEQ(arec_state(), AR_REC, "scattata al superamento della soglia");
    arec_stop();
    n = arec_len();
    /* la soglia governa solo l'ATTACCO, come in un campionatore vero: una
     * volta partita la registrazione va avanti fino allo stop. Dei 2560
     * campioni letti devono mancare solo i 200 di silenzio iniziale. */
    CHECK(n > 2300 && n < 2400, "la soglia scarta i 200 campioni muti iniziali");
    CHECK(arec_data()[0] != 0, "il primo campione memorizzato e' segnale, non silenzio");

    /* picco */
    g_adcpos = 300;
    arec_start(0);
    { int k; for (k = 0; k < 4; k++) audio_service(); }
    arec_stop();
    CHECK(arec_peak() >= 95 && arec_peak() <= 105, "misuratore di picco attorno a 100");
    CHECKEQ(arec_peak(), 0, "la lettura del picco lo azzera (e' un VU)");

    /* taglio del silenzio in testa e in coda */
    g_adcpos = 0;
    arec_start(0);                       /* senza soglia: entra tutto */
    { int k; for (k = 0; k < 40; k++) audio_service(); }
    arec_stop();
    CHECK(arec_len() > 2000, "senza soglia entra anche il silenzio");
    n = arec_trim(10);
    CHECK(n > 900 && n < 1100, "il taglio riporta ai soli campioni utili");
    CHECK(arec_data()[0] != 0, "dopo il taglio si parte dal segnale");

    /* salvataggio in WAV e rilettura */
    CHECK(arec_save_wav("/tmp/mt_rec.wav", 12538), "salvato come WAV");
    h = fio_open("/tmp/mt_rec.wav");
    CHECK(h >= 0, "il file esiste");
    CHECKEQ(wav_probe(h, &wi), WAV_OK, "ed e' un WAV valido");
    CHECKEQ(wi.bits, 8, "8 bit");
    CHECKEQ(wi.chans, 1, "mono");
    CHECKEQ(wi.rate, 12538, "frequenza annotata");
    CHECKEQ(wi.frames, n, "stessa lunghezza del registrato");
    fio_close(h);

    /* ---- la conversione dal CODEC del Falcon: 16 bit stereo -> 8 bit mono.
     * Sul PC un CODEC non c'e', ma la conversione e' codice portabile e si
     * prova qui invece che a orecchio sull'emulatore. Ogni frame e' quattro
     * byte: sinistro alto, sinistro basso, destro alto, destro basso. */
    {
        static const unsigned char f1[] = {
            0x10, 0x00,  0x7F, 0xFF,    /* +16,00 -> 16, il destro si ignora */
            0x10, 0x80,  0x00, 0x00,    /* +16,50 -> 17, arrotondato in su   */
            0xF0, 0x00,  0x00, 0x00,    /* -16,00 -> -16                     */
            0xF0, 0x80,  0x00, 0x00,    /* -15,50 -> -15, arrotondato in su  */
            0x7F, 0x80,  0x00, 0x00     /* +127,5 -> 127, non deborda        */
        };
        arec_free();
        CHECK(arec_prepare(1024), "buffer per la prova del CODEC");
        arec_start(0);
        arec_feed16(f1, 5);
        CHECKEQ(arec_len(), 5, "cinque frame, cinque campioni");
        CHECKEQ(arec_data()[0], 16,  "il canale sinistro, il destro si butta");
        CHECKEQ(arec_data()[1], 17,  "arrotonda invece di troncare");
        CHECKEQ(arec_data()[2], -16, "i negativi passano col segno");
        CHECKEQ(arec_data()[3], -15, "arrotonda in su anche sotto zero");
        CHECKEQ(arec_data()[4], 127, "satura a 127 invece di ribaltarsi");
        CHECKEQ(arec_peak(), 127, "il picco vede il campione piu' forte");
        arec_stop();
    }

    /* la soglia vale anche per il CODEC, e si comporta allo stesso modo */
    {
        static const unsigned char muto[]  = { 0x02, 0x00, 0, 0 };
        static const unsigned char forte[] = { 0x40, 0x00, 0, 0 };
        int k;
        arec_free();
        CHECK(arec_prepare(1024), "buffer per la prova della soglia");
        arec_start(32);
        CHECKEQ(arec_state(), AR_ARM, "armata anche col CODEC");
        for (k = 0; k < 10; k++) arec_feed16(muto, 1);
        CHECKEQ(arec_len(), 0, "il silenzio non consuma memoria");
        arec_feed16(forte, 1);
        CHECKEQ(arec_state(), AR_REC, "scatta quando il segnale supera la soglia");
        CHECKEQ(arec_len(), 1, "e da li' in poi registra");
        arec_stop();
    }

    /* il buffer pieno si ferma da solo, non scrive oltre */
    {
        unsigned char uno[4];
        u32 k;
        uno[0] = 0x20; uno[1] = 0; uno[2] = 0; uno[3] = 0;
        arec_free();
        CHECK(arec_prepare(256), "buffer piccolo apposta");
        arec_start(0);
        for (k = 0; k < 400; k++) arec_feed16(uno, 1);
        CHECKEQ(arec_state(), AR_FULL, "si ferma da solo a memoria esaurita");
        CHECKEQ(arec_len(), 256, "e non scrive un byte oltre il buffer");
        arec_stop();
        arec_free();
    }

    /* si rifa' il giro di prima, perche' i controlli che seguono vogliono
     * un buffer registrato da consegnare allo slot */
    CHECK(arec_prepare(8192), "buffer rifatto");
    g_adcpos = 0;
    arec_start(0);
    { int k; for (k = 0; k < 40; k++) audio_service(); }
    arec_stop();
    n = arec_trim(10);

    /* consegna allo slot senza copia: i blocchi passano di proprieta' */
    { u32 before = pool_used();
      CHECK(arec_to_slot(2, 12538), "consegnato allo slot 2");
      CHECK(pool_used() <= before, "nessuna copia: la memoria non raddoppia");
      CHECKEQ(audio_slot(2)->len, n, "lo slot ha la lunghezza giusta");
      CHECKEQ(arec_len(), 0, "il registratore ha ceduto il buffer");
      CHECK(!strcmp(audio_slot(2)->name, "REGISTRATO"), "nome dello slot"); }

    /* e il campione consegnato suona */
    audio_set_map(60, 2);
    audio_trig_reset();
    audio_trigger(2, 100);
    CHECKEQ(audio_trig_count(), 1, "lo slot registrato si puo' innescare");

    audio_unload(2);
    arec_free();
    CHECKEQ(pool_used(), 0, "tutta la memoria audio restituita");
}


static void t_str(void)
{
    char b[16];
    u32 v;
    printf("str: formattazione senza stdio\n");
    CHECK(!strcmp(u2s(0, b, 3, '0'), "000"), "zero con riempimento");
    CHECK(!strcmp(u2s(42, b, 5, ' '), "   42"), "allineato a destra");
    CHECK(!strcmp(u2s(123456, b, 2, '0'), "123456"), "non tronca se piu' lungo");
    CHECK(!strcmp(i2s(-7, b), "-7"), "numero negativo");
    CHECK(!strcmp(notename(60, b), "C  3"), "nota 60 = ottava 3 (convenzione Steinberg)");
    CHECK(!strcmp(notename(61, b), "C# 3"), "nota 61 = do diesis");
    CHECK(!strcmp(notename(0, b), "C -2"), "nota 0 = ottava -2");
    CHECK(!strcmp(notename(127, b), "G  8"), "nota 127 = sol ottava 8");
    CHECKEQ(slen(notename(0, b)), 4, "campo nota sempre di 4 caratteri");
    CHECKEQ(slen(notename(127, b)), 4, "anche agli estremi");
    CHECK(!strcmp(fmtpos(0, 0, 0, b), "001.1.00"), "inizio brano = 001.1.00");
    CHECK(!strcmp(fmtpos(11, 2, 47, b), "012.3.47"), "posizione qualunque");
    CHECK(!strcmp(fmtbpm(120 * 16, b), "120.0"), "120 BPM");
    CHECK(!strcmp(fmtbpm(1926, b), "120.4"), "tempo frazionario");
    CHECK(s2u("  128 ", &v) && v == 128, "lettura di un numero");
    CHECKEQ(s2u("12a", &v), 0, "stringa non numerica rifiutata");
    CHECKEQ(s2u("", &v), 0, "stringa vuota rifiutata");
}


/* ============================================ brano dimostrativo */

/* I numeri attesi NON sono copiati da demo.c: sono contati a mano sui
 * disegni di battuta che stanno nel commento della funzione, cosi' se
 * qualcuno cambia un pattern la prova se ne accorge invece di adeguarsi.
 *   cassa      29  (4+5+4+4+... sulle otto battute nell'ordine 0,1,0,2,0,1,0,3)
 *   rullante   23
 *   charleston 76
 *   battito     5
 *   basso      8 battute x 4 note            = 32
 *   accordi    8 battute x 2 colpi x 3 note  = 48
 *   melodia    tabella di 32 note
 *   master     tempo + metro                 =  2
 */
#define DM_DRUM  133
#define DM_BASS   32
#define DM_CHORD  48
#define DM_LEAD   32

static int picco(const s8 *p, u32 n)
{
    u32 i; int mx = 0;
    for (i = 0; i < n; i++) { int v = p[i] < 0 ? -p[i] : p[i]; if (v > mx) mx = v; }
    return mx;
}

static int attraversamenti(const s8 *p, u32 n)
{
    u32 i; int c = 0;
    for (i = 1; i < n; i++)
        if ((p[i - 1] < 0) != (p[i] < 0)) c++;
    return c;
}

static void conta_note(int *acc, int *spe)
{
    static u8 m[3 * 512];
    int n = cap_decode(m, 512), i;
    *acc = 0; *spe = 0;
    for (i = 0; i < n; i++) {
        if ((m[i * 3] & 0xF0) != 0x90) continue;
        if (m[i * 3 + 2]) (*acc)++; else (*spe)++;
    }
}

static void t_demo(void)
{
    static s8 copia[4][4096];
    u32 len[4];
    int i, acc, spe;

    printf("demo: brano dimostrativo e campioni calcolati\n");
    arena_reset();
    midi_init();
    midi_set_hook(cap_hook);
    audio_init(12538);

    CHECK(demo_make(&g_song) == 1, "il brano dimostrativo si costruisce");
    CHECKEQ(demo_slots(), 4, "quattro campioni preparati");
    CHECKEQ(demo_bars(), 8, "otto battute");

    /* --- il brano --- */
    CHECK(!memcmp(g_song.name, "DEMO", 5), "il brano si chiama DEMO");
    CHECKEQ(g_song.tempo16, 112 * 16, "112 bpm");
    CHECKEQ(g_song.ppqn, MT_PPQN, "risoluzione standard");
    CHECKEQ(g_song.loop_on, 1, "loop acceso: suona da solo");
    CHECKEQ(g_song.loop_end, 8u * 4u * MT_PPQN, "loop sulle otto battute");
    CHECKEQ(song_length(&g_song), 8u * 4u * MT_PPQN, "il brano dura otto battute");
    CHECKEQ(song_tempo_at(&g_song, 0), 112 * 16, "l'evento di tempo c'e' davvero");

    CHECKEQ(g_song.trk[1].nev, DM_DRUM,  "133 colpi di batteria");
    CHECKEQ(g_song.trk[2].nev, DM_BASS,  "32 note di basso");
    CHECKEQ(g_song.trk[3].nev, DM_CHORD, "48 note di accordi");
    CHECKEQ(g_song.trk[4].nev, DM_LEAD,  "32 note di melodia");
    CHECKEQ(g_song.trk[5].nev, 0, "le altre tracce restano vuote");
    CHECKEQ(g_song.trk[1].port, PORT_SMPL, "la batteria esce dai campioni");
    /* note General MIDI, e la mappa rimessa a posto dalla demo stessa */
    CHECKEQ(audio_note_slot(36), 0, "do2 -> cassa");
    CHECKEQ(audio_note_slot(38), 1, "re2 -> rullante (nota GM del rullante)");
    CHECKEQ(audio_note_slot(42), 2, "fa#2 -> charleston (nota GM del charleston)");
    CHECKEQ(audio_note_slot(39), 3, "mi b2 -> battito di mani");
    CHECKEQ(g_song.trk[2].port, PORT_MIDI, "il basso esce dal MIDI");
    CHECK(!memcmp(g_song.trk[1].name, "Batteria", 8), "traccia 1 = Batteria");
    CHECK(!memcmp(g_song.trk[4].name, "Melodia", 7), "traccia 4 = Melodia");
    CHECKEQ(g_song.trk[2].chan, 0, "basso sul canale 1");
    CHECKEQ(g_song.trk[3].chan, 1, "accordi sul canale 2");
    CHECKEQ(g_song.trk[4].chan, 2, "melodia sul canale 3");
    CHECKEQ(g_song.trk[2].prog, 33, "basso: program 33");
    CHECKEQ(g_song.trk[0].flags & TRF_MASTER, TRF_MASTER, "la traccia 0 resta master");
    CHECKEQ(g_song.dirty, 0, "appena fatto, il brano non e' da salvare");

    /* --- i quattro suoni --- */
    for (i = 0; i < 4; i++) {
        Slot *s = audio_slot(i);
        char msg[48];
        len[i] = s->len;
        sprintf(msg, "slot %d: campione presente", i);
        CHECK(s->block != MT_NIL && s->len > 0, msg);
        sprintf(msg, "slot %d: alla frequenza del motore", i);
        CHECKEQ(s->rate, audio_rate(), msg);
        sprintf(msg, "slot %d: la coda si spegne (niente clic)", i);
        CHECK(picco((const s8 *)pool_ptr(s->block) + s->len - 8, 8) <= 6, msg);
        memcpy(copia[i], pool_ptr(s->block), s->len < 4096 ? s->len : 4096);
    }
    CHECK(len[0] > len[3] && len[3] > len[1] && len[1] > len[2],
          "cassa > battito > rullante > charleston");
    CHECK(picco((const s8 *)pool_ptr(audio_slot(0)->block), len[0]) > 90,
          "la cassa arriva forte");
    CHECK(picco((const s8 *)pool_ptr(audio_slot(1)->block), len[1]) > 70,
          "il rullante arriva forte");
    CHECK(picco((const s8 *)pool_ptr(audio_slot(2)->block), len[2]) > 25,
          "il charleston si sente");
    CHECK(picco((const s8 *)pool_ptr(audio_slot(3)->block), len[3]) > 40,
          "il battito si sente");

    /* la cassa e' un tono che scende: pochi attraversamenti dello zero.
     * il charleston e' rumore: tantissimi. Se i due suoni fossero scambiati
     * o uno dei due fosse rumore bianco, questi due numeri lo direbbero. */
    {
        int zc = attraversamenti((const s8 *)pool_ptr(audio_slot(0)->block), len[0]);
        CHECK(zc >= 8 && zc <= 60, "la cassa e' un tono, non rumore");
        zc = attraversamenti((const s8 *)pool_ptr(audio_slot(2)->block), len[2]);
        CHECK(zc > (int)(len[2] / 8u), "il charleston e' rumore");
    }

    /* costo in memoria: i quattro suoni piu' il brano devono stare in
     * pochi KB, altrimenti su un 520ST la demo mangia la canzone */
    CHECK(audio_bytes_used() < 8u * 1024u, "i campioni stanno in meno di 8 KB");
    CHECK(pool_used() * MT_BLOCK < 12u * 1024u,
          "demo completa (campioni + eventi) sotto i 12 KB");

    /* rifarla deve dare gli stessi suoni: il generatore di rumore riparte
     * dallo stesso seme, altrimenti la demo suonerebbe diversa ogni volta */
    CHECK(demo_make(&g_song) == 1, "si puo' rifare");
    for (i = 0; i < 4; i++) {
        Slot *s = audio_slot(i);
        char msg[48];
        sprintf(msg, "slot %d: identico alla volta prima", i);
        CHECKEQ(s->len, len[i], msg);
        CHECK(!memcmp(copia[i], pool_ptr(s->block),
                      s->len < 4096 ? s->len : 4096), msg);
    }

    /* --- suonarla per davvero --- */
    g_song.loop_on = 0;                  /* una volta sola, per contare */
    play_init(&g_pl, &g_song, PLAY_HZ);
    clock_start(&g_pl, &g_song, PLAY_HZ);
    play_locate(&g_pl, &g_song, 0);
    cap_reset();
    audio_trig_reset();
    play_start(&g_pl, &g_song, 0);
    clock_pump(PLAY_HZ * 18);            /* 8 battute a 112 bpm = 17,2 s */
    play_stop(&g_pl, &g_song);

    CHECK(g_pl.tick > 8u * 4u * MT_PPQN, "le otto battute sono passate tutte");
    CHECKEQ(audio_trig_count(), DM_DRUM, "133 colpi di batteria suonati");
    conta_note(&acc, &spe);
    CHECKEQ(acc, DM_BASS + DM_CHORD + DM_LEAD, "112 note MIDI accese");
    CHECKEQ(spe, DM_BASS + DM_CHORD + DM_LEAD, "e 112 spente: nessuna resta su");
    CHECKEQ(g_pl.noff, 0, "nessuno spegnimento pendente alla fine");
    CHECKEQ(count_msg(0xC0, 33, -1), 1, "program change del basso");
    CHECKEQ(count_msg(0xC1, 4, -1), 1, "program change degli accordi");
    CHECKEQ(count_msg(0xC2, 81, -1), 1, "program change della melodia");

    /* col loop acceso (come la demo arriva) deve girare senza lasciare
     * note accese al giro: e' play_all_off() del loop che se ne occupa */
    g_song.loop_on = 1;
    g_pl.loopvalid = 0;
    play_locate(&g_pl, &g_song, 0);
    cap_reset();
    audio_trig_reset();
    play_start(&g_pl, &g_song, 0);
    clock_pump(PLAY_HZ * 20);
    CHECK(g_pl.tick < 8u * 4u * MT_PPQN, "col loop acceso e' tornato indietro");
    CHECK(audio_trig_count() > DM_DRUM, "e la batteria ha ricominciato");
    play_stop(&g_pl, &g_song);
    /* gli ultimi spegnimenti sono in coda: e' il clock a travasarli
     * nell'ACIA, quindi vanno aspettati prima di contarli (e' lo stesso
     * inciampo che all'uscita lasciava le note appese: vedi main.c) */
    clock_pump(600);
    conta_note(&acc, &spe);
    CHECKEQ(acc, spe, "dopo un giro di loop ogni nota accesa e' stata spenta");
    CHECKEQ(g_pl.noff, 0, "e non resta niente in coda");
    clock_stop();

    /* --- e adesso si ascolta: ogni colpo scritto sul foglio deve avere
     * energia nel suono mixato, al suo tempo. E' la prova che lega il
     * brano, il sequencer, il mixer e i campioni in un giro solo. */
    {
        u32 rate = audio_rate(), acc = 0, n = 0, i;
        u32 nint = (8u * 4u * MT_PPQN) * 60u * PLAY_HZ / (112u * MT_PPQN) + PLAY_HZ;
        u32 pos[200];
        int npos = 0, muti = 0, saturi = 0;
        TrkIter it;

        g_song.loop_on = 0;
        play_init(&g_pl, &g_song, PLAY_HZ);
        clock_start(&g_pl, &g_song, PLAY_HZ);
        play_locate(&g_pl, &g_song, 0);
        midi_set_hook(0);
        play_start(&g_pl, &g_song, 0);
        for (i = 0; i < nint && n < sizeof(g_rend); i++) {
            clock_pump(1);
            acc += rate;
            while (acc >= PLAY_HZ && n < sizeof(g_rend)) {
                audio_render(g_rend + n, 1);
                n++;
                acc -= PLAY_HZ;
            }
        }
        play_stop(&g_pl, &g_song);
        clock_stop();
        CHECK(n > 16u * rate, "almeno 16 secondi di suono mixato");

        /* i tick in cui la batteria colpisce, presi dal brano stesso */
        if (trk_first(&g_song.trk[1], &it)) do {
            u32 tk = it.abs;
            if (npos && pos[npos - 1] == tk) continue;      /* colpi insieme */
            if (npos < 200) pos[npos++] = tk;
        } while (trk_next(&it));
        CHECKEQ(npos, 82, "la batteria colpisce su 82 passi distinti");

        for (i = 0; i < (u32)npos; i++) {
            /* tick -> campione: a 112 bpm e 96 PPQN sono 179,2 tick al
             * secondo, cioe' campione = tick * rate * 60 / (112 * 96) */
            u32 s0 = pos[i] * rate * 60u / (112u * MT_PPQN);
            u32 s1 = s0 + rate / 40u;                        /* 25 ms */
            if (s1 > n) break;
            if (picco(g_rend + s0, s1 - s0) < 20) muti++;
        }
        CHECKEQ(muti, 0, "ogni colpo di batteria si sente al suo tempo");

        for (i = 0; i < n; i++)
            if (g_rend[i] == 127 || g_rend[i] == -128) saturi++;
        CHECK(saturi * 100u / n < 2u, "il mix non e' tosato (meno del 2% a fondo scala)");
        CHECK(picco(g_rend, n) > 100, "il mix arriva a buon livello");
    }
    midi_set_hook(0);
}

/* ------------------------------------- albero di menu costruito a mano */

/* E' la parte piu' delicata del programma: un albero AES mal concatenato
 * non da' errori di compilazione, fa sparire il menu (o blocca l'AES).
 * Qui la struttura viene percorsa e verificata come la percorrerebbe
 * l'AES: figli concatenati con ob_next, ultimo figlio che punta al padre,
 * un solo OF_LASTOB, coordinate dentro lo schermo. */
static void t_menu(void)
{
    OBJECT *tr;
    int nobj, ntit, i, n, box, lastob = -1, nlast = 0;
    int boxes[8], prevx;

    printf("menu: struttura dell'albero AES\n");
    tr = menu_build(8, 16, 640, 400);
    nobj = menu_objs();
    ntit = menu_titles();

    CHECK(tr != 0, "albero costruito");
    CHECK(nobj > ntit * 2, "ci sono titoli, tendoni e voci");
    CHECKEQ(tr[0].ob_head, 1, "radice: primo figlio = barra titoli");
    CHECKEQ(tr[0].ob_tail, 2, "radice: ultimo figlio = contenitore tendoni");
    CHECKEQ(tr[1].ob_type, G_BOX, "oggetto 1 e' una G_BOX");
    CHECKEQ(tr[2].ob_type, G_IBOX, "oggetto 2 e' una G_IBOX");
    CHECKEQ(tr[1].ob_next, 2, "la barra punta al contenitore");
    CHECKEQ(tr[2].ob_next, 0, "il contenitore chiude tornando alla radice");

    /* titoli: figli dell'oggetto 1, da sinistra a destra senza buchi */
    n = 0; prevx = -1;
    for (i = tr[1].ob_head; i != 1 && n <= ntit + 1; i = tr[i].ob_next) {
        CHECK(i > 0 && i < nobj, "indice del titolo nei limiti");
        if (i <= 0 || i >= nobj) break;
        CHECKEQ(tr[i].ob_type, G_TITLE, "il figlio della barra e' un G_TITLE");
        CHECK(tr[i].ob_x > prevx, "i titoli vanno da sinistra a destra");
        CHECK(tr[i].ob_spec.index != 0, "il titolo ha una stringa");
        prevx = tr[i].ob_x;
        n++;
    }
    CHECKEQ(n, ntit, "tanti G_TITLE quanti i menu");
    CHECKEQ(tr[tr[1].ob_tail].ob_next, 1, "l'ultimo titolo torna alla barra");
    CHECK(prevx + tr[tr[1].ob_tail].ob_width <= 640,
          "la barra dei titoli sta nello schermo");

    /* tendoni: figli dell'oggetto 2, uno per titolo, nello stesso ordine */
    n = 0;
    for (i = tr[2].ob_head; i != 2 && n <= ntit + 1; i = tr[i].ob_next) {
        if (i <= 0 || i >= nobj) break;
        CHECKEQ(tr[i].ob_type, G_BOX, "il figlio del contenitore e' una G_BOX");
        if (n < 8) boxes[n] = i;
        n++;
    }
    CHECKEQ(n, ntit, "tanti tendoni quanti i titoli");
    CHECKEQ(tr[tr[2].ob_tail].ob_next, 2, "l'ultimo tendone torna al contenitore");

    /* voci di ciascun tendone */
    for (box = 0; box < ntit && box < 8; box++) {
        int b = boxes[box], nit = 0, j;
        for (j = tr[b].ob_head; j != b && nit < 40; j = tr[j].ob_next) {
            const char *txt;
            if (j <= 0 || j >= nobj) break;
            CHECKEQ(tr[j].ob_type, G_STRING, "la voce e' un G_STRING");
            CHECKEQ(tr[j].ob_width, tr[b].ob_width,
                    "la voce e' larga quanto il tendone (evidenziazione intera)");
            CHECKEQ(tr[j].ob_y, nit * 16, "le voci sono impilate di una riga");
            txt = (const char *)tr[j].ob_spec.index;
            CHECK(txt != 0, "la voce ha una stringa");
            if (txt) {
                CHECKEQ(txt[0], ' ', "due spazi iniziali per il segno di spunta");
                CHECKEQ(txt[1], ' ', "secondo spazio");
                CHECK(slen(txt) <= tr[b].ob_width / 8,
                      "la stringa non sborda dal tendone");
            }
            nit++;
        }
        CHECK(nit > 0, "il tendone ha almeno una voce");
        CHECKEQ(tr[b].ob_height, nit * 16, "altezza del tendone = numero voci");
        CHECKEQ(tr[tr[b].ob_tail].ob_next, b, "l'ultima voce torna al tendone");
        CHECKEQ(tr[b].ob_x, tr[3 + box].ob_x, "il tendone e' sotto il suo titolo");
        CHECKEQ(tr[b].ob_y, tr[1].ob_height,
                "il tendone scende sotto la barra, non sopra");
    }

    /* Il contenitore (oggetto 2) deve avere lo STESSO rettangolo della barra.
     * Non e' un vezzo: l'AES usa quel rettangolo per decidere quando il mouse
     * e' entrato nel menu. Se lo si fa grande quanto lo schermo, l'AES crede
     * che il puntatore sia sempre sulla barra, entra in modo tendina, si
     * prende lo schermo e non lo rende piu': il programma si blocca alla
     * prima chiamata AES successiva. E' successo davvero, su ST emulato. */
    CHECKEQ(tr[2].ob_x, tr[1].ob_x, "contenitore e barra: stessa x");
    CHECKEQ(tr[2].ob_y, tr[1].ob_y, "contenitore e barra: stessa y");
    CHECKEQ(tr[2].ob_width, tr[1].ob_width, "contenitore e barra: stessa larghezza");
    CHECKEQ(tr[2].ob_height, tr[1].ob_height, "contenitore e barra: stessa altezza");

    /* un solo OF_LASTOB, e sull'ultimo oggetto */
    for (i = 0; i < nobj; i++)
        if (tr[i].ob_flags & OF_LASTOB) { nlast++; lastob = i; }
    CHECKEQ(nlast, 1, "un solo oggetto marcato OF_LASTOB");
    CHECKEQ(lastob, nobj - 1, "ed e' l'ultimo dell'albero");

    /* ogni comando compare una volta sola */
    {
        int dup = 0, found_quant = 0, found_quit = 0, found_srec = 0;
        for (i = 0; i < nobj; i++) {
            short c = menu_cmd(i);
            int j;
            if (!c) continue;
            if (c == MI_QUANT) found_quant++;
            if (c == MI_QUIT)  found_quit++;
            if (c == MI_SREC)  found_srec++;
            for (j = i + 1; j < nobj; j++)
                if (menu_cmd(j) == c) dup++;
        }
        CHECKEQ(dup, 0, "nessun comando duplicato");
        CHECKEQ(found_quant, 1, "Quantizza presente una volta");
        CHECKEQ(found_quit, 1, "Esci presente una volta");
        CHECKEQ(found_srec, 1, "Registra audio presente una volta");
    }

    /* le voci che vanno spuntate devono essere voci vere */
    {
        short m = menu_item_mute(), so = menu_item_solo();
        short lo = menu_item_loop(), cl = menu_item_click();
        CHECK(m > 2 && m < nobj && tr[m].ob_type == G_STRING, "voce Mute valida");
        CHECK(so > 2 && so < nobj && tr[so].ob_type == G_STRING, "voce Solo valida");
        CHECK(lo > 2 && lo < nobj && tr[lo].ob_type == G_STRING, "voce Loop valida");
        CHECK(cl > 2 && cl < nobj && tr[cl].ob_type == G_STRING, "voce Metronomo valida");
        CHECKEQ(tr[lo].ob_state & OS_DISABLED, 0, "la voce Loop e' abilitata");
    }

    /* separatori: disabilitati e fatti di trattini */
    {
        int nsep = 0;
        for (i = 3; i < nobj; i++) {
            const char *txt = (const char *)tr[i].ob_spec.index;
            if (tr[i].ob_type != G_STRING || !txt) continue;
            if (txt[2] == '-' && txt[3] == '-') {
                nsep++;
                CHECK((tr[i].ob_state & OS_DISABLED) != 0,
                      "il separatore non e' selezionabile");
                CHECKEQ(menu_cmd(i), 0, "e non porta comandi");
            }
        }
        CHECK(nsep >= 5, "ci sono separatori nei menu");
    }
}


static void t_ymtable(void)
{
    const u8 *t;
    int i, nonmono = 0, maxstep = 0;
    u32 prev;

    printf("ym: tabella dei volumi a 3 canali dello YM2149\n");
    audio_init(12538);
    audio_ym_build();
    t = audio_ym_table();

    CHECKEQ(t[0], 0, "livello 0 = silenzio su tutti e tre i canali");
    CHECKEQ(t[1], 0, "secondo canale a zero");
    CHECKEQ(t[2], 0, "terzo canale a zero");

    for (i = 0; i < 256; i++) {
        CHECK(t[i * 3] < 16 && t[i * 3 + 1] < 16 && t[i * 3 + 2] < 16,
              "ogni valore sta nei 4 bit del registro");
        if (t[i * 3] >= 16 || t[i * 3 + 1] >= 16 || t[i * 3 + 2] >= 16) break;
    }

    /* monotonia: il livello 255 non puo' suonare piu' piano del 254 */
    prev = 0;
    for (i = 0; i < 256; i++) {
        u32 v = audio_ym_sum(i);
        if (v < prev) nonmono++;
        if ((int)(v - prev) > maxstep) maxstep = (int)(v - prev);
        prev = v;
    }
    CHECKEQ(nonmono, 0, "tabella monotona: nessuna inversione di fase");
    CHECK(audio_ym_sum(255) > audio_ym_sum(128), "il massimo e' piu' forte di meta'");
    CHECK(audio_ym_sum(255) >= 2900, "al massimo i tre canali sono quasi a fondo");

    /* Risoluzione effettiva. Il DAC dello YM e' logaritmico: i gradini
     * sono fitti in basso e larghi in alto, come in una legge di
     * compressione (tipo mu-law). Per l'audio e' un bene: l'errore di
     * quantizzazione segue l'ampiezza del segnale invece di restare
     * costante. Quindi non si misura il salto assoluto come difetto, ma
     * quanti livelli distinti si ottengono e quanto vale il salto
     * peggiore rispetto al fondo scala. */
    {
        int distinct = 1;
        prev = audio_ym_sum(0);
        for (i = 1; i < 256; i++) {
            u32 v = audio_ym_sum(i);
            if (v != prev) distinct++;
            prev = v;
        }
        printf("    livelli distinti: %d su 256 (un DAC a 4 bit ne darebbe 16)\n",
               distinct);
        printf("    salto peggiore: %d su 3000 di fondo scala (%d%%)\n",
               maxstep, maxstep * 100 / 3000);
        CHECK(distinct >= 100, "molto piu' di 4 bit: i tre canali sommati pagano");
        CHECK(maxstep * 100 / 3000 <= 20,
              "il salto peggiore resta sotto un quinto del fondo scala");
        /* nella meta' bassa della dinamica i gradini devono essere piccoli */
        {
            int worst = 0;
            prev = audio_ym_sum(0);
            for (i = 1; i < 128; i++) {
                u32 v = audio_ym_sum(i);
                if ((int)(v - prev) > worst) worst = (int)(v - prev);
                prev = v;
            }
            printf("    sulla meta' bassa: salto peggiore %d su 1500 (%d%%)\n",
                   worst, worst * 100 / 1500);
            CHECK(worst * 100 / 1500 <= 12,
                  "sui segnali piani la quantizzazione resta fine");
        }
    }
}

static void t_budget(void)
{
    printf("memoria: budget su una macchina da 512 KB\n");
    arena_reset();
    printf("    Event %u byte, EvChunk %u byte, Track %u byte, Song %u byte\n",
           (unsigned)sizeof(Event), (unsigned)sizeof(EvChunk),
           (unsigned)sizeof(Track), (unsigned)sizeof(Song));
    printf("    Player %u byte, arena di prova %u KB = %u blocchi\n",
           (unsigned)sizeof(Player), (unsigned)(sizeof(g_arena) / 1024),
           (unsigned)pool_total());
    CHECK(sizeof(Song) < 1200, "Song sotto 1,2 KB");
    CHECK(sizeof(Player) < 1600, "Player sotto 1,6 KB");
    CHECKEQ(sizeof(EvChunk), 256, "chunk esattamente un blocco");
    printf("    256 KB di eventi = %u note/eventi a chunk pieni\n",
           (unsigned)((256u * 1024u / MT_BLOCK) * MT_EVPERCHUNK));
    printf("    sovraccarico per evento: %u byte su 8 (%u%%)\n",
           (unsigned)(MT_BLOCK - MT_EVPERCHUNK * 8u),
           (unsigned)((MT_BLOCK - MT_EVPERCHUNK * 8u) * 100u / MT_BLOCK));
}

int main(void)
{
    setbuf(stdout, NULL);
    printf("MIDITRAK ST " MT_VERSION " - prova del nucleo portabile\n");
    printf("============================================================\n");
    t_str();
    t_pool();
    t_track();
    t_bigdelta();
    t_edit();
    t_stress();
    t_wav();
    t_sfile();
    t_smf();
    t_play();
    t_record();
    t_arec();
    t_demo();
    t_menu();
    t_ymtable();
    t_budget();
    printf("============================================================\n");
    printf("%d controlli, %d falliti\n", g_run, g_fail);
    return g_fail ? 1 : 0;
}
