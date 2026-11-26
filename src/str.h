/*  str.h - formattazione minima, senza stdio.
 *  printf() su TOS trascina dentro il binario decine di KB di libreria e
 *  non serve a niente: qui bastano sei funzioni da poche righe.
 */
#ifndef STR_H
#define STR_H
#include "mt.h"

char *u2s(u32 v, char *buf, int width, char pad);  /* allineato a destra  */
char *i2s(s32 v, char *buf);                       /* con segno           */
char *notename(u8 note, char *buf);                /* 60 -> "C 3"         */
char *fmtpos(u32 bar, u16 beat, u16 tick, char *buf);   /* "001.1.00"     */
char *fmtbpm(u16 tempo16, char *buf);              /* 1926 -> "120.4"     */
int   s2u(const char *s, u32 *out);                /* 0 se non numerico   */
char *scpy(char *d, const char *s, int max);
char *scat(char *d, const char *s, int max);
int   slen(const char *s);
const char *kindname(u8 kind);
#endif
