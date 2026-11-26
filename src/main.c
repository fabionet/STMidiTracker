/*  Copyright (C) 2026 fabionet
 *
 *  Questo file fa parte di MIDITRAK ST, software libero: puoi
 *  ridistribuirlo e modificarlo secondo la GNU General Public License
 *  versione 3 o successiva, pubblicata dalla Free Software Foundation.
 *  Nessuna garanzia, nemmeno implicita. Il testo sta in LICENSE; se manca:
 *  <https://www.gnu.org/licenses/>.
 */
/*  main.c - avvio, menu, ciclo degli eventi, comandi.
 *
 *  L'ordine di avvio conta: prima si prende la memoria (una volta sola e
 *  tutta), poi si installano gli interrupt, per ultima si apre la
 *  finestra. All'uscita si smonta in ordine inverso: un interrupt lasciato
 *  attivo dopo la fine del programma manda in crash la macchina al primo
 *  accesso a memoria liberata.
 */
#include "mt.h"
#include "play.h"
#include "midi.h"
#include "clock.h"
#include "audio.h"
#include "arec.h"
#include "wav.h"
#include "smf.h"
#include "sfile.h"
#include "demo.h"
#include "gemui.h"
#include "str.h"
#include "menu.h"
#include "dbg.h"
#include <string.h>

#ifdef GEMSHIM
# include "gemshim.h"
#else
# include <gem.h>
# include <osbind.h>
#endif

/* menu: vedi menu.c */

/* ------------------------------------------------------ stato globale */

static Song   g_song;
static Player g_play;
static void  *g_arena;
static u32    g_arena_sz;
static char   g_file[128];
static int    g_quit;
static int    g_cw = 8, g_ch = 8, g_sw = 640, g_sh = 400;

/* --------------------------------------------------------- utilita' */

static u32 ticks_per_bar(void)
{
    u32 tpb = ((u32)g_song.ppqn * 4u) / (g_song.sig_den ? g_song.sig_den : 4);
    if (!tpb) tpb = g_song.ppqn;
    return tpb * (g_song.sig_num ? g_song.sig_num : 4);
}

/* intervallo su cui agiscono i comandi di editing: i localizzatori */
static void edit_range(u32 *from, u32 *to)
{
    if (g_song.loop_end > g_song.loop_start) {
        *from = g_song.loop_start;
        *to = g_song.loop_end;
    } else {
        *from = 0;
        *to = 0xFFFFFFFFu;
    }
}

static void menu_refresh(void)
{
    Track *tr = &g_song.trk[ui_selected()];
    menu_icheck(menu_tree(), menu_item_mute(), (tr->flags & TRF_MUTE) ? 1 : 0);
    menu_icheck(menu_tree(), menu_item_solo(), (tr->flags & TRF_SOLO) ? 1 : 0);
    menu_icheck(menu_tree(), menu_item_loop(), g_song.loop_on ? 1 : 0);
    menu_icheck(menu_tree(), menu_item_click(), g_song.click_on ? 1 : 0);
}

static void touched(void)
{
    g_song.dirty = 1;
    play_lock();
    play_refresh(&g_play, &g_song);
    play_unlock();
    ui_redraw();
}

static int ask_save(void)
{
    if (!g_song.dirty) return 1;
    return ui_confirm("Il brano e' stato modificato.|Proseguire perdendo le modifiche?");
}

static void msg_count(const char *what, u32 n)
{
    char b[80], t[16];
    scpy(b, what, sizeof(b));
    scat(b, ": ", sizeof(b));
    scat(b, u2s(n, t, 0, ' '), sizeof(b));
    scat(b, " eventi", sizeof(b));
    ui_alert(b);
}

/* ------------------------------------------------------- comandi file */

static void cmd_new(void)
{
    if (!ask_save()) return;
    play_stop(&g_play, &g_song);
    { int i; for (i = 0; i < MT_TRACKS; i++) trk_clear(&g_song.trk[i]); }
    edit_clip_forget();
    DBG("main: avvio");
    song_init(&g_song);
    play_init(&g_play, &g_song, PLAY_HZ);
    g_file[0] = 0;
    ui_select(1);
    ui_redraw();
}

static void cmd_open(void)
{
    char path[128];
    int rc;
    if (!ask_save()) return;
    if (!ui_fsel("Apri brano", "MTS", path, sizeof(path))) return;
    play_stop(&g_play, &g_song);
    ui_busy(1);
    rc = sf_load(path, &g_song);
    ui_busy(0);
    if (rc != SF_OK) { ui_alert(sf_error(rc)); return; }
    scpy(g_file, path, sizeof(g_file));
    play_init(&g_play, &g_song, PLAY_HZ);
    ui_select(1);
    ui_redraw();
}

/* Il brano dimostrativo. Non apre nessun file: lo costruisce in memoria,
 * campioni compresi (vedi demo.c), perche' su una macchina senza strumenti
 * attaccati sia comunque possibile SENTIRE che il programma suona. */
static void cmd_demo(void)
{
    if (!ask_save()) return;
    play_stop(&g_play, &g_song);
    ui_busy(1);
    {
        int ok = demo_make(&g_song);
        ui_busy(0);
        g_file[0] = 0;
        play_init(&g_play, &g_song, PLAY_HZ);
        ui_select(1);
        ui_redraw();
        ui_info_update();
        if (!ok) {
            ui_alert("Memoria insufficiente|per il brano dimostrativo.");
            return;
        }
    }
    if (demo_slots() == 4)
        ui_alert("Demo pronta: 8 battute.|Barra spaziatrice = suona.|"
                 "Batteria: altoparlante.|Basso, accordi e melodia|"
                 "escono dalla presa MIDI.");
    else
        ui_alert("Demo pronta, ma senza|memoria per i campioni:|"
                 "si sente solo il MIDI.");
}

static void cmd_save(int askname)
{
    int rc;
    if (askname || !g_file[0]) {
        char path[128];
        if (!ui_fsel("Salva brano", "MTS", path, sizeof(path))) return;
        scpy(g_file, path, sizeof(g_file));
    }
    ui_busy(1);
    rc = sf_save(g_file, &g_song);
    ui_busy(0);
    if (rc != SF_OK) ui_alert(sf_error(rc));
    else ui_info_update();
}

