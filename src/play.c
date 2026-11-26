/*  play.c - motore di riproduzione e registrazione.
 *
 *  CLOCK SENZA DERIVA. Il tempo non si calcola con virgola fissa (che
 *  arrotonda e deriva di decine di ms al minuto) ma con un accumulatore
 *  intero esatto: a ogni interrupt si somma num = tempo16 * PPQN e si
 *  avanza di un tick ogni volta che si supera den = 960 * Hz.
 *      tick/s = BPM * PPQN / 60 = tempo16 * PPQN / 960
 *  Nessuna divisione nell'interrupt, nessun errore di arrotondamento:
 *  dopo un'ora il sequencer e' ancora in fase col campione.
 *
 *  NOTE OFF. Le note portano la durata, quindi lo spegnimento va messo in
 *  coda: MT_MAXNOFF spegnimenti pendenti, scanditi a ogni tick. Si usa
 *  note-on con velocity 0 invece di 0x80 per non rompere il running status.
 *
 *  SALTO DI LOOP. Riposizionarsi costa O(eventi) perche' i delta vanno
 *  risommati: la prima volta si paga, poi i cursori del punto di loop
 *  restano in cache e il salto diventa una copia di 32 strutture.
 */
#include "play.h"
#include "midi.h"
#include "audio.h"
#include <string.h>

/* Lucchetto: il primo piano lo alza mentre sposta eventi dentro un chunk,
 * cosi' l'interrupt non legge memoria a meta' modifica. Il tempo NON si
 * perde: l'accumulatore continua a salire e al rilascio i tick arretrati
 * vengono eseguiti di fila. Un editing dura microsecondi, l'effetto e'
 * un jitter inferiore a un tick. */
static volatile u8 g_lock;

void play_lock(void)   { g_lock = 1; }
void play_unlock(void) { g_lock = 0; }

/* --------------------------------------------------------- utilita' */

static int track_audible(Player *p, Song *s, int t)
{
    Track *tr = &s->trk[t];
    if (tr->flags & TRF_MUTE) return 0;
    if (p->solo && !(tr->flags & TRF_SOLO)) return 0;
    return 1;
}

static void solo_scan(Player *p, Song *s)
{
    int t;
    p->solo = 0;
    for (t = 0; t < MT_TRACKS; t++)
        if (s->trk[t].flags & TRF_SOLO) { p->solo = 1; return; }
}

static void push_off(Player *p, u32 at, u8 st, u8 note)
{
    int i;
    /* nota uguale gia' in coda: ne allunghiamo la durata, non la duplichiamo */
    for (i = 0; i < (int)p->noff; i++)
        if (p->off[i].st == st && p->off[i].note == note) {
            p->off[i].at = at;
            return;
        }
    if (p->noff >= MT_MAXNOFF) {          /* coda piena: spegni la piu' vecchia */
        midi_msg(p->off[0].st, p->off[0].note, 0, 3);
        memmove(&p->off[0], &p->off[1], sizeof(PendOff) * (MT_MAXNOFF - 1));
        p->noff--;
    }
    p->off[p->noff].at = at;
    p->off[p->noff].st = st;
    p->off[p->noff].note = note;
    p->noff++;
}

void play_all_off(Player *p)
{
    int i;
    for (i = 0; i < (int)p->noff; i++)
        midi_msg(p->off[i].st, p->off[i].note, 0, 3);
    p->noff = 0;
}

/* -------------------------------------------------------------- tempo */

void play_set_tempo(Player *p, Song *s, u16 tempo16)
{
    if (tempo16 < 20 * 16) tempo16 = 20 * 16;
    if (tempo16 > 300 * 16) tempo16 = 300 * 16;
    p->tempo16 = tempo16;
    p->num = (u32)tempo16 * (u32)s->ppqn;
    p->den = 960u * (u32)p->hz;
    if (p->acc >= p->den) p->acc = 0;
}

