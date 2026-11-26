#include "menu.h"
#include "str.h"

/* -------------------------------------------- costruzione del menu */

#define MAXOBJ  110
#define STRPOOL 1600

static OBJECT g_tree[MAXOBJ];
static short  g_cmd[MAXOBJ];
static char   g_strp[STRPOOL];
static int    g_strn;
static int    g_nobj;
static short  g_mi_mute, g_mi_solo, g_mi_loop, g_mi_click;

typedef struct { const char *label; short id; } MEnt;

static const MEnt m_desk[] = {
    { "MIDITRAK ST " MT_VERSION, MI_ABOUT }, { "-", 0 },
    { "", 0 }, { "", 0 }, { "", 0 }, { "", 0 }, { "", 0 }, { "", 0 },
    { 0, 0 }
};
static const MEnt m_file[] = {
    { "Nuovo", MI_NEW }, { "Apri...", MI_OPEN },
    { "Brano dimostrativo", MI_DEMO },
    { "Salva", MI_SAVE }, { "Salva come...", MI_SAVEAS }, { "-", 0 },
    { "Importa MIDI...", MI_IMPORT }, { "Esporta MIDI...", MI_EXPORT },
    { "-", 0 }, { "Esci", MI_QUIT }, { 0, 0 }
};
static const MEnt m_edit[] = {
    { "Taglia", MI_CUT }, { "Copia", MI_COPY }, { "Incolla", MI_PASTE },
    { "Cancella", MI_DEL }, { "-", 0 },
    { "Quantizza...", MI_QUANT }, { "Trasponi...", MI_TRANSP },
    { "Velocity...", MI_VELO }, { "Durata note...", MI_LEN }, { "-", 0 },
    { "Seleziona tutto", MI_SELALL }, { "-", 0 },
    { "Inserisci evento...", MI_EINS },
    { "Modifica evento...", MI_EEDIT },
    { "Togli evento", MI_EDEL }, { 0, 0 }
};
static const MEnt m_trk[] = {
    { "Parametri...", MI_TPARAM }, { "Nome...", MI_TNAME },
    { "Mute", MI_TMUTE }, { "Solo", MI_TSOLO },
    { "Svuota traccia", MI_TCLEAR }, { "-", 0 },
    { "Vista eventi", MI_VEVENTS }, { "Vista tracce", MI_VTRACKS }, { 0, 0 }
};
static const MEnt m_smp[] = {
    { "Carica WAV...", MI_SLOAD }, { "Registra...", MI_SREC },
    { "Salva WAV...", MI_SSAVE }, { "Scarica slot...", MI_SUNLOAD },
    { "-", 0 }, { "Mappa note...", MI_SMAP },
    { "Porta campionatore...", MI_SPORT }, { 0, 0 }
};
static const MEnt m_opt[] = {
    { "Tempo...", MI_OTEMPO }, { "Metro...", MI_OSIG },
    { "Localizzatori...", MI_OLOOP }, { "-", 0 },
    { "Loop", 0 }, { "Metronomo", MI_OCLICK }, { "-", 0 },
    { "Vai a battuta...", MI_OLOCATE }, { "Memoria", MI_OMEM }, { 0, 0 }
};

static const char *const m_titles[] = { " Desk ", " File ", " Modifica ",
                                        " Traccia ", " Campioni ",
                                        " Opzioni ", 0 };
static const MEnt *const m_menus[] = { m_desk, m_file, m_edit, m_trk,
                                       m_smp, m_opt };

static char *str_add(const char *s, int width, int pad2)
{
    char *d = g_strp + g_strn;
    int i = 0, n;
    /* se il serbatoio e' pieno si restituisce una stringa vuota: meglio una
     * voce senza testo che scrivere oltre la fine di un vettore statico */
    if (g_strn + width + 4 > STRPOOL) { g_strp[STRPOOL - 1] = 0;
                                        return g_strp + STRPOOL - 1; }
    if (pad2) { d[i++] = ' '; d[i++] = ' '; }
    if (s[0] == '-' && s[1] == 0) {
        while (i < width) d[i++] = '-';
    } else {
        for (n = 0; s[n] && i < width; n++) d[i++] = s[n];
        while (i < width) d[i++] = ' ';
    }
    d[i++] = 0;
    g_strn += i;
    return d;
}

static void mk(int i, int type, int flags, int state, char *spec,
               int x, int y, int w, int h)
{
    g_tree[i].ob_next = -1;
    g_tree[i].ob_head = -1;
    g_tree[i].ob_tail = -1;
    g_tree[i].ob_type = (unsigned short)type;
    g_tree[i].ob_flags = (unsigned short)flags;
    g_tree[i].ob_state = (unsigned short)state;
    g_tree[i].ob_spec.index = (long)spec;
    g_tree[i].ob_x = (short)x;
    g_tree[i].ob_y = (short)y;
    g_tree[i].ob_width = (short)w;
    g_tree[i].ob_height = (short)h;
}