static void cmd_import(void)
{
    char path[128];
    int rc;
    if (!ask_save()) return;
    if (!ui_fsel("Importa MIDI", "MID", path, sizeof(path))) return;
    play_stop(&g_play, &g_song);
    ui_busy(1);
    rc = smf_load(path, &g_song);
    ui_busy(0);
    if (rc != SMF_OK) { ui_alert(smf_error(rc)); return; }
    g_file[0] = 0;
    play_init(&g_play, &g_song, PLAY_HZ);
    ui_select(1);
    ui_redraw();
}

static void cmd_export(void)
{
    char path[128];
    int rc;
    if (!ui_fsel("Esporta MIDI", "MID", path, sizeof(path))) return;
    ui_busy(1);
    rc = smf_save(path, &g_song);
    ui_busy(0);
    if (rc != SMF_OK) ui_alert(smf_error(rc));
}

/* ----------------------------------------------------- comandi edit */

static void cmd_quant(void)
{
    static Field f[4];
    u32 from, to, n;
    static const char *lab0 = "Maglia (1/n di nota)";
    edit_range(&from, &to);
    f[0].label = lab0; f[0].val = 16; f[0].min = 1; f[0].max = 64; f[0].kind = FK_NUM;
    f[1].label = "Forza (%)";  f[1].val = 100; f[1].min = 1; f[1].max = 100; f[1].kind = FK_NUM;
    f[2].label = "Da battuta"; f[2].val = (s32)(from / ticks_per_bar() + 1);
    f[2].min = 1; f[2].max = 9999; f[2].kind = FK_NUM;
    f[3].label = "A battuta";  f[3].val = (to == 0xFFFFFFFFu) ? 9999 :
                 (s32)(to / ticks_per_bar() + 1);
    f[3].min = 1; f[3].max = 9999; f[3].kind = FK_NUM;
    if (!ui_panel(" QUANTIZZAZIONE ", f, 4)) return;
    from = (u32)(f[2].val - 1) * ticks_per_bar();
    to   = (u32)(f[3].val - 1) * ticks_per_bar();
    if (to <= from) to = 0xFFFFFFFFu;
    play_lock();
    n = edit_quantize(&g_song.trk[ui_selected()], from, to,
                      (u16)((g_song.ppqn * 4u) / (u32)f[0].val),
                      (u8)f[1].val, 0);
    play_unlock();
    touched();
    msg_count("Quantizzati", n);
}

static void cmd_transp(void)
{
    static Field f[3];
    u32 from, to, n;
    edit_range(&from, &to);
    f[0].label = "Semitoni";   f[0].val = 0; f[0].min = -48; f[0].max = 48; f[0].kind = FK_NUM;
    f[1].label = "Da battuta"; f[1].val = (s32)(from / ticks_per_bar() + 1);
    f[1].min = 1; f[1].max = 9999; f[1].kind = FK_NUM;
    f[2].label = "A battuta";  f[2].val = (to == 0xFFFFFFFFu) ? 9999 :
                 (s32)(to / ticks_per_bar() + 1);
    f[2].min = 1; f[2].max = 9999; f[2].kind = FK_NUM;
    if (!ui_panel(" TRASPOSIZIONE ", f, 3)) return;
    from = (u32)(f[1].val - 1) * ticks_per_bar();
    to   = (u32)(f[2].val - 1) * ticks_per_bar();
    if (to <= from) to = 0xFFFFFFFFu;
    play_lock();
    n = edit_transpose(&g_song.trk[ui_selected()], from, to, (int)f[0].val, 0);
    play_unlock();
    touched();
    msg_count("Trasposti", n);
}

static void cmd_velo(void)
{
    static Field f[1];
    u32 from, to, n;
    edit_range(&from, &to);
    f[0].label = "Variazione velocity"; f[0].val = 0; f[0].min = -127;
    f[0].max = 127; f[0].kind = FK_NUM;
    if (!ui_panel(" VELOCITY ", f, 1)) return;
    play_lock();
    n = edit_velocity(&g_song.trk[ui_selected()], from, to, (int)f[0].val, 0);
    play_unlock();
    touched();
    msg_count("Modificati", n);
}

static void cmd_len(void)
{
    static Field f[1];
    u32 from, to, n;
    edit_range(&from, &to);
    f[0].label = "Durata (% attuale)"; f[0].val = 100; f[0].min = 1;
    f[0].max = 400; f[0].kind = FK_NUM;
    if (!ui_panel(" DURATA NOTE ", f, 1)) return;
    play_lock();
    n = edit_length(&g_song.trk[ui_selected()], from, to, (int)f[0].val, 0);
    play_unlock();
    touched();
    msg_count("Modificate", n);
}

static void cmd_cut(int keep)
{
    u32 from, to;
    Track *tr = &g_song.trk[ui_selected()];
    edit_range(&from, &to);
    if (!edit_copy(tr, from, (to == 0xFFFFFFFFu) ? tr->len + 1 : to)) {
        ui_alert("Memoria esaurita negli appunti.");
        return;
    }
    if (!keep) {
        play_lock();
        edit_delete_range(tr, from, (to == 0xFFFFFFFFu) ? tr->len + 1 : to, 0);
        play_unlock();
        touched();
    }
    msg_count("Negli appunti", edit_clip_count());
}

static void cmd_paste(void)
{
    u32 from, to;
    edit_range(&from, &to);
    if (edit_clip_count() == 0) { ui_alert("Gli appunti sono vuoti."); return; }
    play_lock();
    if (!edit_paste(&g_song.trk[ui_selected()], from, 0))
        ui_alert("Memoria esaurita: incollato solo in parte.");
    play_unlock();
    touched();
}

static void cmd_del(void)
{
    u32 from, to, n;
    Track *tr = &g_song.trk[ui_selected()];
    edit_range(&from, &to);
    play_lock();
    n = edit_delete_range(tr, from, (to == 0xFFFFFFFFu) ? tr->len + 1 : to, 0);
    play_unlock();
    touched();
    msg_count("Cancellati", n);
}


