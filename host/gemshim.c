/* Implementazioni vuote: servono solo a far linkare la verifica. */
#include "gemshim.h"
short _GemParBlk_global[16];
int appl_init(void) { return 0; }
int appl_exit(void) { return 1; }
int graf_handle(short *wc, short *hc, short *wb, short *hb)
{ *wc = 8; *hc = 16; *wb = 8; *hb = 16; return 1; }
int graf_mouse(short m, void *p) { (void)m; (void)p; return 1; }
int menu_bar(OBJECT *t, short s) { (void)t; (void)s; return 1; }
int menu_icheck(OBJECT *t, short i, short c) { (void)t; (void)i; (void)c; return 1; }
int menu_ienable(OBJECT *t, short i, short c) { (void)t; (void)i; (void)c; return 1; }
int menu_tnormal(OBJECT *t, short i, short c) { (void)t; (void)i; (void)c; return 1; }
int wind_create(short k, short x, short y, short w, short h)
{ (void)k; (void)x; (void)y; (void)w; (void)h; return 1; }
int wind_open(short h, short x, short y, short w, short hh)
{ (void)h; (void)x; (void)y; (void)w; (void)hh; return 1; }
int wind_close(short h) { (void)h; return 1; }
int wind_delete(short h) { (void)h; return 1; }
int wind_set(short h, short f, short a, short b, short c, short d)
{ (void)h; (void)f; (void)a; (void)b; (void)c; (void)d; return 1; }
int wind_get(short h, short f, short *a, short *b, short *c, short *d)
{
    (void)h;
    if (f == WF_NEXTXYWH) { *a = *b = *c = *d = 0; return 1; }  /* fine lista */
    *a = 0; *b = 20; *c = 640; *d = 376;
    return 1;
}
int wind_update(short m) { (void)m; return 1; }
int wind_calc(short t, short k, short ix, short iy, short iw, short ih,
              short *ox, short *oy, short *ow, short *oh)
{ (void)t; (void)k; *ox = ix; *oy = iy; *ow = iw; *oh = ih; return 1; }
int form_alert(short d, const char *s) { (void)d; (void)s; return 1; }
int form_dial(short f, short a, short b, short c, short d,
              short e, short g, short i, short j)
{ (void)f; (void)a; (void)b; (void)c; (void)d; (void)e; (void)g; (void)i;
  (void)j; return 1; }
int fsel_input(char *p, char *n, short *b) { (void)p; (void)n; *b = 0; return 1; }
static int g_evn;
int evnt_multi(short fl, short cl, short ma, short st,
    short a1, short b1, short c1, short d1, short e1,
    short a2, short b2, short c2, short d2, short e2,
    short *msg, unsigned long iv,
    short *mx, short *my, short *mb, short *ks, short *key, short *nc)
{ (void)fl; (void)cl; (void)ma; (void)st; (void)a1; (void)b1; (void)c1;
  (void)d1; (void)e1; (void)a2; (void)b2; (void)c2; (void)d2; (void)e2;
  (void)iv; msg[0] = 0; *mx = *my = *mb = *ks = *key = 0; *nc = 1;
  /* prova a vuoto: qualche giro di timer, poi chiudi la finestra */
  if (++g_evn > 4) { msg[0] = WM_CLOSED; return MU_MESAG; }
  return MU_TIMER; }
int evnt_timer(unsigned long iv) { (void)iv; return 1; }
int v_opnvwk(short *in, short *h, short *out)
{ (void)in; *h = 1; out[0] = 639; out[1] = 399; return 1; }
int v_clsvwk(short h) { (void)h; return 1; }
int vst_height(short h, short p, short *a, short *b, short *c, short *d)
{ (void)h; (void)p; *a = 8; *b = 8; *c = 8; *d = 16; return 1; }
int vst_alignment(short h, short a, short b, short *c, short *d)
{ (void)h; (void)a; (void)b; *c = 0; *d = 0; return 1; }
int vst_color(short h, short c) { (void)h; (void)c; return 1; }
int vst_effects(short h, short e) { (void)h; (void)e; return 1; }
int vswr_mode(short h, short m) { (void)h; (void)m; return 1; }
int vsf_color(short h, short c) { (void)h; (void)c; return 1; }
int vsf_interior(short h, short s) { (void)h; (void)s; return 1; }
int vsf_perimeter(short h, short v) { (void)h; (void)v; return 1; }
int vsl_color(short h, short c) { (void)h; (void)c; return 1; }
int vsl_type(short h, short t) { (void)h; (void)t; return 1; }
int vsl_width(short h, short w) { (void)h; (void)w; return 1; }
int vr_recfl(short h, short *p) { (void)h; (void)p; return 1; }
int v_gtext(short h, short x, short y, const char *s)
{ (void)h; (void)x; (void)y; (void)s; return 1; }
int v_pline(short h, short n, short *p) { (void)h; (void)n; (void)p; return 1; }
int vs_clip(short h, short f, short *p) { (void)h; (void)f; (void)p; return 1; }
int v_bar(short h, short *p) { (void)h; (void)p; return 1; }
static char g_heap[400 * 1024];
long Malloc(long n)
{
    if (n < 0) return (long)sizeof(g_heap);     /* blocco libero piu' grande */
    if (n > (long)sizeof(g_heap)) return 0;
    return (long)(void *)g_heap;
}
long Mfree(void *p) { (void)p; return 0; }
long Supexec(long (*f)(void)) { return f ? 0 : 0; }
long Super(void *p) { (void)p; return 0; }
long Iorec(short d) { (void)d; return 0; }
void Pterm0(void) { }
