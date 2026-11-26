/*  smf.c - Standard MIDI File, lettura e scrittura.
 *
 *  LETTURA. I formati 0 e 1 vengono entrambi accettati. Nel formato 0
 *  (tutto in una traccia) gli eventi vengono separati per canale MIDI su
 *  tracce distinte: altrimenti il mixer e i comandi di mute non
 *  servirebbero a niente. Le coppie note-on/note-off sono fuse in un
 *  singolo evento con durata, dimezzando l'occupazione.
 *  La divisione del file viene riscalata ai 96 PPQN interni.
 *
 *  SCRITTURA. Formato 1, divisione 96. Le note tornano a essere coppie
 *  on/off: gli spegnimenti vanno intercalati in ordine di tempo, percio'
 *  si tiene una coda di spegnimenti pendenti e a ogni passo si emette
 *  l'evento piu' vicino nel tempo fra i due flussi.
 *
 *  Lettura e scrittura sono bufferizzate a 512 byte: su floppy la
 *  differenza fra una lettura bufferizzata e una byte per byte e' un
 *  fattore dieci.
 */
#include "smf.h"
#include "fio.h"
#include <string.h>

#define RBUF 512
#define OFFQ 128

const char *smf_error(int c)
{
    switch (c) {
    case SMF_OK:       return "ok";
    case SMF_ENOFILE:  return "file non trovato";
    case SMF_EHEADER:  return "intestazione MThd assente o errata";
    case SMF_EFORMAT:  return "formato MIDI non gestito";
    case SMF_EMEM:     return "memoria insufficiente";
    case SMF_EWRITE:   return "errore di scrittura";
    default:           return "errore sconosciuto";
    }
}

/* ============================================ lettore bufferizzato */

typedef struct {
    int h;
    u8  b[RBUF];
    u32 have, pos;      /* byte nel buffer, posizione nel buffer */
    u32 fpos;           /* posizione nel file del byte successivo */
    u32 fsize;
    int eof;
} Rd;

static void rd_init(Rd *r, int h)
{
    memset(r, 0, sizeof(*r));
    r->h = h;
    r->fsize = (u32)fio_size(h);
}

static int rd_byte(Rd *r)
{
    if (r->pos >= r->have) {
        s32 n = fio_read(r->h, r->b, RBUF);
        if (n <= 0) { r->eof = 1; return -1; }
        r->have = (u32)n;
        r->pos = 0;
    }
    r->fpos++;
    return (int)r->b[r->pos++];
}

static void rd_seek(Rd *r, u32 off)
{
    fio_seek(r->h, (s32)off, FIO_SET);
    r->have = r->pos = 0;
    r->fpos = off;
    r->eof = 0;
}

static u32 rd_be32(Rd *r)
{
    u32 v = 0; int i, c;
    for (i = 0; i < 4; i++) { c = rd_byte(r); if (c < 0) return v; v = (v << 8) | (u32)c; }
    return v;
}

static u16 rd_be16(Rd *r)
{
    int a = rd_byte(r), b = rd_byte(r);
    if (a < 0 || b < 0) return 0;
    return (u16)((a << 8) | b);
}

/* quantita' a lunghezza variabile */
static u32 rd_vlq(Rd *r)
{
    u32 v = 0;
    int c, n = 0;
    do {
        c = rd_byte(r);
        if (c < 0) break;
        v = (v << 7) | (u32)(c & 0x7F);
    } while ((c & 0x80) && ++n < 4);
    return v;
}

/* ===================================================== importazione */

#define IPEND 64
typedef struct { u32 tick; u8 chan, note, vel, used; } IPend;

static int chan_track(Song *s, int *map, int chan, int base)
{
    int t;
    if (map[chan] >= 0) return map[chan];
    for (t = base; t < MT_TRACKS; t++) {
        Track *tr = &s->trk[t];
        if (!(tr->flags & TRF_USED) && tr->nev == 0) {
            tr->flags |= TRF_USED;
            tr->chan = (u8)chan;
            tr->name[0] = 'C'; tr->name[1] = 'H';
            tr->name[2] = (char)('0' + (chan + 1) / 10);
            tr->name[3] = (char)('0' + (chan + 1) % 10);
            tr->name[4] = 0;
            map[chan] = t;
            return t;
        }
    }
    return -1;
}

