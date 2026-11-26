/*  gemui.h - interfaccia GEM: una finestra, due viste, pannelli di
 *  parametri disegnati a mano.
 *
 *  Nessun file .RSC: il menu viene costruito in memoria e i dialoghi sono
 *  pannelli VDI. Motivo: un .RSC va caricato, allocato e tenuto in RAM
 *  (10-20 KB fra albero, stringhe e TEDINFO) e obbliga a distribuire due
 *  file invece di uno. Qui il programma e' UN file .PRG autosufficiente.
 */
#ifndef GEMUI_H
#define GEMUI_H
#include "mt.h"
#include "play.h"

#define UI_ARRANGE 0
#define UI_EVENTS  1

#define FK_NUM   0
#define FK_ONOFF 1
#define FK_NOTE  2
#define FK_TEXT  3

typedef struct {
    const char *label;
    s32   val, min, max;
    u8    kind;
    char *text;          /* solo per FK_TEXT */
    int   textmax;
} Field;

int   ui_init(Song *s, Player *p);
void  ui_exit(void);
int   ui_open(void);
void  ui_close(void);
short ui_wh(void);
void  ui_screen(short *w, short *h, short *cw, short *ch);
void  ui_set_view(int v);
int   ui_get_view(void);
void  ui_select(int track);
int   ui_selected(void);
u32   ui_sel_tick(void);
void  ui_redraw(void);
void  ui_redraw_msg(short *msg);
void  ui_info_update(void);
void  ui_status(const char *s);   /* testo libero nella riga informazioni */
void  ui_arrow(int kind);
void  ui_vslid(int pos);
void  ui_click(short mx, short my, short nclicks);
void  ui_resized(short *msg);
void  ui_moved(short *msg);
int   ui_panel(const char *title, Field *f, int nf);
void  ui_alert(const char *msg);
int   ui_confirm(const char *msg);
int   ui_fsel(const char *title, const char *ext, char *out, int maxlen);
void  ui_busy(int on);
void  ui_cursor_move(int dir);
#endif