/* ------------------------------------------- editing di un evento

   Senza tastiera MIDI collegata il brano si scrive da qui: la lista
   eventi e' il vero editor. Il tipo di evento e' un campo come gli
   altri, cosi' un solo pannello copre note, controller, program,
   pitch bend e attacchi di campione. */

static const char *const g_kindsel[5] = { "nota", "controller", "program",
                                          "pitch bend", "campione" };
static const u8 g_kindmap[5] = { EV_NOTE, EV_CTRL, EV_PROG, EV_PBEND, EV_SMPL };

static int kind_index(u8 kind)
{
    int i;
    for (i = 0; i < 5; i++) if (g_kindmap[i] == kind) return i;
    return 0;
}

/* trova l'evento sotto il cursore della lista; 0 se non c'e' */
static int find_cursor(TrkIter *it)
{
    Track *tr = &g_song.trk[ui_selected()];
    if (!trk_first(tr, it)) return 0;
    do {
        if (it->abs == ui_sel_tick()) return 1;
        if (it->abs > ui_sel_tick()) return 0;
    } while (trk_next(it));
    return 0;
}

static void fill_event_fields(Field *f, u8 kind, u32 at, u8 a, u8 b, u16 dur)
{
    u32 tpb = ((u32)g_song.ppqn * 4u) / (g_song.sig_den ? g_song.sig_den : 4);
    u32 tpbar = ticks_per_bar();
    if (!tpb) tpb = g_song.ppqn;

    f[0].label = "Tipo (0-4)";      f[0].val = kind_index(kind);
    f[0].min = 0; f[0].max = 4; f[0].kind = FK_NUM;
    f[1].label = "Battuta";         f[1].val = (s32)(at / tpbar + 1);
    f[1].min = 1; f[1].max = 9999; f[1].kind = FK_NUM;
    f[2].label = "Movimento";       f[2].val = (s32)((at % tpbar) / tpb + 1);
    f[2].min = 1; f[2].max = 32; f[2].kind = FK_NUM;
    f[3].label = "Tick nel movimento"; f[3].val = (s32)(at % tpb);
    f[3].min = 0; f[3].max = (s32)tpb - 1; f[3].kind = FK_NUM;
    f[4].label = "Nota / dato 1";   f[4].val = a;
    f[4].min = 0; f[4].max = 127; f[4].kind = (kind == EV_NOTE) ? FK_NOTE : FK_NUM;
    f[5].label = "Velocity / dato 2"; f[5].val = b ? b : 100;
    f[5].min = 0; f[5].max = 127; f[5].kind = FK_NUM;
    f[6].label = "Durata (tick)";   f[6].val = dur ? dur : (s32)(tpb / 2);
    f[6].min = 0; f[6].max = 65535; f[6].kind = FK_NUM;
}

static u32 fields_to_tick(Field *f)
{
    u32 tpb = ((u32)g_song.ppqn * 4u) / (g_song.sig_den ? g_song.sig_den : 4);
    if (!tpb) tpb = g_song.ppqn;
    return (u32)(f[1].val - 1) * ticks_per_bar() +
           (u32)(f[2].val - 1) * tpb + (u32)f[3].val;
}

static void fields_to_event(Field *f, Event *e)
{
    u8 kind = g_kindmap[f[0].val & 7];
    memset(e, 0, sizeof(Event));
    e->kind = kind;
    e->a = (u8)f[4].val;
    e->b = (u8)f[5].val;
    e->dur = (u16)((kind == EV_NOTE || kind == EV_SMPL) ? f[6].val : 0);
    if (kind == EV_SMPL && e->a >= MT_SLOTS) e->a = 0;
    if ((kind == EV_NOTE || kind == EV_SMPL) && e->b == 0) e->b = 100;
    if ((kind == EV_NOTE) && e->dur == 0) e->dur = 1;
}

static void cmd_eins(void)
{
    static Field f[7];
    Event e;
    u32 at;
    char b[70], t[16];

    fill_event_fields(f, EV_NOTE, ui_sel_tick(), 60, 100, 0);
    if (!ui_panel(" INSERISCI EVENTO ", f, 7)) return;
    at = fields_to_tick(f);
    fields_to_event(f, &e);
    play_lock();
    if (!trk_insert(&g_song.trk[ui_selected()], at, &e)) {
        play_unlock();
        ui_alert("Memoria esaurita: evento non inserito.");
        return;
    }
    g_song.trk[ui_selected()].flags |= TRF_USED;
    play_unlock();
    touched();
    scpy(b, "Inserito ", sizeof(b));
    scat(b, g_kindsel[f[0].val & 7], sizeof(b));
    scat(b, " a ", sizeof(b));
    { u32 bar; u16 be, tk; bar = play_bar(&g_play, &g_song, at, &be, &tk);
      scat(b, fmtpos(bar, be, tk, t), sizeof(b)); }
    ui_status(b);
}

static void cmd_eedit(void)
{
    static Field f[7];
    TrkIter it;
    Event *pe, ne;
    u32 oldat, newat;

    if (ui_get_view() != UI_EVENTS) { ui_set_view(UI_EVENTS); }
    if (!find_cursor(&it)) { ui_alert("Nessun evento sotto il cursore."); return; }
    pe = trk_event(&it);
    if (!pe) return;
    oldat = it.abs;
    fill_event_fields(f, pe->kind, oldat, pe->a, pe->b, pe->dur);
    if (!ui_panel(" MODIFICA EVENTO ", f, 7)) return;
    newat = fields_to_tick(f);
    fields_to_event(f, &ne);

    play_lock();
    if (newat == oldat) {
        pe->kind = ne.kind; pe->a = ne.a; pe->b = ne.b; pe->dur = ne.dur;
        trk_recalc(&g_song.trk[ui_selected()]);
    } else {
        if (!find_cursor(&it)) { play_unlock(); return; }
        trk_delete(&g_song.trk[ui_selected()], &it);
        if (!trk_insert(&g_song.trk[ui_selected()], newat, &ne)) {
            play_unlock();
            ui_alert("Memoria esaurita: evento perso nello spostamento.");
            touched();
            return;
        }
    }
    play_unlock();
    touched();
}