/* Chiude la nota aperta e la scrive come evento unico con durata.
 * Ritorna 0 solo se la memoria e' esaurita. */
static int close_note(Song *s, int dst, IPend *pend, int chan, int note, u32 at)
{
    int k;
    Event e;
    for (k = 0; k < IPEND; k++) {
        if (!pend[k].used || pend[k].chan != chan || pend[k].note != note)
            continue;
        memset(&e, 0, sizeof(e));
        e.kind = EV_NOTE;
        e.a = (u8)note;
        e.b = pend[k].vel;
        if (at > pend[k].tick) {
            u32 d = at - pend[k].tick;
            e.dur = (u16)(d > 65535u ? 65535u : d);
        } else e.dur = 1;
        pend[k].used = 0;
        return trk_insert(&s->trk[dst], pend[k].tick, &e);
    }
    return 1;                      /* nessuna nota aperta: niente da fare */
}

int smf_load(const char *path, Song *s)
{
    Rd r;
    int h, i, fmt, ntrk, rc = SMF_OK;
    u16 div;
    u32 hlen, tpos;
    IPend pend[IPEND];
    int cmap[16];

    h = fio_open(path);
    if (h < 0) return SMF_ENOFILE;
    rd_init(&r, h);

    if (rd_be32(&r) != 0x4D546864UL) { fio_close(h); return SMF_EHEADER; }
    hlen = rd_be32(&r);
    fmt  = (int)rd_be16(&r);
    ntrk = (int)rd_be16(&r);
    div  = rd_be16(&r);
    if (hlen > 6) rd_seek(&r, 8 + hlen);
    if (fmt != 0 && fmt != 1 && fmt != 2) { fio_close(h); return SMF_EFORMAT; }
    if (div & 0x8000) { fio_close(h); return SMF_EFORMAT; }   /* SMPTE: no */
    if (!div) div = 96;

    for (i = 0; i < MT_TRACKS; i++) trk_clear(&s->trk[i]);
    edit_clip_forget();
    song_init(s);
    for (i = 0; i < 16; i++) cmap[i] = -1;
    memset(pend, 0, sizeof(pend));

    tpos = r.fpos;
    for (i = 0; i < ntrk && rc == SMF_OK; i++) {
        u32 clen, tick = 0, abs96;
        u8  rstat = 0;
        int dest = -1, nextfree = 1;
        u32 tend;

        rd_seek(&r, tpos);
        if (rd_be32(&r) != 0x4D54726BUL) break;       /* niente piu' MTrk */
        clen = rd_be32(&r);
        tpos = r.fpos + clen;
        tend = tpos;

        /* nel formato 1 ogni MTrk e' una traccia; nel formato 0 si
         * smisterà per canale */
        if (fmt != 0) {
            for (; nextfree < MT_TRACKS; nextfree++)
                if (!(s->trk[nextfree].flags & TRF_USED) &&
                    s->trk[nextfree].nev == 0) break;
            dest = (nextfree < MT_TRACKS) ? nextfree : -1;
        }

        while (r.fpos < tend && !r.eof) {
            int st, d1 = 0, d2 = 0, len;
            tick += rd_vlq(&r);
            abs96 = (tick * (u32)MT_PPQN) / div;   /* riscalatura a 96 PPQN */

            st = rd_byte(&r);
            if (st < 0) break;
            if (st < 0x80) { d1 = st; st = rstat; if (!st) continue; }
            else if (st < 0xF0) { rstat = (u8)st; d1 = rd_byte(&r); }

            if (st == 0xFF) {                          /* meta evento */
                int type = rd_byte(&r);            /* 0xFF non ha d1 letto */
                u32 ml = rd_vlq(&r);
                if (type == 0x2F) { break; }           /* end of track */
                if (type == 0x51 && ml == 3) {         /* tempo */
                    u32 us = 0; int k;
                    for (k = 0; k < 3; k++) us = (us << 8) | (u32)rd_byte(&r);
                    if (us) {
                        Event e;
                        u32 bpm16 = 960000000UL / us;   /* 16 * 60e6 / us */
                        memset(&e, 0, sizeof(e));
                        e.kind = EV_TEMPO;
                        e.dur = (u16)(bpm16 > 65535u ? 65535u : bpm16);
                        trk_insert(&s->trk[0], abs96, &e);
                        if (abs96 == 0) s->tempo16 = e.dur;
                    }
                    continue;
                }
                if (type == 0x58 && ml >= 2) {         /* time signature */
                    int nn = rd_byte(&r), dd = rd_byte(&r);
                    u32 k;
                    for (k = 2; k < ml; k++) rd_byte(&r);
                    if (abs96 == 0) { s->sig_num = (u8)nn;
                                      s->sig_den = (u8)(1 << (dd & 7)); }
                    continue;
                }
                if ((type == 0x03 || type == 0x01) && dest >= 0 && ml) {
                    u32 k, w = 0;
                    for (k = 0; k < ml; k++) {
                        int c = rd_byte(&r);
                        if (w < MT_NAMELEN - 1 && c > 31)
                            s->trk[dest].name[w++] = (char)c;
                    }
                    s->trk[dest].name[w] = 0;   /* tronca qui: niente residui */
                    continue;
                }
                { u32 k; for (k = 0; k < ml; k++) rd_byte(&r); }
                continue;
            }
            if (st == 0xF0 || st == 0xF7) {            /* sysex: saltato */
                u32 ml = rd_vlq(&r), k;
                for (k = 0; k < ml; k++) rd_byte(&r);
                continue;
            }

            len = ((st & 0xF0) == 0xC0 || (st & 0xF0) == 0xD0) ? 1 : 2;
            if (len == 2) d2 = rd_byte(&r);

            {
                int chan = st & 0x0F;
                int dst = (fmt == 0) ? chan_track(s, cmap, chan, 1) : dest;
                Event e;
                int emit = 0;
                if (dst < 0) continue;
                s->trk[dst].flags |= TRF_USED;
                if (fmt != 0) s->trk[dst].chan = (u8)chan;
                memset(&e, 0, sizeof(e));

                switch (st & 0xF0) {
                case 0x90:
                    if (d2) {                           /* note on */
                        int k, f = -1;
                        for (k = 0; k < IPEND; k++) {
                            if (pend[k].used && pend[k].chan == chan &&
                                pend[k].note == d1) { f = k; break; }
                            if (!pend[k].used && f < 0) f = k;
                        }
                        if (f >= 0) { pend[f].used = 1; pend[f].tick = abs96;
                                      pend[f].chan = (u8)chan;
                                      pend[f].note = (u8)d1; pend[f].vel = (u8)d2; }
                    } else if (!close_note(s, dst, pend, chan, d1, abs96))
                        rc = SMF_EMEM;                  /* velocity 0 = off */
                    break;
                case 0x80:
                    if (!close_note(s, dst, pend, chan, d1, abs96))
                        rc = SMF_EMEM;
                    break;
                case 0xB0: emit = 1; e.kind = EV_CTRL;   e.a = (u8)d1; e.b = (u8)d2; break;
                case 0xA0: emit = 1; e.kind = EV_POLYAT; e.a = (u8)d1; e.b = (u8)d2; break;
                case 0xE0: emit = 1; e.kind = EV_PBEND;  e.a = (u8)d1; e.b = (u8)d2; break;
                case 0xC0: emit = 1; e.kind = EV_PROG;  e.a = (u8)d1; break;
                case 0xD0: emit = 1; e.kind = EV_PRESS; e.a = (u8)d1; break;
                default: break;
                }
                if (emit && !trk_insert(&s->trk[dst], abs96, &e))
                    rc = SMF_EMEM;
            }
        }
    }
    fio_close(h);

    for (i = 0; i < MT_TRACKS; i++) trk_recalc(&s->trk[i]);
    s->trk[0].flags |= TRF_MASTER | TRF_USED;
    s->dirty = 0;
    return rc;
}