void play_init(Player *p, Song *s, u16 hz)
{
    memset(p, 0, sizeof(Player));
    p->hz = hz ? hz : PLAY_HZ;
    play_set_tempo(p, s, s->tempo16);
    play_locate(p, s, 0);
}

/* ---------------------------------------------------------- posizione */

void play_locate(Player *p, Song *s, u32 tick)
{
    int t;
    play_all_off(p);
    midi_clear_rs();
    p->tick = tick;
    p->acc = 0;
    solo_scan(p, s);
    play_set_tempo(p, s, (u16)song_tempo_at(s, tick));
    for (t = 0; t < MT_TRACKS; t++)
        p->live[t] = (u8)trk_seek(&s->trk[t], tick, &p->cur[t]);
    p->click_ctr = (u16)(s->ppqn - (tick % s->ppqn));
    if (p->click_ctr == s->ppqn) p->click_ctr = 0;
    p->click_beat = (u16)((tick / s->ppqn) % (s->sig_num ? s->sig_num : 4));
}

/* i cursori del punto di loop vengono calcolati una volta sola */
static void loop_cache(Player *p, Song *s)
{
    int t;
    for (t = 0; t < MT_TRACKS; t++)
        p->looplive[t] = (u8)trk_seek(&s->trk[t], s->loop_start, &p->loopcur[t]);
    p->loopvalid = 1;
}

void play_refresh(Player *p, Song *s)
{
    solo_scan(p, s);
    p->loopvalid = 0;
    if (p->state == PS_STOP) return;
    /* dopo un editing i cursori possono puntare a chunk riciclati */
    play_locate(p, s, p->tick);
}

/* ------------------------------------------------------- avvio e stop */

void play_start(Player *p, Song *s, int rec)
{
    int t;
    if (p->state != PS_STOP) return;
    solo_scan(p, s);
    /* program change iniziali delle tracce usate */
    for (t = 0; t < MT_TRACKS; t++) {
        Track *tr = &s->trk[t];
        if ((tr->flags & TRF_USED) && tr->prog != 255 && tr->port == PORT_MIDI)
            midi_raw((u8)(0xC0 | tr->chan), tr->prog, 0, 2);
    }
    rec_reset();
    p->rec_notes = 0;
    p->state = rec ? PS_REC : PS_PLAY;
}

void play_stop(Player *p, Song *s)
{
    p->state = PS_STOP;
    play_all_off(p);
    midi_panic();
    audio_stop_all();
    (void)s;
}

/* ------------------------------------------------------- emissione */

static void emit(Player *p, Song *s, int t, Event *e)
{
    Track *tr = &s->trk[t];
    u8 st, v;
    int x;

    /* eventi di struttura: valgono anche a traccia mutata */
    switch (e->kind) {
    case EV_TEMPO:
        if (e->dur) play_set_tempo(p, s, e->dur);
        return;
    case EV_SIG:
        if (e->a) { s->sig_num = e->a; s->sig_den = e->b ? e->b : 4; }
        return;
    case EV_MARK:
    case EV_NOP:
        return;
    default:
        break;
    }

    if (!track_audible(p, s, t)) return;
    if (e->flag & EVF_MUTE) return;

    switch (e->kind) {
    case EV_NOTE:
        x = (int)e->a + (int)tr->transpose;
        if (x < 0 || x > 127) return;
        v = (u8)(((u32)e->b * (u32)tr->velscale) >> 6);
        if (v == 0) v = 1;
        if (v > 127) v = 127;
        if (tr->port == PORT_SMPL) {
            int sl = audio_note_slot((u8)x);
            if (sl != AU_NOSLOT) audio_trigger((u8)sl, v);
            return;
        }
        st = (u8)(0x90 | tr->chan);
        midi_msg(st, (u8)x, v, 3);
        push_off(p, p->tick + (e->dur ? e->dur : 1), st, (u8)x);
        break;
    case EV_SMPL:
        v = (u8)(((u32)e->b * (u32)tr->velscale) >> 6);
        audio_trigger(e->a, v ? v : 1);
        break;
    case EV_CTRL:
        midi_msg((u8)(0xB0 | tr->chan), e->a, e->b, 3);
        break;
    case EV_PROG:
        midi_msg((u8)(0xC0 | tr->chan), e->a, 0, 2);
        break;
    case EV_PBEND:
        midi_msg((u8)(0xE0 | tr->chan), e->a, e->b, 3);
        break;
    case EV_PRESS:
        midi_msg((u8)(0xD0 | tr->chan), e->a, 0, 2);
        break;
    case EV_POLYAT:
        midi_msg((u8)(0xA0 | tr->chan), e->a, e->b, 3);
        break;
    default:
        break;
    }
}