static void cmd_edel(void)
{
    TrkIter it;
    if (!find_cursor(&it)) { ui_alert("Nessun evento sotto il cursore."); return; }
    play_lock();
    trk_delete(&g_song.trk[ui_selected()], &it);
    trk_recalc(&g_song.trk[ui_selected()]);
    play_unlock();
    touched();
}

/* --------------------------------------------------- comandi traccia */

static void cmd_tparam(void)
{
    static Field f[6];
    Track *tr = &g_song.trk[ui_selected()];
    f[0].label = "Canale MIDI (1-16)"; f[0].val = tr->chan + 1; f[0].min = 1;
    f[0].max = 16; f[0].kind = FK_NUM;
    f[1].label = "Program (0=nessuno)"; f[1].val = (tr->prog == 255) ? 0 : tr->prog + 1;
    f[1].min = 0; f[1].max = 128; f[1].kind = FK_NUM;
    f[2].label = "Trasposizione"; f[2].val = tr->transpose; f[2].min = -48;
    f[2].max = 48; f[2].kind = FK_NUM;
    f[3].label = "Velocity (64=1.00)"; f[3].val = tr->velscale; f[3].min = 1;
    f[3].max = 255; f[3].kind = FK_NUM;
    f[4].label = "Uscita campioni"; f[4].val = (tr->port == PORT_SMPL);
    f[4].min = 0; f[4].max = 1; f[4].kind = FK_ONOFF;
    f[5].label = "Mute"; f[5].val = (tr->flags & TRF_MUTE) ? 1 : 0;
    f[5].min = 0; f[5].max = 1; f[5].kind = FK_ONOFF;
    if (!ui_panel(" PARAMETRI TRACCIA ", f, 6)) return;
    tr->chan = (u8)(f[0].val - 1);
    tr->prog = (u8)(f[1].val ? (f[1].val - 1) : 255);
    tr->transpose = (s8)f[2].val;
    tr->velscale = (u8)f[3].val;
    tr->port = (u8)(f[4].val ? PORT_SMPL : PORT_MIDI);
    if (f[5].val) tr->flags |= TRF_MUTE; else tr->flags &= (u8)~TRF_MUTE;
    tr->flags |= TRF_USED;
    touched();
    menu_refresh();
}

static void cmd_tname(void)
{
    static Field f[1];
    static char buf[MT_NAMELEN];
    Track *tr = &g_song.trk[ui_selected()];
    scpy(buf, tr->name, sizeof(buf));
    f[0].label = "Nome traccia"; f[0].kind = FK_TEXT;
    f[0].text = buf; f[0].textmax = MT_NAMELEN;
    if (!ui_panel(" NOME TRACCIA ", f, 1)) return;
    scpy(tr->name, buf, MT_NAMELEN);
    tr->flags |= TRF_USED;
    touched();
}

static void cmd_tclear(void)
{
    if (!ui_confirm("Svuotare la traccia selezionata?")) return;
    play_stop(&g_play, &g_song);
    play_lock();
    trk_clear(&g_song.trk[ui_selected()]);
    play_unlock();
    touched();
}

/* -------------------------------------------------- comandi campioni */

static int ask_slot(const char *title)
{
    static Field f[1];
    f[0].label = "Slot (0-7)"; f[0].val = 0; f[0].min = 0;
    f[0].max = MT_SLOTS - 1; f[0].kind = FK_NUM;
    if (!ui_panel(title, f, 1)) return -1;
    return (int)f[0].val;
}

static void cmd_sload(void)
{
    char path[128];
    int sl, rc;
    sl = ask_slot(" CARICA CAMPIONE ");
    if (sl < 0) return;
    if (!ui_fsel("Carica WAV", "WAV", path, sizeof(path))) return;
    ui_busy(1);
    rc = audio_load(sl, path, audio_rate());
    ui_busy(0);
    if (rc != WAV_OK) { ui_alert(wav_error(rc)); return; }
    {
        char b[90], t[16];
        Slot *s = audio_slot(sl);
        scpy(b, "Caricato ", sizeof(b));
        scat(b, s->name, sizeof(b));
        scat(b, "|", sizeof(b));
        scat(b, u2s(s->len / 1024u, t, 0, ' '), sizeof(b));
        scat(b, " KB, ", sizeof(b));
        scat(b, u2s(s->len * 1000u / (audio_rate() ? audio_rate() : 1), t, 0, ' '),
             sizeof(b));
        scat(b, " ms", sizeof(b));
        ui_alert(b);
    }
}

static void cmd_sunload(void)
{
    int sl = ask_slot(" SCARICA CAMPIONE ");
    if (sl < 0) return;
    audio_unload(sl);
    ui_info_update();
}

static void cmd_ssave(void)
{
    char path[128];
    int sl = ask_slot(" SALVA CAMPIONE ");
    Slot *s;
    if (sl < 0) return;
    s = audio_slot(sl);
    if (!s || s->block == MT_NIL) { ui_alert("Lo slot e' vuoto."); return; }
    if (!ui_fsel("Salva WAV", "WAV", path, sizeof(path))) return;
    ui_busy(1);
    if (!wav_write8(path, (s8 *)pool_ptr(s->block), s->len, audio_rate()))
        ui_alert("Scrittura del WAV non riuscita.");
    ui_busy(0);
}

static void cmd_smap(void)
{
    static Field f[2];
    f[0].label = "Nota"; f[0].val = 36; f[0].min = 0; f[0].max = 127;
    f[0].kind = FK_NOTE;
    f[1].label = "Slot (8=nessuno)"; f[1].val = 0; f[1].min = 0;
    f[1].max = MT_SLOTS; f[1].kind = FK_NUM;
    if (!ui_panel(" MAPPA NOTE / CAMPIONI ", f, 2)) return;
    audio_set_map((u8)f[0].val,
                  (u8)((f[1].val >= MT_SLOTS) ? AU_NOSLOT : f[1].val));
}

