/*  gemui.c - disegno e interazione. */
#include "gemui.h"
#include "dbg.h"
#include "str.h"
#include "audio.h"
#include "arec.h"

#ifdef GEMSHIM
# include "gemshim.h"
#else
# include <gem.h>
# include <osbind.h>
#endif

#define MAXROWS 64

static Song   *g_s;
static Player *g_p;
static short   g_wh = -1;
static short   g_vh;                 /* handle della workstation virtuale */
static short   g_cw = 8, g_ch = 8;   /* dimensione carattere di sistema   */
static short   g_wx, g_wy, g_ww, g_wh_px;
static short   g_sw, g_sh;           /* schermo */
static int     g_view = UI_ARRANGE;
static int     g_sel = 1;            /* traccia selezionata  */
static int     g_top;                /* prima riga visibile  */
static u32     g_seltick;            /* posizione del cursore di editing */
static char    g_title[40];
static char    g_infoln[90];
static char    g_path[128] = "A:\\*.MTS";

/* ------------------------------------------------------ primitive */

static void clip_set(short x, short y, short w, short h)
{
    short p[4];
    p[0] = x; p[1] = y; p[2] = (short)(x + w - 1); p[3] = (short)(y + h - 1);
    vs_clip(g_vh, 1, p);
}

static void fill(short x, short y, short w, short h, short col)
{
    short p[4];
    p[0] = x; p[1] = y; p[2] = (short)(x + w - 1); p[3] = (short)(y + h - 1);
    vsf_color(g_vh, col);
    vsf_interior(g_vh, FIS_SOLID);
    vsf_perimeter(g_vh, 0);
    vr_recfl(g_vh, p);
}

/* testo in coordinate di cella: colonna, riga (0 = prima riga utile) */
static void txt(int col, int row, const char *s, int inv)
{
    short x = (short)(g_wx + col * g_cw);
    short y = (short)(g_wy + row * g_ch);
    /* MD_TRANS, non MD_REPLACE: in modo "replace" il VDI riempie anche lo
     * sfondo della cella col colore 0, cioe' bianco, e il testo in negativo
     * (bianco su nero) diventa bianco su bianco: invisibile. In trasparenza
     * si disegnano solo i punti del carattere e lo sfondo gia' steso da
     * row_bg resta quello che e'. */
    vswr_mode(g_vh, MD_TRANS);
    vst_color(g_vh, inv ? 0 : 1);
    v_gtext(g_vh, x, y, s);
}

static void row_bg(int row, short col)
{
    fill((short)g_wx, (short)(g_wy + row * g_ch), g_ww, g_ch, col);
}

static int rows_visible(void)
{
    int r = g_wh_px / g_ch;
    if (r < 2) r = 2;
    if (r > MAXROWS) r = MAXROWS;
    return r;
}

static void work_get(void)
{
    wind_get(g_wh, WF_WORKXYWH, &g_wx, &g_wy, &g_ww, &g_wh_px);
}

/* ------------------------------------------------- vista TRACCE */

static int track_rows(void)
{
    return MT_TRACKS;
}

