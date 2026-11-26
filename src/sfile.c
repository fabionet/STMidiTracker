/*  sfile.c - formato nativo .MTS.
 *
 *  E' l'immagine quasi diretta della memoria: nessuna analisi sintattica
 *  al caricamento, solo letture a blocchi e append in coda alla traccia
 *  (operazione a costo costante). Su un floppy a 720 KB un brano di 5000
 *  note sta in 40 KB e si carica in meno di due secondi.
 *
 *  I campi a 16 e 32 bit sono scritti big endian, come il 68000, ma
 *  byte per byte: il file resta leggibile anche da macchine little endian
 *  e non si rischiano address error su indirizzi dispari.
 *
 *  I campioni NON sono inclusi: il file annota il nome dei WAV e li
 *  ricarica dalla stessa cartella del brano. Un brano resta cosi' di
 *  poche decine di KB invece di centinaia.
 */
#include "sfile.h"
#include "fio.h"
#include "audio.h"
#include <string.h>

#define SF_MAGIC  "MTS1"
#define SF_VER    1
#define TRKHDR    24
#define EVBUF     64            /* eventi per lettura/scrittura: 512 byte */

static char g_slotname[MT_SLOTS][14];

const char *sf_slot_name(int sl)
{
    return (sl >= 0 && sl < MT_SLOTS) ? g_slotname[sl] : "";
}

const char *sf_error(int c)
{
    switch (c) {
    case SF_OK:        return "ok";
    case SF_ENOFILE:   return "file non trovato";
    case SF_EMAGIC:    return "non e' un brano MIDITRAK";
    case SF_EVERSION:  return "versione del file non gestita";
    case SF_EMEM:      return "memoria insufficiente";
    case SF_EWRITE:    return "errore di scrittura";
    default:           return "errore sconosciuto";
    }
}

static void put16(u8 *p, u16 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static void put32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16);
                                  p[2] = (u8)(v >> 8);  p[3] = (u8)v; }
static u16  get16(const u8 *p) { return (u16)(((u16)p[0] << 8) | p[1]); }
static u32  get32(const u8 *p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) |
                                        ((u32)p[2] << 8) | p[3]; }

/* ------------------------------------------------------- scrittura */

int sf_save(const char *path, Song *s)
{
    u8  hdr[154], rec[TRKHDR], buf[EVBUF * 8];
    int h, t, i, nused = 0;
    TrkIter it;
    Event *e;
    u32 n;

    h = fio_create(path);
    if (h < 0) return SF_ENOFILE;

    memset(hdr, 0, sizeof(hdr));
    memcpy(hdr, SF_MAGIC, 4);
    put16(hdr + 4, SF_VER);
    put16(hdr + 6, s->ppqn);
    put16(hdr + 8, s->tempo16);
    hdr[10] = s->sig_num;
    hdr[11] = s->sig_den;
    put32(hdr + 12, s->loop_start);
    put32(hdr + 16, s->loop_end);
    hdr[20] = s->loop_on;
    hdr[21] = s->click_on;
    hdr[22] = s->click_note;
    hdr[23] = s->click_chan;
    hdr[24] = s->rec_track;
    for (t = 0; t < MT_TRACKS; t++)
        if ((s->trk[t].flags & TRF_USED) || s->trk[t].nev) nused++;
    hdr[25] = (u8)nused;
    memcpy(hdr + 26, s->name, 16);
    for (i = 0; i < MT_SLOTS; i++) {
        Slot *sl = audio_slot(i);
        if (sl && sl->block != MT_NIL) memcpy(hdr + 42 + i * 14, sl->name, 14);
    }
    if (fio_write(h, hdr, sizeof(hdr)) != (s32)sizeof(hdr)) goto werr;

    for (t = 0; t < MT_TRACKS; t++) {
        Track *tr = &s->trk[t];
        if (!(tr->flags & TRF_USED) && !tr->nev) continue;
        memset(rec, 0, sizeof(rec));
        rec[0] = (u8)t;
        memcpy(rec + 2, tr->name, MT_NAMELEN);
        rec[12] = tr->chan;
        rec[13] = tr->prog;
        rec[14] = (u8)tr->transpose;
        rec[15] = tr->velscale;
        rec[16] = tr->flags;
        rec[17] = tr->port;
        put32(rec + 18, tr->nev);
        if (fio_write(h, rec, TRKHDR) != TRKHDR) goto werr;

        n = 0;
        if (trk_first(tr, &it)) do {
            e = trk_event(&it);
            put16(buf + n * 8, e->delta);
            put16(buf + n * 8 + 2, e->dur);
            buf[n * 8 + 4] = e->kind;
            buf[n * 8 + 5] = e->a;
            buf[n * 8 + 6] = e->b;
            buf[n * 8 + 7] = (u8)(e->flag & (u8)~EVF_SEL);
            if (++n == EVBUF) {
                if (fio_write(h, buf, (s32)(n * 8)) != (s32)(n * 8)) goto werr;
                n = 0;
            }
        } while (trk_next(&it));
        if (n && fio_write(h, buf, (s32)(n * 8)) != (s32)(n * 8)) goto werr;
    }
    fio_close(h);
    s->dirty = 0;
    return SF_OK;
werr:
    fio_close(h);
    return SF_EWRITE;
}