static void cmd_sport(void)
{
    static Field f[2];
    f[0].label = "Indirizzo (x1000 hex)"; f[0].val = (s32)(arec_port() >> 12);
    f[0].min = 0; f[0].max = 0xFFFF; f[0].kind = FK_NUM;
    f[1].label = "Unipolare (xor 128)"; f[1].val = 1; f[1].min = 0; f[1].max = 1;
    f[1].kind = FK_ONOFF;
    if (!ui_panel(" PORTA CAMPIONATORE ", f, 2)) return;
    arec_set_port(((u32)f[0].val) << 12, (u8)(f[1].val ? 0x80 : 0x00));
}

/* Registrazione audio: pannello con misuratore di livello. */
static void cmd_srec(void)
{
    static Field f[3];
    short msg[8], mx, my, mb, ks, key, nc, ev;
    u32 kb, maxb;
    int sl, running = 1;
    char b[90], t[16];

    if (!arec_available()) {
        scpy(b, "Registrazione non disponibile:|", sizeof(b));
        scat(b, arec_why()[0] ? arec_why() : "nessun campionatore", sizeof(b));
        scat(b, "|Serve un campionatore 8 bit|sulla porta cartuccia"
                "|(sul Falcon basta il CODEC).", sizeof(b));
        ui_alert(b);
        return;
    }
    kb = (pool_largest_run() * MT_BLOCK) / 1024u;
    /* col CODEC servono anche 16 KB per il buffer circolare della cattura:
     * non si possono offrire all'utente, o l'allocazione fallisce dopo */
    if (arec_codec()) kb = (kb > 20u) ? kb - 20u : 0u;
    if (kb < 4) { ui_alert("Memoria contigua insufficiente."); return; }

    f[0].label = "Slot di destinazione"; f[0].val = 0; f[0].min = 0;
    f[0].max = MT_SLOTS - 1; f[0].kind = FK_NUM;
    f[1].label = "Durata massima (KB)"; f[1].val = (s32)((kb > 64) ? 64 : kb);
    f[1].min = 1; f[1].max = (s32)kb; f[1].kind = FK_NUM;
    f[2].label = "Soglia di attacco"; f[2].val = 8; f[2].min = 0; f[2].max = 127;
    f[2].kind = FK_NUM;
    if (!ui_panel(" REGISTRA AUDIO ", f, 3)) return;

    sl = (int)f[0].val;
    maxb = (u32)f[1].val * 1024u;
    if (!arec_prepare(maxb)) { ui_alert("Allocazione del buffer non riuscita."); return; }

    play_stop(&g_play, &g_song);
    arec_start((u8)f[2].val);

    /* attesa con misuratore: SPAZIO/RETURN ferma, ESC annulla */
    while (running) {
        ev = (short)evnt_multi(MU_KEYBD | MU_TIMER, 0, 0, 0, 0, 0, 0, 0, 0,
                               0, 0, 0, 0, 0, msg, 100UL,
                               &mx, &my, &mb, &ks, &key, &nc);
        /* Col CODEC del Falcon e' il DMA a catturare: qui si travasa quello
         * che ha messo da parte. Dalla cartuccia invece ci pensa gia'
         * l'interrupt, e questa chiamata non fa niente. */
        arec_drain();
        if (ev & MU_KEYBD) {
            int as = key & 0xFF;
            if (as == 27) { arec_stop(); arec_free(); return; }
            if (as == 13 || as == 10 || as == ' ') { arec_stop(); running = 0; }
        }
        if (arec_state() == AR_FULL) running = 0;
        {
            u8 pk = arec_peak();
            char bar[40];
            int i, nb = (int)((u32)pk * 24u / 128u);
            for (i = 0; i < nb && i < 24; i++) bar[i] = '#';
            bar[i] = 0;
            scpy(b, (arec_state() == AR_ARM) ? "ATTESA  " : "REC     ", sizeof(b));
            scat(b, u2s(arec_len() / 1024u, t, 3, ' '), sizeof(b));
            scat(b, " KB  [", sizeof(b));
            scat(b, bar, sizeof(b));
            scat(b, "]", sizeof(b));
            ui_status(b);     /* misuratore nella riga informazioni */
        }
    }

    if (!arec_len()) { arec_free(); ui_alert("Niente registrato."); return; }
    arec_trim(4);
    if (!arec_to_slot(sl, audio_rate())) { arec_free(); ui_alert("Slot non valido."); return; }
    scpy(b, "Registrati ", sizeof(b));
    scat(b, u2s(audio_slot(sl)->len / 1024u, t, 0, ' '), sizeof(b));
    scat(b, " KB nello slot ", sizeof(b));
    scat(b, u2s((u32)sl, t, 0, ' '), sizeof(b));
    ui_alert(b);
    ui_info_update();
}

/* -------------------------------------------------- comandi opzioni */

static void cmd_otempo(void)
{
    static Field f[2];
    f[0].label = "Tempo (BPM)"; f[0].val = g_song.tempo16 / 16;
    f[0].min = 20; f[0].max = 300; f[0].kind = FK_NUM;
    f[1].label = "Decimi di BPM"; f[1].val = ((g_song.tempo16 % 16) * 10) / 16;
    f[1].min = 0; f[1].max = 9; f[1].kind = FK_NUM;
    if (!ui_panel(" TEMPO ", f, 2)) return;
    g_song.tempo16 = (u16)(f[0].val * 16 + (f[1].val * 16) / 10);
    play_set_tempo(&g_play, &g_song, g_song.tempo16);
    g_song.dirty = 1;
    ui_info_update();
}

static void cmd_osig(void)
{
    static Field f[2];
    f[0].label = "Numeratore"; f[0].val = g_song.sig_num; f[0].min = 1;
    f[0].max = 32; f[0].kind = FK_NUM;
    f[1].label = "Denominatore"; f[1].val = g_song.sig_den; f[1].min = 1;
    f[1].max = 32; f[1].kind = FK_NUM;
    if (!ui_panel(" METRO ", f, 2)) return;
    g_song.sig_num = (u8)f[0].val;
    g_song.sig_den = (u8)f[1].val;
    g_song.dirty = 1;
    ui_redraw();
}