static void paint_arrange(int r0, int r1)
{
    char line[96], t[16];
    int r, t_idx, nr = rows_visible();

    for (r = r0; r < r1 && r < nr; r++) {
        if (r == 0) {                      /* intestazione */
            row_bg(0, 1);
            txt(0, 0, "TR CN NOME      EVENTI M S USCITA TRASP VEL", 1);
            continue;
        }
        t_idx = g_top + r - 1;
        line[0] = 0;
        if (t_idx >= track_rows()) { row_bg(r, 0); continue; }
        {
            Track *tr = &g_s->trk[t_idx];
            int inv = (t_idx == g_sel);
            row_bg(r, (short)(inv ? 1 : 0));

            scpy(line, u2s((u32)t_idx, t, 2, '0'), sizeof(line));
            scat(line, " ", sizeof(line));
            if (tr->flags & TRF_MASTER) scat(line, "--", sizeof(line));
            else scat(line, u2s((u32)tr->chan + 1, t, 2, ' '), sizeof(line));
            scat(line, " ", sizeof(line));
            {
                char nm[MT_NAMELEN + 2];
                int i;
                for (i = 0; i < MT_NAMELEN - 1; i++)
                    nm[i] = tr->name[i] ? tr->name[i] : ' ';
                nm[MT_NAMELEN - 1] = 0;
                scat(line, nm, sizeof(line));
            }
            scat(line, " ", sizeof(line));
            scat(line, u2s(tr->nev, t, 6, ' '), sizeof(line));
            scat(line, (tr->flags & TRF_MUTE) ? " M" : " .", sizeof(line));
            scat(line, (tr->flags & TRF_SOLO) ? " S" : " .", sizeof(line));
            /* tutte e tre larghe 8: se una e' piu' corta, tutta la riga
             * scivola di una colonna e l'intestazione non torna piu' */
            scat(line, (tr->flags & TRF_MASTER) ? " TEMPO  " :
                       (tr->port == PORT_SMPL ? " CAMPION" : " MIDI   "),
                 sizeof(line));
            {   /* trasposizione allineata a destra in 5 colonne, come TRASP */
                char *v = i2s(tr->transpose, t);
                int pad = 5 - slen(v);
                while (pad-- > 0) scat(line, " ", sizeof(line));
                scat(line, v, sizeof(line));
            }
            scat(line, " ", sizeof(line));
            scat(line, u2s((u32)tr->velscale, t, 3, ' '), sizeof(line));
            txt(0, r, line, inv);
        }
    }
}

/* ------------------------------------------------- vista EVENTI */

static void paint_events(int r0, int r1)
{
    char line[96], t[16];
    Track *tr = &g_s->trk[g_sel];
    TrkIter it;
    int r, nr = rows_visible(), idx = 0, live;

    if (r0 == 0) {
        row_bg(0, 1);
        scpy(line, "EVENTI  TR", sizeof(line));
        scat(line, u2s((u32)g_sel, t, 2, '0'), sizeof(line));
        scat(line, "  POSIZIONE TIPO  NOTA VAL  DURATA", sizeof(line));
        txt(0, 0, line, 1);
    }

    live = trk_first(tr, &it);
    /* salta le righe sopra la finestra */
    while (live && idx < g_top) { live = trk_next(&it); idx++; }

    for (r = (r0 > 0 ? r0 : 1); r < r1 && r < nr; r++) {
        Event *e;
        u32 bar;
        u16 beat, tick;
        if (!live) { row_bg(r, 0); continue; }
        e = trk_event(&it);
        if (!e) { row_bg(r, 0); live = 0; continue; }
        {
            int inv = (it.abs == g_seltick);
            row_bg(r, (short)(inv ? 1 : 0));
            bar = play_bar(g_p, g_s, it.abs, &beat, &tick);
            scpy(line, "        ", sizeof(line));
            scat(line, fmtpos(bar, beat, tick, t), sizeof(line));
            scat(line, " ", sizeof(line));
            scat(line, kindname(e->kind), sizeof(line));
            scat(line, " ", sizeof(line));
            if (e->kind == EV_NOTE)
                scat(line, notename(e->a, t), sizeof(line));
            else if (e->kind == EV_TEMPO) {
                scat(line, fmtbpm(e->dur, t), sizeof(line));
            } else {
                scat(line, u2s((u32)e->a, t, 4, ' '), sizeof(line));
            }
            scat(line, " ", sizeof(line));
            scat(line, u2s((u32)e->b, t, 3, ' '), sizeof(line));
            scat(line, "  ", sizeof(line));
            if (e->kind == EV_NOTE || e->kind == EV_SMPL)
                scat(line, u2s((u32)e->dur, t, 5, ' '), sizeof(line));
            txt(0, r, line, inv);
        }
        live = trk_next(&it);
        idx++;
    }
}

/* ---------------------------------------------------- ridisegno */

static void paint(void)
{
    if (g_view == UI_ARRANGE) paint_arrange(0, rows_visible());
    else                      paint_events(0, rows_visible());
}

