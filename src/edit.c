/*  edit.c - operazioni di editing non distruttive della memoria.
 *
 *  Scelta chiave: la quantizzazione lavora IN LOCO, senza copiare la
 *  traccia in un buffer temporaneo (su 512 KB non ce lo possiamo
 *  permettere). Si limita lo spostamento di ogni evento alla posizione dei
 *  due vicini: se due note cadono sulla stessa maglia finiscono sullo
 *  stesso tick, che e' esattamente il risultato musicale atteso.
 */
#include "mt.h"
#include <string.h>

#define DMAX 65535u
#define INRANGE(a,f,t) ((a) >= (f) && (a) < (t))
#define TAKE(e,a,f,t,s) (INRANGE(a,f,t) && (!(s) || ((e)->flag & EVF_SEL)))

/* puntatore all'evento successivo senza muovere l'iteratore */
static Event *peek_next(TrkIter *it)
{
    EvChunk *c;
    u16 ci, i;
    if (it->chunk == MT_NIL) return 0;
    c = CHUNK(it->chunk);
    i = (u16)(it->idx + 1);
    ci = it->chunk;
    while (i >= c->count) {
        ci = c->next;
        if (ci == MT_NIL) return 0;
        c = CHUNK(ci);
        i = 0;
    }
    return &c->ev[i];
}

static int is_timed(u8 kind)   /* eventi che la quantizzazione sposta */
{
    return kind == EV_NOTE || kind == EV_SMPL || kind == EV_CTRL ||
           kind == EV_PBEND || kind == EV_PROG || kind == EV_POLYAT ||
           kind == EV_PRESS;
}

u32 edit_quantize(Track *tr, u32 from, u32 to, u16 grid, u8 strength,
                  int sel_only)
{
    TrkIter it;
    Event *e, *nx;
    u32 n = 0, prev = 0, cur, next_abs, q, want;

    if (!grid) return 0;
    if (strength > 100) strength = 100;
    if (!trk_first(tr, &it)) return 0;

    do {
        e = trk_event(&it);
        cur = it.abs;
        nx = peek_next(&it);
        next_abs = nx ? cur + nx->delta : cur;

        if (!TAKE(e, cur, from, to, sel_only) || !is_timed(e->kind)) {
            prev = cur;
            continue;
        }

        /* maglia piu' vicina */
        q = ((cur + grid / 2) / grid) * grid;
        /* forza di quantizzazione: 100 = sulla maglia, 50 = a meta' strada */
        if (strength == 100) want = q;
        else if (q > cur) want = cur + ((q - cur) * strength) / 100u;
        else              want = cur - ((cur - q) * strength) / 100u;

        if (want < prev) want = prev;
        if (want > prev + DMAX) want = prev + DMAX;
        if (nx && want > next_abs) want = next_abs;

        if (want != cur) {
            e->delta = (u16)(want - prev);
            if (nx) nx->delta = (u16)(next_abs - want);
            it.abs = want;
            n++;
        }
        prev = want;
    } while (trk_next(&it));

    trk_recalc(tr);
    return n;
}

u32 edit_transpose(Track *tr, u32 from, u32 to, int semi, int sel_only)
{
    TrkIter it;
    Event *e;
    u32 n = 0;
    int v;

    if (!trk_first(tr, &it)) return 0;
    do {
        e = trk_event(&it);
        if (e->kind != EV_NOTE) continue;
        if (!TAKE(e, it.abs, from, to, sel_only)) continue;
        v = (int)e->a + semi;
        if (v < 0) v = 0;
        if (v > 127) v = 127;
        if ((u8)v != e->a) { e->a = (u8)v; n++; }
    } while (trk_next(&it));
    return n;
}

u32 edit_velocity(Track *tr, u32 from, u32 to, int delta, int sel_only)
{
    TrkIter it;
    Event *e;
    u32 n = 0;
    int v;

    if (!trk_first(tr, &it)) return 0;
    do {
        e = trk_event(&it);
        if (e->kind != EV_NOTE && e->kind != EV_SMPL) continue;
        if (!TAKE(e, it.abs, from, to, sel_only)) continue;
        v = (int)e->b + delta;
        if (v < 1) v = 1;
        if (v > 127) v = 127;
        if ((u8)v != e->b) { e->b = (u8)v; n++; }
    } while (trk_next(&it));
    return n;
}