static void cmd_oloop(void)
{
    static Field f[3];
    u32 tpb = ticks_per_bar();
    f[0].label = "Localizzatore SX"; f[0].val = (s32)(g_song.loop_start / tpb + 1);
    f[0].min = 1; f[0].max = 9999; f[0].kind = FK_NUM;
    f[1].label = "Localizzatore DX"; f[1].val = (s32)(g_song.loop_end / tpb + 1);
    f[1].min = 1; f[1].max = 9999; f[1].kind = FK_NUM;
    f[2].label = "Loop attivo"; f[2].val = g_song.loop_on; f[2].min = 0;
    f[2].max = 1; f[2].kind = FK_ONOFF;
    if (!ui_panel(" LOCALIZZATORI ", f, 3)) return;
    g_song.loop_start = (u32)(f[0].val - 1) * tpb;
    g_song.loop_end   = (u32)(f[1].val - 1) * tpb;
    g_song.loop_on = (u8)f[2].val;
    g_play.loopvalid = 0;
    g_song.dirty = 1;
    menu_refresh();
    ui_info_update();
}

static void cmd_olocate(void)
{
    static Field f[1];
    f[0].label = "Vai a battuta"; f[0].val = 1; f[0].min = 1; f[0].max = 9999;
    f[0].kind = FK_NUM;
    if (!ui_panel(" POSIZIONE ", f, 1)) return;
    play_lock();
    play_locate(&g_play, &g_song, (u32)(f[0].val - 1) * ticks_per_bar());
    play_unlock();
    ui_info_update();
}

static void cmd_omem(void)
{
    char b[200], t[16];
    u32 blk = pool_total(), used = pool_used();
    scpy(b, "[1][Memoria|", sizeof(b));
    scat(b, "Arena: ", sizeof(b));
    scat(b, u2s(blk * MT_BLOCK / 1024u, t, 0, ' '), sizeof(b));
    scat(b, " KB|Usati: ", sizeof(b));
    scat(b, u2s(used * MT_BLOCK / 1024u, t, 0, ' '), sizeof(b));
    scat(b, " KB|Campioni: ", sizeof(b));
    scat(b, u2s(audio_bytes_used() / 1024u, t, 0, ' '), sizeof(b));
    scat(b, " KB|Blocco libero max: ", sizeof(b));
    scat(b, u2s(pool_largest_run() * MT_BLOCK / 1024u, t, 0, ' '), sizeof(b));
    scat(b, " KB|Macchina: ", sizeof(b));
    scat(b, audio_machine_name(), sizeof(b));
    scat(b, "][ OK ]", sizeof(b));
    form_alert(1, b);
}

static void cmd_about(void)
{
    char b[220], t[16];
    scpy(b, "[1][MIDITRAK ST " MT_VERSION "|", sizeof(b));
    scat(b, "Sequencer MIDI multitraccia|con campioni, per TOS/GEM.|", sizeof(b));
    scat(b, u2s(MT_TRACKS, t, 0, ' '), sizeof(b));
    scat(b, " tracce, ", sizeof(b));
    scat(b, u2s(MT_PPQN, t, 0, ' '), sizeof(b));
    scat(b, " PPQN|", sizeof(b));
    scat(b, u2s((pool_total() * MT_BLOCK) / 1024u, t, 0, ' '), sizeof(b));
    scat(b, " KB di arena|", sizeof(b));
    scat(b, audio_machine_name(), sizeof(b));
    scat(b, "][ OK ]", sizeof(b));
    form_alert(1, b);
}

/* ------------------------------------------------------- dispatch */

static void do_cmd(int id)
{
    switch (id) {
    case MI_ABOUT:   cmd_about(); break;
    case MI_NEW:     cmd_new(); break;
    case MI_OPEN:    cmd_open(); break;
    case MI_DEMO:    cmd_demo(); break;
    case MI_SAVE:    cmd_save(0); break;
    case MI_SAVEAS:  cmd_save(1); break;
    case MI_IMPORT:  cmd_import(); break;
    case MI_EXPORT:  cmd_export(); break;
    case MI_QUIT:    if (ask_save()) g_quit = 1; break;
    case MI_CUT:     cmd_cut(0); break;
    case MI_COPY:    cmd_cut(1); break;
    case MI_PASTE:   cmd_paste(); break;
    case MI_DEL:     cmd_del(); break;
    case MI_QUANT:   cmd_quant(); break;
    case MI_TRANSP:  cmd_transp(); break;
    case MI_VELO:    cmd_velo(); break;
    case MI_LEN:     cmd_len(); break;
    case MI_EINS:    cmd_eins(); break;
    case MI_EEDIT:   cmd_eedit(); break;
    case MI_EDEL:    cmd_edel(); break;
    case MI_SELALL:  edit_select_range(&g_song.trk[ui_selected()], 0,
                                       0xFFFFFFFFu, 1); ui_redraw(); break;
    case MI_TPARAM:  cmd_tparam(); break;
    case MI_TNAME:   cmd_tname(); break;
    case MI_TMUTE:   g_song.trk[ui_selected()].flags ^= TRF_MUTE;
                     menu_refresh(); touched(); break;
    case MI_TSOLO:   g_song.trk[ui_selected()].flags ^= TRF_SOLO;
                     menu_refresh(); touched(); break;
    case MI_TCLEAR:  cmd_tclear(); break;
    case MI_VEVENTS: ui_set_view(UI_EVENTS); break;
    case MI_VTRACKS: ui_set_view(UI_ARRANGE); break;
    case MI_SLOAD:   cmd_sload(); break;
    case MI_SREC:    cmd_srec(); break;
    case MI_SSAVE:   cmd_ssave(); break;
    case MI_SUNLOAD: cmd_sunload(); break;
    case MI_SMAP:    cmd_smap(); break;
    case MI_SPORT:   cmd_sport(); break;
    case MI_OTEMPO:  cmd_otempo(); break;
    case MI_OSIG:    cmd_osig(); break;
    case MI_OLOOP:   cmd_oloop(); break;
    case MI_OLOOP + 100:
                     g_song.loop_on = (u8)!g_song.loop_on;
                     g_play.loopvalid = 0;
                     menu_refresh(); ui_info_update(); break;
    case MI_OCLICK:  g_song.click_on = (u8)!g_song.click_on;
                     menu_refresh(); ui_info_update(); break;
    case MI_OLOCATE: cmd_olocate(); break;
    case MI_OMEM:    cmd_omem(); break;
    default: break;
    }
}

