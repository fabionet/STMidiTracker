/*  menu.h - albero di menu AES costruito in memoria, senza file .RSC.
 *
 *  L'albero di un menu GEM ha una forma fissa:
 *      0 = radice (G_IBOX)
 *      1 = barra dei titoli (G_BOX), figli = i G_TITLE
 *      2 = contenitore dei tendoni (G_IBOX), figli = un G_BOX per tendone
 *          e, dentro ciascuno, un G_STRING per voce
 *  I fratelli si concatenano con ob_next e l'ULTIMO figlio punta al padre.
 *  Le coordinate sono in pixel, come un .RSC gia' passato da rsrc_obfix().
 *  La struttura e' verificabile: lo fa t_menu() nel banco di prova.
 */
#ifndef MENU_H
#define MENU_H
#include "mt.h"
#ifdef GEMSHIM
# include "gemshim.h"
#else
# include <gem.h>
#endif

#define MI_ABOUT    10
#define MI_NEW      20
#define MI_OPEN     21
#define MI_SAVE     22
#define MI_SAVEAS   23
#define MI_IMPORT   24
#define MI_EXPORT   25
#define MI_QUIT     26
#define MI_DEMO     27
#define MI_CUT      30
#define MI_COPY     31
#define MI_PASTE    32
#define MI_DEL      33
#define MI_QUANT    34
#define MI_TRANSP   35
#define MI_VELO     36
#define MI_LEN      37
#define MI_SELALL   38
#define MI_EINS     39
#define MI_EEDIT    47
#define MI_EDEL     48
#define MI_TPARAM   40
#define MI_TMUTE    41
#define MI_TSOLO    42
#define MI_TCLEAR   43
#define MI_TNAME    44
#define MI_VEVENTS  45
#define MI_VTRACKS  46
#define MI_SLOAD    50
#define MI_SREC     51
#define MI_SSAVE    52
#define MI_SUNLOAD  53
#define MI_SMAP     54
#define MI_SPORT    55
#define MI_OTEMPO   60
#define MI_OSIG     61
#define MI_OLOOP    62
#define MI_OCLICK   63
#define MI_OLOCATE  64
#define MI_OMEM     65


OBJECT *menu_build(int cw, int ch, int sw, int sh);
OBJECT *menu_tree(void);
short   menu_cmd(int obj);
int     menu_objs(void);
int     menu_strused(void);     /* byte usati dal serbatoio delle etichette */
int     menu_strmax(void);      /* e quanti ce ne sono in tutto */
int     menu_titles(void);
short   menu_item_mute(void);
short   menu_item_solo(void);
short   menu_item_loop(void);
short   menu_item_click(void);
#endif