static void do_tick(Player *p, Song *s)
{
    int t, i;
    Event *e;

    /* 1) spegnimenti scaduti */
    for (i = 0; i < (int)p->noff; ) {
        if (p->off[i].at <= p->tick) {
            midi_msg(p->off[i].st, p->off[i].note, 0, 3);
            p->off[i] = p->off[p->noff - 1];
            p->noff--;
        } else i++;
    }

    /* 2) eventi dovuti, traccia per traccia */
    for (t = 0; t < MT_TRACKS; t++) {
        while (p->live[t] && p->cur[t].abs <= p->tick) {
            e = trk_event(&p->cur[t]);
            if (e) emit(p, s, t, e);
            p->live[t] = (u8)trk_next(&p->cur[t]);
        }
    }

    /* 3) metronomo */
    if (s->click_on) {
        if (p->click_ctr == 0) {
            u8 st = (u8)(0x90 | (s->click_chan & 15));
            u8 acc = (u8)(p->click_beat == 0 ? 112 : 72);
            midi_msg(st, s->click_note, acc, 3);
            push_off(p, p->tick + 6, st, s->click_note);
            p->click_ctr = s->ppqn;
            p->click_beat++;
            if (p->click_beat >= (s->sig_num ? s->sig_num : 4)) p->click_beat = 0;
        }
        p->click_ctr--;
    }

    p->tick++;

    /* 4) loop */
    if (s->loop_on && s->loop_end > s->loop_start && p->tick >= s->loop_end) {
        int k;
        play_all_off(p);
        midi_clear_rs();
        if (!p->loopvalid) loop_cache(p, s);
        for (k = 0; k < MT_TRACKS; k++) {
            p->cur[k] = p->loopcur[k];
            p->live[k] = p->looplive[k];
        }
        p->tick = s->loop_start;
        play_set_tempo(p, s, (u16)song_tempo_at(s, p->tick));
        p->click_ctr = (u16)(s->ppqn - (p->tick % s->ppqn));
        if (p->click_ctr == s->ppqn) p->click_ctr = 0;
        p->click_beat = (u16)((p->tick / s->ppqn) % (s->sig_num ? s->sig_num : 4));
    }
}

void play_service(Player *p, Song *s)
{
    if (p->state != PS_STOP) {
        p->acc += p->num;
        if (!g_lock) {
            while (p->acc >= p->den) {
                p->acc -= p->den;
                do_tick(p, s);
            }
        }
    }
    midi_service(p->tick);
    audio_tick();
}

/* ------------------------------------------------- battuta / display */

u32 play_bar(Player *p, Song *s, u32 tick, u16 *beat, u16 *tk)
{
    u32 tpb, tpbar, bar;
    (void)p;
    tpb = ((u32)s->ppqn * 4u) / (s->sig_den ? s->sig_den : 4);
    if (!tpb) tpb = s->ppqn;
    tpbar = tpb * (s->sig_num ? s->sig_num : 4);
    bar = tick / tpbar;
    if (beat) *beat = (u16)((tick % tpbar) / tpb);
    if (tk)   *tk   = (u16)(tick % tpb);
    return bar;
}

/* ------------------------------------------------------ registrazione */

#define RPEND 32
typedef struct { u32 tick; u8 note; u8 vel; u8 used; u8 rsv; } RecNote;