static void transport(int what)
{
    switch (what) {
    case 0:                                    /* play / stop */
        if (g_play.state == PS_STOP) play_start(&g_play, &g_song, 0);
        else play_stop(&g_play, &g_song);
        break;
    case 1:                                    /* registra */
        if (g_play.state == PS_REC) play_stop(&g_play, &g_song);
        else {
            g_song.rec_track = (u8)ui_selected();
            play_start(&g_play, &g_song, 1);
        }
        break;
    case 2:                                    /* torna al localizzatore SX */
        play_stop(&g_play, &g_song);
        play_lock();
        play_locate(&g_play, &g_song, g_song.loop_start);
        play_unlock();
        break;
    default: break;
    }
    ui_info_update();
}

static void on_key(short key)
{
    int sc = (key >> 8) & 0xFF;
    int as = key & 0xFF;

    switch (as) {
    case ' ':  transport(0); return;
    case 13: case 10: transport(2); return;
    case 'r': case 'R': transport(1); return;
    case 9:    ui_set_view(ui_get_view() == UI_ARRANGE ? UI_EVENTS : UI_ARRANGE);
               return;
    case 'e': case 'E': do_cmd(MI_EEDIT); return;
    case 'i': case 'I': do_cmd(MI_EINS); return;
    case 8:   do_cmd(MI_EDEL); return;
    case 'm': case 'M': do_cmd(MI_TMUTE); return;
    case 's': case 'S': do_cmd(MI_TSOLO); return;
    case 'l': case 'L': do_cmd(MI_OLOOP + 100); return;
    case 'c': case 'C': do_cmd(MI_OCLICK); return;
    case 'd': case 'D': do_cmd(MI_DEMO); return;
    case '+':  g_song.tempo16 = (u16)(g_song.tempo16 + 16);
               play_set_tempo(&g_play, &g_song, g_song.tempo16);
               ui_info_update(); return;
    case '-':  if (g_song.tempo16 > 20 * 16) g_song.tempo16 = (u16)(g_song.tempo16 - 16);
               play_set_tempo(&g_play, &g_song, g_song.tempo16);
               ui_info_update(); return;
    default: break;
    }
    switch (sc) {
    case 0x48: ui_select(ui_selected() - 1); break;          /* su      */
    case 0x50: ui_select(ui_selected() + 1); break;          /* giu'    */
    case 0x4B:                                               /* sinistra */
        if (ui_get_view() == UI_EVENTS) ui_cursor_move(-1);
        else {
            u32 tpb = ticks_per_bar();
            u32 t = (g_play.tick > tpb) ? g_play.tick - tpb : 0;
            play_lock(); play_locate(&g_play, &g_song, (t / tpb) * tpb); play_unlock();
            ui_info_update();
        }
        break;
    case 0x4D:                                               /* destra  */
        if (ui_get_view() == UI_EVENTS) ui_cursor_move(1);
        else {
            u32 tpb = ticks_per_bar();
            play_lock();
            play_locate(&g_play, &g_song, (g_play.tick / tpb + 1) * tpb);
            play_unlock();
            ui_info_update();
        }
        break;
    case 0x3B: do_cmd(MI_VTRACKS); break;                    /* F1 */
    case 0x3C: do_cmd(MI_VEVENTS); break;                    /* F2 */
    case 0x3D: do_cmd(MI_QUANT); break;                      /* F3 */
    case 0x3E: do_cmd(MI_TRANSP); break;                     /* F4 */
    case 0x3F: do_cmd(MI_TPARAM); break;                     /* F5 */
    case 0x40: do_cmd(MI_OTEMPO); break;                     /* F6 */
    case 0x41: do_cmd(MI_OLOOP); break;                      /* F7 */
    case 0x42: do_cmd(MI_SLOAD); break;                      /* F8 */
    case 0x43: do_cmd(MI_SREC); break;                       /* F9 */
    case 0x44: do_cmd(MI_OMEM); break;                       /* F10 */
    case 0x52: do_cmd(MI_EINS); break;                       /* INSERT */
    case 0x53: do_cmd(MI_EDEL); break;                       /* DELETE */
    default: break;
    }
}

/* ------------------------------------------------------------- main */

static int mem_setup(void)
{
    long big = Malloc(-1L);
    if (big < (long)MT_ARENA_MIN) return 0;
    big -= 16384L;                    /* margine per AES, VDI e GEMDOS */
    if (big > (long)MT_ARENA_MAX) big = (long)MT_ARENA_MAX;
    if (big < (long)MT_ARENA_MIN) return 0;
    g_arena = (void *)Malloc(big);
    if (!g_arena) return 0;
    g_arena_sz = (u32)big;
    return pool_init(g_arena, g_arena_sz);
}