u32 edit_length(Track *tr, u32 from, u32 to, int percent, int sel_only)
{
    TrkIter it;
    Event *e;
    u32 n = 0, d;

    if (percent < 1) percent = 1;
    if (!trk_first(tr, &it)) return 0;
    do {
        e = trk_event(&it);
        if (e->kind != EV_NOTE) continue;
        if (!TAKE(e, it.abs, from, to, sel_only)) continue;
        d = ((u32)e->dur * (u32)percent) / 100u;
        if (d < 1) d = 1;
        if (d > DMAX) d = DMAX;
        if ((u16)d != e->dur) { e->dur = (u16)d; n++; }
    } while (trk_next(&it));
    trk_recalc(tr);
    return n;
}

u32 edit_delete_range(Track *tr, u32 from, u32 to, int sel_only)
{
    TrkIter it;
    Event *e;
    u32 n = 0;
    int more;

    if (!trk_first(tr, &it)) return 0;
    more = 1;
    while (more) {
        e = trk_event(&it);
        if (!e) break;
        if (it.abs >= to) break;
        if (TAKE(e, it.abs, from, to, sel_only) && e->kind != EV_NOP) {
            more = trk_delete(tr, &it);
            n++;
        } else {
            more = trk_next(&it);
        }
    }
    trk_recalc(tr);
    return n;
}

u32 edit_select_range(Track *tr, u32 from, u32 to, int on)
{
    TrkIter it;
    Event *e;
    u32 n = 0;

    if (!trk_first(tr, &it)) return 0;
    do {
        e = trk_event(&it);
        if (!INRANGE(it.abs, from, to)) continue;
        if (on) e->flag |= EVF_SEL; else e->flag &= (u8)~EVF_SEL;
        n++;
    } while (trk_next(&it));
    return n;
}

/* --------------------------------------------------------- appunti */

static Track g_clip;
static int   g_clip_init = 0;
static u32   g_clip_len = 0;

static void clip_check(void)
{
    if (!g_clip_init) { trk_init(&g_clip); g_clip_init = 1; }
}

/* Dopo un pool_init() gli indici degli appunti non significano piu' nulla:
 * questa li azzera SENZA percorrere la catena (che punterebbe a memoria
 * riciclata). Da chiamare subito dopo ogni reinizializzazione dell'arena. */
void edit_clip_forget(void)
{
    trk_init(&g_clip);
    g_clip_init = 1;
    g_clip_len = 0;
}

void edit_clip_free(void)
{
    clip_check();
    trk_clear(&g_clip);
    g_clip_len = 0;
}

u32 edit_clip_count(void) { clip_check(); return g_clip.nev; }
u32 edit_clip_len(void)   { return g_clip_len; }

int edit_copy(Track *tr, u32 from, u32 to)
{
    TrkIter it;
    Event *e;

    clip_check();
    trk_clear(&g_clip);
    g_clip_len = (to > from) ? (to - from) : 0;

    if (!trk_first(tr, &it)) return 1;
    do {
        e = trk_event(&it);
        if (it.abs >= to) break;
        if (it.abs < from || e->kind == EV_NOP) continue;
        if (!trk_append(&g_clip, it.abs - from, e)) return 0;   /* memoria */
    } while (trk_next(&it));
    return 1;
}

/* mix=0: svuota prima la zona di destinazione; mix=1: sovrappone */
int edit_paste(Track *tr, u32 at, int mix)
{
    TrkIter it;
    Event *e;

    clip_check();
    if (g_clip.nev == 0) return 1;
    if (!mix && g_clip_len)
        edit_delete_range(tr, at, at + g_clip_len, 0);

    if (!trk_first(&g_clip, &it)) return 1;
    do {
        e = trk_event(&it);
        if (!trk_insert(tr, at + it.abs, e)) return 0;
    } while (trk_next(&it));
    trk_recalc(tr);
    return 1;
}