static RecNote g_pend[RPEND];
static u8  g_rstat, g_rd1, g_rn;

void rec_reset(void)
{
    memset(g_pend, 0, sizeof(g_pend));
    g_rstat = g_rd1 = g_rn = 0;
}

static int msg_len(u8 st)
{
    switch (st & 0xF0) {
    case 0xC0: case 0xD0: return 1;
    case 0x80: case 0x90: case 0xA0: case 0xB0: case 0xE0: return 2;
    default: return 0;
    }
}

static void rec_note_on(Player *p, u32 tick, u8 note, u8 vel)
{
    int i, f = -1;
    (void)p;
    for (i = 0; i < RPEND; i++) {
        if (g_pend[i].used && g_pend[i].note == note) { f = i; break; }
        if (!g_pend[i].used && f < 0) f = i;
    }
    if (f < 0) return;                       /* troppe note tenute */
    g_pend[f].used = 1;
    g_pend[f].tick = tick;
    g_pend[f].note = note;
    g_pend[f].vel = vel;
}

static void rec_note_off(Player *p, Song *s, u32 tick, u8 note)
{
    int i;
    Event e;
    Track *tr = &s->trk[s->rec_track];
    for (i = 0; i < RPEND; i++) {
        if (!g_pend[i].used || g_pend[i].note != note) continue;
        memset(&e, 0, sizeof(e));
        e.kind = EV_NOTE;
        e.a = note;
        e.b = g_pend[i].vel;
        e.dur = (tick > g_pend[i].tick) ? (u16)(tick - g_pend[i].tick) : 1;
        if (trk_insert(tr, g_pend[i].tick, &e)) {
            tr->flags |= TRF_USED;
            p->rec_notes++;
            s->dirty = 1;
        }
        g_pend[i].used = 0;
        return;
    }
}

static void rec_simple(Song *s, u32 tick, u8 kind, u8 a, u8 b)
{
    Event e;
    Track *tr = &s->trk[s->rec_track];
    memset(&e, 0, sizeof(e));
    e.kind = kind; e.a = a; e.b = b;
    if (trk_insert(tr, tick, &e)) { tr->flags |= TRF_USED; s->dirty = 1; }
}

/* Svuota la coda di ingresso MIDI e, se stiamo registrando, costruisce gli
 * eventi. Gira nel primo piano: l'allocatore non e' rientrante e non va
 * chiamato dall'interrupt. */
u32 rec_drain(Player *p, Song *s)
{
    u8 b;
    u32 tick, n = 0;

    while (midi_rx_get(&b, &tick)) {
        n++;
        if (b >= 0xF8) continue;                  /* realtime: ignorato  */
        if (b >= 0xF0) { g_rstat = 0; continue; } /* system common       */
        if (b >= 0x80) { g_rstat = b; g_rn = 0; continue; }
        if (!g_rstat) continue;                   /* dato senza status   */

        if (msg_len(g_rstat) == 2 && g_rn == 0) { g_rd1 = b; g_rn = 1; continue; }

        if (p->state != PS_REC) { g_rn = 0; continue; }

        switch (g_rstat & 0xF0) {
        case 0x90:
            if (b) rec_note_on(p, tick, g_rd1, b);
            else   rec_note_off(p, s, tick, g_rd1);
            break;
        case 0x80:
            rec_note_off(p, s, tick, g_rd1);
            break;
        case 0xB0: rec_simple(s, tick, EV_CTRL,   g_rd1, b); break;
        case 0xA0: rec_simple(s, tick, EV_POLYAT, g_rd1, b); break;
        case 0xE0: rec_simple(s, tick, EV_PBEND,  g_rd1, b); break;
        case 0xC0: rec_simple(s, tick, EV_PROG,   b, 0);     break;
        case 0xD0: rec_simple(s, tick, EV_PRESS,  b, 0);     break;
        default: break;
        }
        g_rn = 0;
    }
    return n;
}