int main(void)
{
    short msg[8], mx, my, mb, ks, key, nc, ev;

    song_init(&g_song);

    if (!ui_init(&g_song, &g_play)) { DBG("main: ui_init FALLITO"); return 1; }
    DBG("main: ui_init ok");
    {   /* dimensioni vere di schermo e carattere, lette dal VDI */
        short sw, sh, cw, ch;
        ui_screen(&sw, &sh, &cw, &ch);
        g_sw = sw; g_sh = sh; g_cw = cw; g_ch = ch;
    }
    if (g_sw < 640) {
        form_alert(1, "[1][Serve una risoluzione|larga almeno 640 punti|"
                      "(media o alta).][ OK ]");
    }

    DBGN("main: schermo", g_sw);
    DBGN("main: carattere", g_cw);
    if (!mem_setup()) {
        form_alert(1, "[3][Memoria insufficiente.|"
                      "MIDITRAK ST ha bisogno di|almeno 48 KB liberi.][ OK ]");
        ui_exit();
        return 1;
    }

    DBGN("main: arena blocchi", pool_total());
    DBG("main: midi_init...");
    midi_init();
    DBGN("main: giri/mezzo secondo senza interrupt", dbg_bench());
    DBG("main: audio_init...");
    audio_init(0);

    DBG("main: arec_init...");
    arec_init();
    DBG("main: play_init...");
    play_init(&g_play, &g_song, PLAY_HZ);
    DBG("main: init periferiche fatta");

    menu_build(g_cw, g_ch, g_sw, g_sh);
    DBGN("main: oggetti menu", menu_objs());
    DBGN("main: byte etichette", menu_strused());
    DBGN("main: byte disponibili", menu_strmax());
    menu_bar(menu_tree(), 1);
    DBG("main: menu_bar fatto");
    menu_refresh();
    DBG("main: menu pronto");

    if (!ui_open()) {
        DBG("main: ui_open FALLITO");
        menu_bar(menu_tree(), 0);
        ui_exit();
        return 1;
    }

    DBG("main: finestra aperta");
    clock_start(&g_play, &g_song, PLAY_HZ);
    DBG("main: clock avviato, entro nel ciclo eventi");
#ifdef MTDEBUG
    /* Quanto costa davvero l'interrupt dei campioni: si misura ora, a clock
     * acceso, perche' e' il clock del sequencer che riaccende il Timer B. */
    {
        extern void audio_cost_probe(int on);
        DBGN("costo: frequenza campioni", audio_rate());
        DBGN("costo: frequenza sequencer", clock_real_hz());
        DBGN("costo: giri/mezzo sec a riposo", dbg_bench());
        audio_cost_probe(1);
        DBGN("costo: giri/mezzo sec mentre suona", dbg_bench());
        audio_cost_probe(0);
    }
#endif

    while (!g_quit) {
        /* Il cronometro si chiede SOLO quando c'e' qualcosa che si muove.
         *
         * Chiederlo sempre, a 100 ms, costa due difetti che si vedono subito
         * e non si spiegano guardando il codice del disegno:
         *
         * 1. il puntatore lampeggia fra freccia e clessidra dieci volte al
         *    secondo. Non e' il programma a disegnarlo: e' l'AES, che mostra
         *    l'ape affaccendata mentre l'applicazione GIRA e la freccia
         *    mentre aspetta dentro evnt_multi(). Svegliarsi dieci volte al
         *    secondo per non fare niente vuol dire dieci lampeggi al secondo.
         *
         * 2. i menu a tendina non si aprono. In TOS il menu lo gestisce
         *    l'AES DENTRO la nostra evnt_multi(): finche' tieni premuto, il
         *    tendone sta giu'. Ma se scade il cronometro, evnt_multi() torna
         *    con MU_TIMER, il tendone sparisce e il programma riparte da
         *    capo. Con 100 ms non si fa in tempo a scegliere una voce.
         *
         * A sequencer fermo non c'e' niente da aggiornare: niente cronometro,
         * niente MU_TIMER, e l'AES resta padrona dello schermo. Mentre suona
         * o registra il cronometro serve (la posizione va mostrata e la coda
         * di registrazione va svuotata) e torna com'era: li' il puntatore
         * lampeggia, ma la macchina sta davvero lavorando. */
        short mask = MU_MESAG | MU_KEYBD | MU_BUTTON;
        unsigned long attesa = 0UL;

        if (g_play.state != PS_STOP) { mask |= MU_TIMER; attesa = 100UL; }

        ev = (short)evnt_multi(mask,
                               2, 1, 1,
                               0, 0, 0, 0, 0,
                               0, 0, 0, 0, 0,
                               msg, attesa,
                               &mx, &my, &mb, &ks, &key, &nc);

        if (ev & MU_TIMER) {
            rec_drain(&g_play, &g_song);
            if (g_play.state == PS_REC && g_play.rec_notes) {
                g_play.rec_notes = 0;
                ui_redraw();
            }
        }
        if (ev & MU_KEYBD) on_key(key);
        if (ev & MU_BUTTON) ui_click(mx, my, nc);
        if (ev & MU_MESAG) {
            switch (msg[0]) {
            case MN_SELECTED:
                menu_tnormal(menu_tree(), msg[3], 1);
                do_cmd(menu_cmd(msg[4]));
                break;
            case WM_REDRAW:  ui_redraw_msg(msg); break;
            case WM_TOPPED:  wind_set(ui_wh(), WF_TOP, 0, 0, 0, 0); break;
            case WM_CLOSED:  if (ask_save()) g_quit = 1; break;
            case WM_FULLED:  ui_redraw(); break;
            case WM_ARROWED: ui_arrow(msg[4]); break;
            case WM_VSLID:   ui_vslid(msg[4]); break;
            case WM_SIZED:   ui_resized(msg); break;
            case WM_MOVED:   ui_moved(msg); break;
            default: break;
            }
        }

        /* Dopo ogni evento, non a tempo: ui_info_update() confronta il testo
         * e tocca l'AES solo se e' cambiato davvero, quindi qui costa un
         * giro di while e basta. */
        ui_info_update();
    }

    /* Smontaggio. Le note si spengono PRIMA di fermare il clock, e si
     * aspetta che la coda si svuoti: e' il Timer A che travasa la coda
     * MIDI nell'ACIA, e fermandolo prima lo "spegni tutto" resta in coda e
     * lo strumento continua a suonare dopo che il programma e' uscito.
     * Lo ha trovato il banco di prova sulla macchina (tools/mtest.c):
     * i 96 byte dell'ultimo midi_panic() non arrivavano mai sul filo. */
    play_stop(&g_play, &g_song);
    {
        int giri = 0;
        while (midi_tx_pending() && giri++ < 10) evnt_timer(50UL);
    }
    clock_stop();
    audio_exit();
    arec_free();
    ui_close();
    menu_bar(menu_tree(), 0);
    ui_exit();
    if (g_arena) Mfree(g_arena);
    return 0;
}