/* ===================================================== esportazione */

typedef struct {
    int h;
    u8  b[RBUF];
    u32 n;
    int err;
} Wr;

static void wr_init(Wr *w, int h) { w->h = h; w->n = 0; w->err = 0; }

static void wr_flush(Wr *w)
{
    if (w->n && fio_write(w->h, w->b, (s32)w->n) != (s32)w->n) w->err = 1;
    w->n = 0;
}

static void wr_byte(Wr *w, u8 v)
{
    if (w->n >= RBUF) wr_flush(w);
    w->b[w->n++] = v;
}

static void wr_be32(Wr *w, u32 v)
{
    wr_byte(w, (u8)(v >> 24)); wr_byte(w, (u8)(v >> 16));
    wr_byte(w, (u8)(v >> 8));  wr_byte(w, (u8)v);
}
static void wr_be16(Wr *w, u16 v) { wr_byte(w, (u8)(v >> 8)); wr_byte(w, (u8)v); }

static void wr_vlq(Wr *w, u32 v)
{
    u8 t[5];
    int n = 0;
    do { t[n++] = (u8)(v & 0x7F); v >>= 7; } while (v && n < 5);
    while (n > 0) {
        wr_byte(w, (u8)(t[n - 1] | (n > 1 ? 0x80 : 0)));
        n--;
    }
}