/* --------------------------------------------------------- lettura */

int sf_load(const char *path, Song *s)
{
    u8  hdr[154], rec[TRKHDR], buf[EVBUF * 8];
    int h, i, t, k, nt;
    u32 nev, done, want;
    Event e;

    h = fio_open(path);
    if (h < 0) return SF_ENOFILE;
    if (fio_read(h, hdr, sizeof(hdr)) != (s32)sizeof(hdr)) { fio_close(h); return SF_EMAGIC; }
    if (memcmp(hdr, SF_MAGIC, 4)) { fio_close(h); return SF_EMAGIC; }
    if (get16(hdr + 4) != SF_VER) { fio_close(h); return SF_EVERSION; }

    for (i = 0; i < MT_TRACKS; i++) trk_clear(&s->trk[i]);
    edit_clip_forget();
    song_init(s);

    s->ppqn    = get16(hdr + 6);
    s->tempo16 = get16(hdr + 8);
    s->sig_num = hdr[10];
    s->sig_den = hdr[11];
    s->loop_start = get32(hdr + 12);
    s->loop_end   = get32(hdr + 16);
    s->loop_on   = hdr[20];
    s->click_on  = hdr[21];
    s->click_note = hdr[22];
    s->click_chan = hdr[23];
    s->rec_track = hdr[24];
    nt = hdr[25];
    memcpy(s->name, hdr + 26, 16);
    s->name[15] = 0;
    if (!s->ppqn) s->ppqn = MT_PPQN;
    if (s->rec_track >= MT_TRACKS) s->rec_track = 1;
    for (i = 0; i < MT_SLOTS; i++) {
        memcpy(g_slotname[i], hdr + 42 + i * 14, 13);
        g_slotname[i][13] = 0;
    }

    for (i = 0; i < nt; i++) {
        Track *tr;
        u32 at = 0;
        if (fio_read(h, rec, TRKHDR) != TRKHDR) break;
        t = rec[0];
        if (t >= MT_TRACKS) { fio_close(h); return SF_EMAGIC; }
        tr = &s->trk[t];
        memcpy(tr->name, rec + 2, MT_NAMELEN);
        tr->name[MT_NAMELEN - 1] = 0;
        tr->chan = (u8)(rec[12] & 15);
        tr->prog = rec[13];
        tr->transpose = (s8)rec[14];
        tr->velscale = rec[15] ? rec[15] : 64;
        tr->flags = rec[16];
        tr->port = rec[17];
        nev = get32(rec + 18);

        done = 0;
        while (done < nev) {
            want = nev - done;
            if (want > EVBUF) want = EVBUF;
            if (fio_read(h, buf, (s32)(want * 8)) != (s32)(want * 8)) {
                fio_close(h);
                trk_recalc(tr);
                return SF_EMAGIC;
            }
            for (k = 0; k < (int)want; k++) {
                u8 *p = buf + k * 8;
                e.delta = get16(p);
                e.dur   = get16(p + 2);
                e.kind  = p[4];
                e.a     = p[5];
                e.b     = p[6];
                e.flag  = p[7];
                at += e.delta;
                if (!trk_append(tr, at, &e)) { fio_close(h); return SF_EMEM; }
            }
            done += want;
        }
        trk_recalc(tr);
    }
    fio_close(h);
    s->dirty = 0;
    return SF_OK;
}