static int rect_isect(short *a, short *b, short *out)
{
    short x1 = (a[0] > b[0]) ? a[0] : b[0];
    short y1 = (a[1] > b[1]) ? a[1] : b[1];
    short x2 = ((a[0] + a[2]) < (b[0] + b[2])) ? (short)(a[0] + a[2]) : (short)(b[0] + b[2]);
    short y2 = ((a[1] + a[3]) < (b[1] + b[3])) ? (short)(a[1] + a[3]) : (short)(b[1] + b[3]);
    out[0] = x1; out[1] = y1;
    out[2] = (short)(x2 - x1); out[3] = (short)(y2 - y1);
    return (out[2] > 0 && out[3] > 0);
}

static void redraw_area(short *dirty)
{
    short r[4], clip[4];

    if (g_wh < 0) return;
    work_get();
    wind_update(BEG_UPDATE);
    graf_mouse(M_OFF, 0);
    wind_get(g_wh, WF_FIRSTXYWH, &r[0], &r[1], &r[2], &r[3]);
    while (r[2] && r[3]) {
        if (rect_isect(r, dirty, clip)) {
            clip_set(clip[0], clip[1], clip[2], clip[3]);
            paint();
        }
        wind_get(g_wh, WF_NEXTXYWH, &r[0], &r[1], &r[2], &r[3]);
    }
    vs_clip(g_vh, 0, r);
    graf_mouse(M_ON, 0);
    wind_update(END_UPDATE);
}

void ui_redraw(void)
{
    short d[4];
    if (g_wh < 0) return;
    work_get();
    d[0] = g_wx; d[1] = g_wy; d[2] = g_ww; d[3] = g_wh_px;
    redraw_area(d);
    ui_info_update();
}

void ui_redraw_msg(short *msg)
{
    short d[4];
    d[0] = msg[4]; d[1] = msg[5]; d[2] = msg[6]; d[3] = msg[7];
    redraw_area(d);
}

/* --------------------------------------------- riga informazioni */

