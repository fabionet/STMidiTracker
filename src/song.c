/*  song.c - modello dati: traccia = catena di chunk da 256 byte.
 *
 *  Gli eventi sono in ordine di tempo e memorizzano il DELTA in tick dal
 *  precedente (come un file MIDI), non il tempo assoluto: due byte bastano
 *  e lo spostamento di un brano intero non richiede di riscrivere nulla.
 *  Le note portano la DURATA: una nota = un evento, non due. A 96 PPQN
 *  un evento occupa 8 byte, quindi 1 KB = 128 note.
 *
 *  Delta oltre 65535 tick (circa 11 minuti a 120 BPM) vengono coperti da
 *  eventi EV_NOP riempitivi.
 */
#include "mt.h"
#include <string.h>

#define DMAX 65535u

/* ------------------------------------------------------------ chunk */

static u16 chunk_new(void)
{
    u16 c = pool_alloc(1);
    EvChunk *p;
    if (c == MT_NIL) return MT_NIL;
    p = CHUNK(c);
    p->next = MT_NIL;
    p->count = 0;
    p->rsv1 = p->rsv2 = 0;
    return c;
}

u32 trk_chunks(Track *tr)
{
    u32 n = 0, guard = pool_total() + 1;
    u16 c = tr->head;
    while (c != MT_NIL && guard--) { n++; c = CHUNK(c)->next; }
    return n;
}

void trk_init(Track *tr)
{
    memset(tr, 0, sizeof(Track));
    tr->head = tr->tail = MT_NIL;
    tr->prog = 255;
    tr->velscale = 64;
    tr->port = PORT_MIDI;
}

void trk_clear(Track *tr)
{
    u16 c = tr->head, n;
    u32 guard = pool_total() + 1;
    while (c != MT_NIL && guard--) { n = CHUNK(c)->next; pool_free(c, 1); c = n; }
    tr->head = tr->tail = MT_NIL;
    tr->nev = tr->len = tr->last = 0;
}

/* ------------------------------------------------------- inserimento */

/* Inserisce *e nella posizione (*pci,*pi), cioe' PRIMA dell'evento che vi
 * si trova. Se il chunk e' pieno lo divide a meta'. Al ritorno (*pci,*pi)
 * punta all'evento appena inserito. Ritorna 0 se la memoria e' esaurita. */
static int ins_pos(Track *tr, u16 *pci, u16 *pi, const Event *e)
{
    EvChunk *c;

    if (*pci == MT_NIL) {                 /* traccia ancora vuota */
        u16 nc = chunk_new();
        if (nc == MT_NIL) return 0;
        tr->head = tr->tail = nc;
        *pci = nc; *pi = 0;
    }
    c = CHUNK(*pci);

    if (c->count >= MT_EVPERCHUNK && *pi >= c->count && c->next == MT_NIL) {
        /* append in coda a un chunk pieno: niente divisione, chunk nuovo.
         * Cosi' la scrittura sequenziale (import SMF, registrazione) riempie
         * i chunk al 100% invece di lasciarli a meta'. */
        u16 nc = chunk_new();
        if (nc == MT_NIL) return 0;
        c->next = nc;
        tr->tail = nc;
        *pci = nc; *pi = 0;
        c = CHUNK(nc);
    }
    else if (c->count >= MT_EVPERCHUNK) { /* divisione del chunk */
        u16 nc = chunk_new();
        EvChunk *n;
        u16 half = MT_EVPERCHUNK / 2, mv;
        if (nc == MT_NIL) return 0;
        n = CHUNK(nc);
        mv = (u16)(c->count - half);
        memcpy(n->ev, &c->ev[half], (u32)mv * sizeof(Event));
        n->count = mv;
        c->count = half;
        n->next = c->next;
        c->next = nc;
        if (tr->tail == *pci) tr->tail = nc;
        if (*pi >= half) { *pci = nc; *pi = (u16)(*pi - half); c = n; }
    }

    if (*pi > c->count) *pi = c->count;
    if (*pi < c->count)
        memmove(&c->ev[*pi + 1], &c->ev[*pi],
                (u32)(c->count - *pi) * sizeof(Event));
    c->ev[*pi] = *e;
    c->count++;
    tr->nev++;
    return 1;
}

/* avanza la posizione di uno; se finisce il chunk passa al successivo */
static void pos_adv(u16 *pci, u16 *pi)
{
    EvChunk *c = CHUNK(*pci);
    (*pi)++;
    if (*pi >= c->count && c->next != MT_NIL) { *pci = c->next; *pi = 0; }
}