static void addchild(int p, int c)
{
    g_tree[c].ob_next = (short)p;
    if (g_tree[p].ob_head < 0) g_tree[p].ob_head = (short)c;
    else g_tree[g_tree[p].ob_tail].ob_next = (short)c;
    g_tree[p].ob_tail = (short)c;
}

/* Albero di menu AES costruito a mano:
 *   0 = radice, 1 = barra dei titoli, 2 = contenitore dei tendoni,
 *   3.. = titoli, poi un G_BOX per tendone con i suoi G_STRING.
 * Coordinate in pixel (equivalenti a un .RSC gia' passato da rsrc_obfix). */
OBJECT *menu_build(int cw, int ch, int sw, int sh)
{
    int nmenu = 0, i, j, tx = 0;
    int titles[8];

    while (m_titles[nmenu]) nmenu++;
    g_strn = 0;
    g_nobj = 3;

    mk(0, G_IBOX, OF_NONE, 0, 0, 0, 0, sw, sh);
    mk(1, G_BOX, OF_NONE, 0, (char *)0x00011100L, 0, 0, sw, ch);
    /* L'oggetto 2 non e' un semplice contenitore: l'AES usa il SUO rettangolo
     * per decidere quando il mouse e' "entrato nel menu". Se lo si fa grande
     * quanto lo schermo, l'AES crede che il puntatore sia sempre sulla barra,
     * entra in modo "tendina", si prende lo schermo e non lo rende piu':
     * il programma si blocca alla prima chiamata AES successiva.
     * Deve quindi avere lo stesso rettangolo della barra; i tendoni, che sono
     * suoi figli, scendono sotto con ob_y = ch. */
    mk(2, G_IBOX, OF_NONE, 0, 0, 0, 0, sw, ch);
    (void)sh;
    addchild(0, 1);
    addchild(0, 2);

    for (i = 0; i < nmenu; i++) {
        int w = slen(m_titles[i]) * cw;
        titles[i] = g_nobj;
        mk(g_nobj, G_TITLE, OF_NONE, 0, str_add(m_titles[i], slen(m_titles[i]), 0),
           tx, 0, w, ch);
        addchild(1, g_nobj);
        g_nobj++;
        tx += w;
    }

    for (i = 0; i < nmenu; i++) {
        const MEnt *m = m_menus[i];
        int n = 0, maxw = 0, box, bw;
        while (m[n].label) {
            int l = slen(m[n].label);
            if (l > maxw) maxw = l;
            n++;
        }
        maxw += 4;                      /* 2 per il segno di spunta, 2 a destra */
        bw = maxw * cw;
        box = g_nobj;
        mk(g_nobj, G_BOX, OF_NONE, 0, (char *)0x00011100L,
           g_tree[titles[i]].ob_x, ch, bw, n * ch);
        addchild(2, g_nobj);
        g_nobj++;
        for (j = 0; j < n; j++) {
            int st = m[j].id ? 0 : OS_DISABLED;
            if (!m[j].label[0]) st = OS_DISABLED;
            mk(g_nobj, G_STRING, OF_NONE, st,
               str_add(m[j].label, maxw - 2, 1), 0, j * ch, bw, ch);
            g_cmd[g_nobj] = m[j].id;
            /* voci che hanno bisogno del segno di spunta */
            if (m[j].id == MI_TMUTE)  g_mi_mute = (short)g_nobj;
            if (m[j].id == MI_TSOLO)  g_mi_solo = (short)g_nobj;
            if (m[j].id == MI_OCLICK) g_mi_click = (short)g_nobj;
            if (m_menus[i] == m_opt && j == 4) {
                g_mi_loop = (short)g_nobj;
                g_tree[g_nobj].ob_state = 0;
                g_cmd[g_nobj] = MI_OLOOP + 100;   /* voce Loop (interruttore) */
            }
            addchild(box, g_nobj);
            g_nobj++;
        }
    }
    g_tree[g_nobj - 1].ob_flags |= OF_LASTOB;
    return g_tree;
}

OBJECT *menu_tree(void)        { return g_tree; }
int     menu_objs(void)        { return g_nobj; }
int     menu_strused(void)     { return g_strn; }
int     menu_strmax(void)      { return STRPOOL; }
short   menu_cmd(int obj)      { return (obj >= 0 && obj < MAXOBJ) ? g_cmd[obj] : 0; }
short   menu_item_mute(void)   { return g_mi_mute; }
short   menu_item_solo(void)   { return g_mi_solo; }
short   menu_item_loop(void)   { return g_mi_loop; }
short   menu_item_click(void)  { return g_mi_click; }

int menu_titles(void)
{
    int n = 0;
    while (m_titles[n]) n++;
    return n;
}