typedef struct { u32 at; u8 note; u8 used; } Off;

int smf_save(const char *path, Song *s)
{
    Wr w;
    int h, t, i, ntrk = 1;
    Off off[OFFQ];

    h = fio_create(path);
    if (h < 0) return SMF_ENOFILE;
    wr_init(&w, h);

    for (t = 1; t < MT_TRACKS; t++)
        if (s->trk[t].nev) ntrk++;

    wr_be32(&w, 0x4D546864UL);
    wr_be32(&w, 6);
    wr_be16(&w, 1);                 /* formato 1 */
    wr_be16(&w, (u16)ntrk);
    wr_be16(&w, (u16)s->ppqn);

    for (t = 0; t < MT_TRACKS; t++) {
        Track *tr = &s->trk[t];
        TrkIter it;
        u32 last = 0, lenpos, endpos;
        int live;

        if (t && !tr->nev) continue;

        wr_be32(&w, 0x4D54726BUL);
        wr_flush(&w);
        lenpos = (u32)fio_seek(h, 0, FIO_CUR);
        wr_be32(&w, 0);             /* lunghezza, riscritta alla fine */

        /* nome della traccia */
        if (tr->name[0]) {
            u32 l = (u32)strlen(tr->name);
            wr_vlq(&w, 0);
            wr_byte(&w, 0xFF); wr_byte(&w, 0x03); wr_vlq(&w, l);
            for (i = 0; i < (int)l; i++) wr_byte(&w, (u8)tr->name[i]);
        }
        if (t == 0) {               /* mappa del tempo */
            u32 us = 960000000UL / (s->tempo16 ? s->tempo16 : 1920u);
            wr_vlq(&w, 0);
            wr_byte(&w, 0xFF); wr_byte(&w, 0x51); wr_byte(&w, 3);
            wr_byte(&w, (u8)(us >> 16)); wr_byte(&w, (u8)(us >> 8)); wr_byte(&w, (u8)us);
            wr_vlq(&w, 0);
            wr_byte(&w, 0xFF); wr_byte(&w, 0x58); wr_byte(&w, 4);
            wr_byte(&w, s->sig_num ? s->sig_num : 4);
            { u8 dd = 2, d = s->sig_den ? s->sig_den : 4;
              dd = 0; while ((1 << dd) < d && dd < 7) dd++;
              wr_byte(&w, dd); }
            wr_byte(&w, 24); wr_byte(&w, 8);
        }

        memset(off, 0, sizeof(off));
        live = trk_first(tr, &it);

        for (;;) {
            u32 nexte = live ? it.abs : 0xFFFFFFFFu;
            u32 nexto = 0xFFFFFFFFu;
            int oi = -1;
            Event *e;

            for (i = 0; i < OFFQ; i++)
                if (off[i].used && off[i].at < nexto) { nexto = off[i].at; oi = i; }

            if (!live && oi < 0) break;

            if (oi >= 0 && nexto <= nexte) {            /* spegnimento */
                wr_vlq(&w, nexto - last);
                wr_byte(&w, (u8)(0x80 | (tr->chan & 15)));
                wr_byte(&w, off[oi].note);
                wr_byte(&w, 64);
                last = nexto;
                off[oi].used = 0;
                continue;
            }

            e = trk_event(&it);
            if (!e) { live = 0; continue; }
            switch (e->kind) {
            case EV_NOTE: {
                int k, f = -1;
                wr_vlq(&w, it.abs - last);
                wr_byte(&w, (u8)(0x90 | (tr->chan & 15)));
                wr_byte(&w, e->a);
                wr_byte(&w, e->b ? e->b : 1);
                last = it.abs;
                for (k = 0; k < OFFQ; k++) if (!off[k].used) { f = k; break; }
                if (f < 0) {                            /* coda piena */
                    wr_vlq(&w, 0);
                    wr_byte(&w, (u8)(0x80 | (tr->chan & 15)));
                    wr_byte(&w, e->a); wr_byte(&w, 64);
                } else {
                    off[f].used = 1;
                    off[f].note = e->a;
                    off[f].at = it.abs + (e->dur ? e->dur : 1);
                }
                break;
            }
            case EV_TEMPO:
                if (e->dur) {
                    u32 us = 960000000UL / (u32)e->dur;
                    wr_vlq(&w, it.abs - last);
                    wr_byte(&w, 0xFF); wr_byte(&w, 0x51); wr_byte(&w, 3);
                    wr_byte(&w, (u8)(us >> 16)); wr_byte(&w, (u8)(us >> 8));
                    wr_byte(&w, (u8)us);
                    last = it.abs;
                }
                break;
            case EV_CTRL:
                wr_vlq(&w, it.abs - last);
                wr_byte(&w, (u8)(0xB0 | (tr->chan & 15)));
                wr_byte(&w, e->a); wr_byte(&w, e->b);
                last = it.abs;
                break;
            case EV_PROG:
                wr_vlq(&w, it.abs - last);
                wr_byte(&w, (u8)(0xC0 | (tr->chan & 15)));
                wr_byte(&w, e->a);
                last = it.abs;
                break;
            case EV_PBEND:
                wr_vlq(&w, it.abs - last);
                wr_byte(&w, (u8)(0xE0 | (tr->chan & 15)));
                wr_byte(&w, e->a); wr_byte(&w, e->b);
                last = it.abs;
                break;
            case EV_PRESS:
                wr_vlq(&w, it.abs - last);
                wr_byte(&w, (u8)(0xD0 | (tr->chan & 15)));
                wr_byte(&w, e->a);
                last = it.abs;
                break;
            case EV_POLYAT:
                wr_vlq(&w, it.abs - last);
                wr_byte(&w, (u8)(0xA0 | (tr->chan & 15)));
                wr_byte(&w, e->a); wr_byte(&w, e->b);
                last = it.abs;
                break;
            default:
                break;
            }
            live = trk_next(&it);
        }

        wr_vlq(&w, 0);
        wr_byte(&w, 0xFF); wr_byte(&w, 0x2F); wr_byte(&w, 0);
        wr_flush(&w);
        endpos = (u32)fio_seek(h, 0, FIO_CUR);
        fio_seek(h, (s32)lenpos, FIO_SET);
        wr_be32(&w, endpos - lenpos - 4);
        wr_flush(&w);
        fio_seek(h, (s32)endpos, FIO_SET);
    }
    wr_flush(&w);
    fio_close(h);
    return w.err ? SMF_EWRITE : SMF_OK;
}