/* Inserisce la catena NOP+evento per coprire un salto di `gap` tick. */
static int ins_gap(Track *tr, u16 ci, u16 i, u32 gap, const Event *e)
{
    Event tmp;
    while (gap > DMAX) {
        memset(&tmp, 0, sizeof(tmp));
        tmp.delta = (u16)DMAX;
        tmp.kind = EV_NOP;
        if (!ins_pos(tr, &ci, &i, &tmp)) return 0;
        pos_adv(&ci, &i);
        gap -= DMAX;
    }
    tmp = *e;
    tmp.delta = (u16)gap;
    return ins_pos(tr, &ci, &i, &tmp);
}

int trk_insert(Track *tr, u32 at, const Event *e)
{
    u16 ci, i;
    u32 acc = 0, prev = 0;
    EvChunk *c;
    Event *fol = 0;

    /* via rapida: in coda */
    if (tr->head == MT_NIL || at >= tr->last)
        return trk_append(tr, at, e);

    /* cerca il primo evento con tempo assoluto > at */
    ci = tr->head; i = 0;
    while (ci != MT_NIL) {
        c = CHUNK(ci);
        while (i < c->count) {
            acc += c->ev[i].delta;
            if (acc > at) { fol = &c->ev[i]; goto found; }
            prev = acc;
            i++;
        }
        ci = c->next; i = 0;
    }
found:
    if (fol) {
        /* l'evento seguente conserva la sua posizione assoluta */
        fol->delta = (u16)(acc - at);
        if (!ins_gap(tr, ci, i, at - prev, e)) {
            fol->delta = (u16)(acc - prev);   /* ripristina */
            return 0;
        }
    } else {
        if (!ins_gap(tr, ci, i, at - prev, e)) return 0;
    }
    if (at + e->dur > tr->len) tr->len = at + e->dur;
    return 1;
}

int trk_append(Track *tr, u32 at, const Event *e)
{
    u16 ci, i;
    u32 gap;

    if (tr->head != MT_NIL && at < tr->last) return trk_insert(tr, at, e);

    if (tr->head == MT_NIL) { ci = MT_NIL; i = 0; gap = at; }
    else {
        ci = tr->tail;
        i = CHUNK(ci)->count;
        gap = at - tr->last;
    }
    if (!ins_gap(tr, ci, i, gap, e)) return 0;
    tr->last = at;
    if (at + e->dur > tr->len) tr->len = at + e->dur;
    return 1;
}

/* ----------------------------------------------------------- scansione */

int trk_first(Track *tr, TrkIter *it)
{
    it->chunk = tr->head; it->idx = 0; it->abs = 0;
    while (it->chunk != MT_NIL && CHUNK(it->chunk)->count == 0)
        it->chunk = CHUNK(it->chunk)->next;
    if (it->chunk == MT_NIL) return 0;
    it->abs = CHUNK(it->chunk)->ev[0].delta;
    return 1;
}

int trk_next(TrkIter *it)
{
    EvChunk *c;
    if (it->chunk == MT_NIL) return 0;
    c = CHUNK(it->chunk);
    it->idx++;
    while (it->idx >= c->count) {
        it->chunk = c->next;
        if (it->chunk == MT_NIL) return 0;
        c = CHUNK(it->chunk);
        it->idx = 0;
    }
    it->abs += c->ev[it->idx].delta;
    return 1;
}

Event *trk_event(TrkIter *it)
{
    EvChunk *c;
    if (it->chunk == MT_NIL) return 0;
    c = CHUNK(it->chunk);
    if (it->idx >= c->count) return 0;
    return &c->ev[it->idx];
}

/* Posiziona sull'evento piu' vicino con tempo >= at. 0 = oltre la fine. */
int trk_seek(Track *tr, u32 at, TrkIter *it)
{
    if (!trk_first(tr, it)) return 0;
    while (it->abs < at) {
        if (!trk_next(it)) return 0;
    }
    return 1;
}

/* ---------------------------------------------------------- rimozione */

static void unlink_chunk(Track *tr, u16 target)
{
    u16 c = tr->head, prev = MT_NIL;
    while (c != MT_NIL && c != target) { prev = c; c = CHUNK(c)->next; }
    if (c != target) return;
    if (prev == MT_NIL) tr->head = CHUNK(c)->next;
    else                CHUNK(prev)->next = CHUNK(c)->next;
    if (tr->tail == target) tr->tail = (prev == MT_NIL) ? tr->head : prev;
    pool_free(target, 1);
    if (tr->head == MT_NIL) tr->tail = MT_NIL;
}

