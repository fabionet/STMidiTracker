/*  host/gemshim.h - dichiarazioni AES/VDI/GEMDOS equivalenti a quelle di
 *  gemlib, cosi' il codice dell'interfaccia si puo' COMPILARE anche qui.
 *  Non disegna niente: serve a far trovare al compilatore gli errori che
 *  altrimenti si scoprirebbero solo sull'Atari.
 */
#ifndef GEMSHIM_H
#define GEMSHIM_H

typedef union { long index; char *free_string; void *tedinfo; } _OBSPEC;
typedef struct object {
    short ob_next, ob_head, ob_tail;
    unsigned short ob_type, ob_flags, ob_state;
    _OBSPEC ob_spec;
    short ob_x, ob_y, ob_width, ob_height;
} OBJECT;

/* tipi di oggetto */
#define G_BOX      20
#define G_IBOX     25
#define G_BOXTEXT  22
#define G_STRING   28
#define G_TITLE    32
/* flag e stati */
/* nomi e valori presi da mt_gem.h di gemlib 0.44: sono quelli veri */
#define OF_NONE        0x0000
#define OF_SELECTABLE  0x0001
#define OF_LASTOB      0x0020
#define OS_NORMAL      0x0000
#define OS_SELECTED    0x0001
#define OS_CROSSED     0x0002
#define OS_CHECKED     0x0004
#define OS_DISABLED    0x0008
/* finestre */
#define NAME    0x0001
#define CLOSER  0x0002
#define FULLER  0x0004
#define MOVER   0x0008
#define INFO    0x0010
#define SIZER   0x0020
#define UPARROW 0x0040
#define DNARROW 0x0080
#define VSLIDE  0x0100
#define WF_KIND        1
#define WF_NAME        2
#define WF_INFO        3
#define WF_WORKXYWH    4
#define WF_CURRXYWH    5
#define WF_PREVXYWH    6
#define WF_FULLXYWH    7
#define WF_VSLIDE      9
#define WF_TOP        10
#define WF_FIRSTXYWH  11
#define WF_NEXTXYWH   12
#define WF_VSLSIZE    16
/* eventi */
#define MU_KEYBD   0x0001
#define MU_BUTTON  0x0002
#define MU_M1      0x0004
#define MU_M2      0x0008
#define MU_MESAG   0x0010
#define MU_TIMER   0x0020
#define MN_SELECTED  10
#define WM_REDRAW    20
#define WM_TOPPED    21
#define WM_CLOSED    22
#define WM_FULLED    23
#define WM_ARROWED   24
#define WM_VSLID     25
#define WM_SIZED     27
#define WM_MOVED     28
#define AC_OPEN      30
#define AC_CLOSE     31
#define WA_UPPAGE 0
#define WA_DNPAGE 1
#define WA_UPLINE 2
#define WA_DNLINE 3
#define BEG_UPDATE 1
#define END_UPDATE 0
#define BEG_MCTRL  2
#define END_MCTRL  3
#define M_OFF 256
#define M_ON  257
#define FMD_START  0
#define FMD_GROW   1
#define FMD_SHRINK 2
#define FMD_FINISH 3
/* VDI */
#define MD_REPLACE 1
#define MD_TRANS   2
#define MD_XOR     3
#define FIS_HOLLOW  0
#define FIS_SOLID   1
#define FIS_PATTERN 2
#define TA_LEFT 0
#define TA_TOP  5
#define TA_BASE 0

extern short _GemParBlk_global[16];
#define gl_apid (_GemParBlk_global[0])

int appl_init(void);
int appl_exit(void);
int graf_handle(short *wc, short *hc, short *wb, short *hb);
int graf_mouse(short mode, void *mfptr);
int menu_bar(OBJECT *tree, short show);
int menu_icheck(OBJECT *tree, short item, short check);
int menu_ienable(OBJECT *tree, short item, short enable);
int menu_tnormal(OBJECT *tree, short title, short normal);
int wind_create(short kind, short x, short y, short w, short h);
int wind_open(short h, short x, short y, short w, short hh);
int wind_close(short h);
int wind_delete(short h);
int wind_set(short h, short field, short a, short b, short c, short d);
int wind_get(short h, short field, short *a, short *b, short *c, short *d);
int wind_update(short mode);
int wind_calc(short type, short kind, short ix, short iy, short iw, short ih,
              short *ox, short *oy, short *ow, short *oh);
int form_alert(short def, const char *str);
int form_dial(short flag, short sx, short sy, short sw, short sh,
              short bx, short by, short bw, short bh);
int fsel_input(char *path, char *name, short *button);
/* firma di gemlib: l'intervallo del timer e' UN solo unsigned long,
   non la coppia lo/hi del binding classico */
int evnt_multi(short flags, short clicks, short mask, short state,
    short m1f, short m1x, short m1y, short m1w, short m1h,
    short m2f, short m2x, short m2y, short m2w, short m2h,
    short *msg, unsigned long interval,
    short *mx, short *my, short *mb, short *ks, short *key, short *nclicks);
int evnt_timer(unsigned long interval);

int v_opnvwk(short *in, short *handle, short *out);
int v_clsvwk(short handle);
int vst_height(short h, short pts, short *cw, short *ch, short *bw, short *bh);
int vst_alignment(short h, short hin, short vin, short *hout, short *vout);
int vst_color(short h, short c);
int vst_effects(short h, short e);
int vswr_mode(short h, short mode);
int vsf_color(short h, short c);
int vsf_interior(short h, short s);
int vsf_perimeter(short h, short v);
int vsl_color(short h, short c);
int vsl_type(short h, short t);
int vsl_width(short h, short w);
int vr_recfl(short h, short *pxy);
int v_gtext(short h, short x, short y, const char *s);
int v_pline(short h, short n, short *pxy);
int vs_clip(short h, short flag, short *pxy);
int v_bar(short h, short *pxy);

/* GEMDOS/XBIOS usati fuori dall'interfaccia */
long Malloc(long n);
long Mfree(void *p);
long Supexec(long (*f)(void));
long Super(void *p);
long Iorec(short dev);
void Pterm0(void);
#endif