static int uguali(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

/* La riga informazioni si riscrive SOLO quando cambia davvero.
 *
 * Non e' un'ottimizzazione: e' la differenza fra un programma usabile e uno
 * che non si lascia aprire i menu. wind_set(WF_INFO) non scrive in un
 * angolo di memoria nostro, chiede all'AES di ridisegnare un pezzo della
 * cornice della finestra, e l'AES per farlo si prende lo schermo e nasconde
 * il puntatore. Il ciclo degli eventi passa di qui a ogni colpo di
 * MU_TIMER, dieci volte al secondo, anche a sequencer fermo e con il testo
 * identico a prima: dieci richieste al secondo all'AES per riscrivere le
 * stesse identiche lettere.
 *
 * Il risultato lo si vede: il puntatore lampeggia fra freccia e clessidra, e
 * quando si clicca sulla barra dei menu il tendone non riesce a restare
 * giu', perche' fra un disegno e l'altro arriva sempre un'altra richiesta
 * di ridisegno della cornice. Confrontare prima costa una ventina di byte
 * di stack e un giro di while; a sequencer fermo le chiamate all'AES
 * diventano zero. */
void ui_info_update(void)
{
    char t[16], b[sizeof(g_infoln)];
    u32 bar;
    u16 beat, tick;

    if (g_wh < 0) return;
    bar = play_bar(g_p, g_s, g_p->tick, &beat, &tick);
    scpy(b, " ", sizeof(b));
    scat(b, fmtpos(bar, beat, tick, t), sizeof(b));
    scat(b, "  ", sizeof(b));
    scat(b, fmtbpm(g_p->tempo16, t), sizeof(b));
    scat(b, " BPM  ", sizeof(b));
    scat(b, u2s((u32)g_s->sig_num, t, 0, ' '), sizeof(b));
    scat(b, "/", sizeof(b));
    scat(b, u2s((u32)g_s->sig_den, t, 0, ' '), sizeof(b));
    scat(b, g_p->state == PS_REC ? "  REC " :
            (g_p->state == PS_PLAY ? "  PLAY" : "  STOP"), sizeof(b));
    scat(b, g_s->loop_on ? " LOOP" : "     ", sizeof(b));
    scat(b, g_s->click_on ? " CLICK" : "      ", sizeof(b));
    scat(b, "  LIBERI ", sizeof(b));
    scat(b, u2s((pool_total() - pool_used()) * MT_BLOCK / 1024u, t, 0, ' '),
         sizeof(b));
    scat(b, "K", sizeof(b));
    if (g_s->dirty) scat(b, "  *", sizeof(b));

    if (uguali(b, g_infoln)) return;        /* niente e' cambiato */
    scpy(g_infoln, b, sizeof(g_infoln));
    wind_set(g_wh, WF_INFO, (short)(((long)g_infoln) >> 16),
             (short)(((long)g_infoln) & 0xFFFF), 0, 0);
}

/* Scrive un testo qualunque nella riga informazioni della finestra.
 * Serve al misuratore di livello durante la registrazione: aggiornarlo
 * li' costa una wind_set e non disturba il disegno della finestra. */
void ui_status(const char *s)
{
    if (g_wh < 0) return;
    scpy(g_infoln, " ", sizeof(g_infoln));
    scat(g_infoln, s, sizeof(g_infoln));
    wind_set(g_wh, WF_INFO, (short)(((long)g_infoln) >> 16),
             (short)(((long)g_infoln) & 0xFFFF), 0, 0);
}

static void slider_update(void)
{
    int total = (g_view == UI_ARRANGE) ? track_rows() : (int)g_s->trk[g_sel].nev;
    int page = rows_visible() - 1;
    int pos, size;

    if (total < 1) total = 1;
    size = (page >= total) ? 1000 : (page * 1000) / total;
    if (size < 50) size = 50;
    pos = (total > page) ? (g_top * 1000) / (total - page) : 0;
    if (pos > 1000) pos = 1000;
    wind_set(g_wh, WF_VSLSIZE, (short)size, 0, 0, 0);
    wind_set(g_wh, WF_VSLIDE, (short)pos, 0, 0, 0);
}

/* ------------------------------------------------- scorrimento */

static void clamp_top(void)
{
    int total = (g_view == UI_ARRANGE) ? track_rows() : (int)g_s->trk[g_sel].nev;
    int page = rows_visible() - 1;
    int max = total - page;
    if (max < 0) max = 0;
    if (g_top > max) g_top = max;
    if (g_top < 0) g_top = 0;
}

void ui_arrow(int kind)
{
    int page = rows_visible() - 1;
    switch (kind) {
    case WA_UPLINE: g_top--; break;
    case WA_DNLINE: g_top++; break;
    case WA_UPPAGE: g_top -= page; break;
    case WA_DNPAGE: g_top += page; break;
    default: return;
    }
    clamp_top();
    slider_update();
    ui_redraw();
}

void ui_vslid(int pos)
{
    int total = (g_view == UI_ARRANGE) ? track_rows() : (int)g_s->trk[g_sel].nev;
    int page = rows_visible() - 1;
    int max = total - page;
    if (max < 0) max = 0;
    g_top = (max * pos) / 1000;
    clamp_top();
    slider_update();
    ui_redraw();
}

void ui_resized(short *msg)
{
    wind_set(g_wh, WF_CURRXYWH, msg[4], msg[5], msg[6], msg[7]);
    work_get();
    clamp_top();
    slider_update();
    ui_redraw();
}

void ui_moved(short *msg)
{
    wind_set(g_wh, WF_CURRXYWH, msg[4], msg[5], msg[6], msg[7]);
    work_get();
}

/* --------------------------------------------------- selezione */

void ui_select(int t)
{
    int page;
    if (t < 0) t = 0;
    if (t >= MT_TRACKS) t = MT_TRACKS - 1;
    g_sel = t;
    if (g_view == UI_ARRANGE) {
        page = rows_visible() - 1;
        if (g_sel < g_top) g_top = g_sel;
        if (g_sel >= g_top + page) g_top = g_sel - page + 1;
        clamp_top();
    } else {
        g_top = 0;
        g_seltick = 0;
    }
    slider_update();
    ui_redraw();
}

int ui_selected(void) { return g_sel; }
u32 ui_sel_tick(void) { return g_seltick; }

/* sposta il cursore di editing nella lista eventi */
void ui_cursor_move(int dir)
{
    Track *tr = &g_s->trk[g_sel];
    TrkIter it;
    u32 prev = 0;
    int live;

    if (g_view != UI_EVENTS) return;
    live = trk_first(tr, &it);
    if (!live) return;
    if (dir > 0) {
        while (live && it.abs <= g_seltick) live = trk_next(&it);
        if (live) g_seltick = it.abs;
    } else {
        while (live && it.abs < g_seltick) { prev = it.abs; live = trk_next(&it); }
        g_seltick = prev;
    }
    ui_redraw();
}

void ui_set_view(int v)
{
    g_view = v;
    g_top = 0;
    slider_update();
    scpy(g_title, v == UI_ARRANGE ? " MIDITRAK ST - TRACCE "
                                  : " MIDITRAK ST - EVENTI ", sizeof(g_title));
    wind_set(g_wh, WF_NAME, (short)(((long)g_title) >> 16),
             (short)(((long)g_title) & 0xFFFF), 0, 0);
    ui_redraw();
}

int ui_get_view(void) { return g_view; }

void ui_click(short mx, short my, short nclicks)
{
    int row;
    work_get();
    if (mx < g_wx || my < g_wy) return;
    row = (my - g_wy) / g_ch;
    if (row < 1) return;
    if (g_view == UI_ARRANGE) {
        int t = g_top + row - 1;
        if (t >= MT_TRACKS) return;
        /* colonne M e S: scatto diretto */
        {
            int col = (mx - g_wx) / g_cw;
            /* colonna 23 = M, colonna 25 = S nel tracciato della riga */
            if (col == 22 || col == 23) g_s->trk[t].flags ^= TRF_MUTE;
            else if (col == 24 || col == 25) g_s->trk[t].flags ^= TRF_SOLO;
        }
        ui_select(t);
        if (nclicks > 1) ui_set_view(UI_EVENTS);
    } else {
        Track *tr = &g_s->trk[g_sel];
        TrkIter it;
        int idx = 0, want = g_top + row - 1, live = trk_first(tr, &it);
        while (live && idx < want) { live = trk_next(&it); idx++; }
        if (live) { g_seltick = it.abs; ui_redraw(); }
    }
}

/* ------------------------------------------------------ pannelli */

void ui_alert(const char *msg)
{
    char b[200];
    scpy(b, "[1][", sizeof(b));
    scat(b, msg, sizeof(b));
    scat(b, "][ OK ]", sizeof(b));
    form_alert(1, b);
}

int ui_confirm(const char *msg)
{
    char b[200];
    scpy(b, "[2][", sizeof(b));
    scat(b, msg, sizeof(b));
    scat(b, "][ SI | NO ]", sizeof(b));
    return form_alert(2, b) == 1;
}

void ui_busy(int on)
{
    graf_mouse(on ? 2 : 0, 0);      /* 2 = clessidra, 0 = freccia */
}

int ui_fsel(const char *title, const char *ext, char *out, int maxlen)
{
    char name[16];
    short button = 0;
    int i;

    /* sostituisce l'estensione nel modello del percorso */
    for (i = 0; g_path[i]; i++) ;
    while (i > 0 && g_path[i] != '.') i--;
    if (i > 0) scpy(g_path + i + 1, ext, 8);
    name[0] = 0;
    (void)title;
    if (!fsel_input(g_path, name, &button) || !button || !name[0]) return 0;

    /* ricompone percorso + nome */
    scpy(out, g_path, maxlen);
    for (i = 0; out[i]; i++) ;
    while (i > 0 && out[i] != '\\' && out[i] != ':') i--;
    if (out[i] == '\\' || out[i] == ':') out[i + 1] = 0;
    else out[0] = 0;
    scat(out, name, maxlen);
    return 1;
}

/* Pannello di parametri: niente albero di oggetti GEM, solo VDI e
 * tastiera. Frecce su/giu' per cambiare campo, cifre per scrivere,
 * frecce destra/sinistra per piu'/meno uno, RETURN conferma, ESC annulla. */
int ui_panel(const char *title, Field *f, int nf)
{
    short px, py, pw, ph, msg[8], mx, my, mb, ks, key, nc, ev;
    char line[64], t[16];
    int cur = 0, i, typed = 0, done = 0, ret = 0;

    pw = (short)(42 * g_cw);
    ph = (short)((nf + 5) * g_ch);
    px = (short)((g_sw - pw) / 2);
    py = (short)((g_sh - ph) / 2);

    form_dial(FMD_START, px, py, pw, ph, px, py, pw, ph);
    form_dial(FMD_GROW, px, py, pw, ph, px, py, pw, ph);

    while (!done) {
        /* --- disegno --- */
        graf_mouse(M_OFF, 0);
        clip_set(px, py, pw, ph);
        fill(px, py, pw, ph, 0);
        {   short b[10];
            b[0] = px; b[1] = py; b[2] = (short)(px + pw - 1); b[3] = py;
            b[4] = (short)(px + pw - 1); b[5] = (short)(py + ph - 1);
            b[6] = px; b[7] = (short)(py + ph - 1); b[8] = px; b[9] = py;
            vsl_color(g_vh, 1); vsl_type(g_vh, 1); vsl_width(g_vh, 1);
            vswr_mode(g_vh, MD_REPLACE);
            v_pline(g_vh, 5, b);
        }
        fill(px, py, pw, g_ch, 1);
        vst_color(g_vh, 0);
        v_gtext(g_vh, (short)(px + g_cw), (short)(py + 1), title);
        vst_color(g_vh, 1);

        for (i = 0; i < nf; i++) {
            char lab[26];
            int j;
            for (j = 0; j < 20; j++)
                lab[j] = f[i].label[j] ? f[i].label[j] : ' ';
            lab[20] = 0;
            scpy(line, lab, sizeof(line));
            scat(line, " ", sizeof(line));
            if (f[i].kind == FK_ONOFF)
                scat(line, f[i].val ? "[X] SI " : "[ ] NO ", sizeof(line));
            else if (f[i].kind == FK_NOTE)
                scat(line, notename((u8)f[i].val, t), sizeof(line));
            else if (f[i].kind == FK_TEXT)
                scat(line, f[i].text ? f[i].text : "", sizeof(line));
            else
                scat(line, i2s(f[i].val, t), sizeof(line));
            if (i == cur) scat(line, " <", sizeof(line));
            fill((short)(px + g_cw), (short)(py + (i + 2) * g_ch),
                 (short)(pw - 2 * g_cw), g_ch, 0);
            vst_color(g_vh, 1);
            v_gtext(g_vh, (short)(px + g_cw), (short)(py + (i + 2) * g_ch), line);
        }
        v_gtext(g_vh, (short)(px + g_cw), (short)(py + (nf + 3) * g_ch),
                "RETURN = OK   ESC = ANNULLA");
        graf_mouse(M_ON, 0);

        /* --- tastiera --- */
        ev = (short)evnt_multi(MU_KEYBD, 0, 0, 0, 0, 0, 0, 0, 0,
                               0, 0, 0, 0, 0, msg, 0UL,
                               &mx, &my, &mb, &ks, &key, &nc);
        if (!(ev & MU_KEYBD)) continue;
        {
            int sc = (key >> 8) & 0xFF;
            int as = key & 0xFF;
            Field *c = &f[cur];

            if (as == 13 || as == 10) { ret = 1; done = 1; continue; }
            if (as == 27) { ret = 0; done = 1; continue; }
            if (sc == 0x48) { cur = (cur > 0) ? cur - 1 : nf - 1; typed = 0; continue; }
            if (sc == 0x50 || as == 9) { cur = (cur + 1) % nf; typed = 0; continue; }

            if (c->kind == FK_TEXT) {
                int l = c->text ? slen(c->text) : 0;
                if (as == 8 && l > 0) c->text[l - 1] = 0;
                else if (as >= 32 && as < 127 && c->text && l < c->textmax - 1) {
                    c->text[l] = (char)as; c->text[l + 1] = 0;
                }
                continue;
            }
            if (c->kind == FK_ONOFF) {
                if (as == ' ' || sc == 0x4B || sc == 0x4D) c->val = !c->val;
                continue;
            }
            if (sc == 0x4B) { if (c->val > c->min) c->val--; typed = 0; }
            else if (sc == 0x4D) { if (c->val < c->max) c->val++; typed = 0; }
            else if (as >= '0' && as <= '9') {
                s32 v = typed ? c->val * 10 + (as - '0') : (as - '0');
                if (v > c->max) v = c->max;
                c->val = v;
                typed = 1;
            } else if (as == 8) { c->val /= 10; if (c->val < c->min) c->val = c->min; }
            else if (as == '-' && c->min < 0) { c->val = -c->val; }
            if (c->val < c->min && !typed) c->val = c->min;
        }
    }

    for (i = 0; i < nf; i++) {
        if (f[i].kind == FK_TEXT) continue;
        if (f[i].val < f[i].min) f[i].val = f[i].min;
        if (f[i].val > f[i].max) f[i].val = f[i].max;
    }

    form_dial(FMD_SHRINK, px, py, pw, ph, px, py, pw, ph);
    form_dial(FMD_FINISH, px, py, pw, ph, px, py, pw, ph);
    return ret;
}

/* ------------------------------------------------- apri / chiudi */

int ui_init(Song *s, Player *p)
{
    short work_in[11], work_out[57];
    short dummy, i;

    g_s = s; g_p = p;
    if (appl_init() < 0) { DBG("ui: appl_init < 0"); return 0; }
    DBG("ui: appl_init ok");
    graf_handle(&g_cw, &g_ch, &dummy, &dummy);
    for (i = 0; i < 10; i++) work_in[i] = 1;
    work_in[10] = 2;
    g_vh = (short)graf_handle(&g_cw, &g_ch, &dummy, &dummy);
    v_opnvwk(work_in, &g_vh, work_out);
    DBGN("ui: handle vdi", g_vh);
    if (!g_vh) return 0;
    g_sw = (short)(work_out[0] + 1);
    g_sh = (short)(work_out[1] + 1);
    vst_alignment(g_vh, TA_LEFT, 5, &dummy, &dummy);
    vswr_mode(g_vh, MD_REPLACE);
    vst_effects(g_vh, 0);
    return 1;
}

void ui_exit(void)
{
    if (g_vh) v_clsvwk(g_vh);
    appl_exit();
}

int ui_open(void)
{
    short x, y, w, h;

    /* La finestra occupa l'area di lavoro della scrivania, cioe' tutto lo
     * schermo meno la barra dei menu. Chiederla all'AES e' l'unico modo
     * corretto: calcolarsela da soli fa finire la cornice fuori schermo,
     * perche' barra del titolo e riga informativa stanno SOPRA l'area utile. */
    wind_get(0, WF_WORKXYWH, &x, &y, &w, &h);
    DBGN("ui: scrivania x", x); DBGN("ui: scrivania y", y);
    DBGN("ui: scrivania w", w); DBGN("ui: scrivania h", h);
    g_wh = (short)wind_create(NAME | CLOSER | FULLER | MOVER | SIZER | INFO |
                              UPARROW | DNARROW | VSLIDE,
                              x, y, w, h);
    DBGN("ui: wind_create", g_wh);
    if (g_wh < 0) return 0;
    scpy(g_title, " MIDITRAK ST - TRACCE ", sizeof(g_title));
    wind_set(g_wh, WF_NAME, (short)(((long)g_title) >> 16),
             (short)(((long)g_title) & 0xFFFF), 0, 0);
    wind_open(g_wh, x, y, w, h);
    DBG("ui: wind_open fatto");
    work_get();
    slider_update();
    ui_redraw();
    return 1;
}

void ui_close(void)
{
    if (g_wh >= 0) { wind_close(g_wh); wind_delete(g_wh); g_wh = -1; }
}

short ui_wh(void) { return g_wh; }

void ui_screen(short *w, short *h, short *cw, short *ch)
{
    if (w)  *w = g_sw;
    if (h)  *h = g_sh;
    if (cw) *cw = g_cw;
    if (ch) *ch = g_ch;
}