/* Cancella l'evento puntato. Gli eventi successivi NON si spostano: il
 * delta del cancellato passa al successivo. Se la somma non entra in 16 bit
 * l'evento viene convertito in EV_NOP (occupa 8 byte ma non suona).
 * Al ritorno l'iteratore punta all'evento successivo; 0 = fine traccia. */
int trk_delete(Track *tr, TrkIter *it)
{
    EvChunk *c;
    Event *e, *nx = 0;
    u32 sum, nextabs = 0;
    u16 d, nxchunk = MT_NIL, n;

    if (it->chunk == MT_NIL) return 0;
    c = CHUNK(it->chunk);
    if (!c || it->idx >= c->count) return 0;
    e = &c->ev[it->idx];
    d = e->delta;

    /* individua l'evento successivo, anche se sta nel chunk dopo */
    if (it->idx + 1 < c->count) {
        nx = &c->ev[it->idx + 1];
        nxchunk = it->chunk;
    } else {
        n = c->next;
        while (n != MT_NIL && CHUNK(n)->count == 0) n = CHUNK(n)->next;
        if (n != MT_NIL) { nx = &CHUNK(n)->ev[0]; nxchunk = n; }
    }

    if (nx) {
        nextabs = it->abs + nx->delta;      /* prima di toccare i delta! */
        sum = (u32)nx->delta + d;
        if (sum > DMAX) {
            /* il salto non entrerebbe in 16 bit: l'evento resta come
             * riempitivo muto invece di deformare i tempi successivi */
            memset(e, 0, sizeof(Event));
            e->delta = d;
            e->kind = EV_NOP;
            return trk_next(it);
        }
        nx->delta = (u16)sum;
    }

    if (it->idx + 1 < c->count)
        memmove(&c->ev[it->idx], &c->ev[it->idx + 1],
                (u32)(c->count - it->idx - 1) * sizeof(Event));
    c->count--;
    if (tr->nev) tr->nev--;

    if (!nx) {                              /* era l'ultimo evento */
        if (c->count == 0) unlink_chunk(tr, it->chunk);
        trk_recalc(tr);
        it->chunk = MT_NIL;
        return 0;
    }
    if (c->count == 0) {
        unlink_chunk(tr, it->chunk);
        it->chunk = nxchunk; it->idx = 0;
    } else if (it->idx >= c->count) {
        it->chunk = nxchunk; it->idx = 0;
    }
    it->abs = nextabs;
    return 1;
}

/* ------------------------------------------------------- manutenzione */

void trk_recalc(Track *tr)
{
    TrkIter it;
    Event *e;
    u32 n = 0, len = 0, last = 0;

    if (trk_first(tr, &it)) do {
        e = trk_event(&it);
        n++;
        last = it.abs;
        if (it.abs + e->dur > len) len = it.abs + e->dur;
    } while (trk_next(&it));

    tr->nev = n;
    tr->len = len;
    tr->last = last;
}

/* ------------------------------------------------------------- canzone */

void song_init(Song *s)
{
    int i;
    memset(s, 0, sizeof(Song));
    for (i = 0; i < MT_TRACKS; i++) {
        trk_init(&s->trk[i]);
        s->trk[i].chan = (u8)(i & 15);
    }
    s->ppqn = MT_PPQN;
    s->tempo16 = 120 * 16;
    s->sig_num = 4; s->sig_den = 4;
    s->trk[0].flags = TRF_MASTER | TRF_USED;
    memcpy(s->trk[0].name, "MASTER", 7);
    s->click_note = 37;
    s->click_chan = 9;
    s->rec_track = 1;
    s->loop_end = MT_PPQN * 4 * 4;
    memcpy(s->name, "SENZANOME", 10);
}

void song_clear(Song *s)
{
    int i;
    for (i = 0; i < MT_TRACKS; i++) trk_clear(&s->trk[i]);
    song_init(s);
}

u32 song_length(Song *s)
{
    u32 i, m = 0;
    for (i = 0; i < MT_TRACKS; i++)
        if (s->trk[i].len > m) m = s->trk[i].len;
    return m;
}

int song_tempo_at(Song *s, u32 tick)
{
    TrkIter it;
    Event *e;
    int bpm16 = s->tempo16;
    if (trk_first(&s->trk[0], &it)) do {
        if (it.abs > tick) break;
        e = trk_event(&it);
        if (e->kind == EV_TEMPO && e->dur) bpm16 = e->dur;
    } while (trk_next(&it));
    return bpm16;
}

int song_free_track(Song *s)
{
    int i;
    for (i = 1; i < MT_TRACKS; i++)
        if (!(s->trk[i].flags & TRF_USED) && s->trk[i].nev == 0) return i;
    return -1;
}
