/*  sfile.h - formato nativo .MTS (lettura e scrittura). */
#ifndef SFILE_H
#define SFILE_H
#include "mt.h"

#define SF_OK        0
#define SF_ENOFILE  -1
#define SF_EMAGIC   -2
#define SF_EVERSION -3
#define SF_EMEM     -4
#define SF_EWRITE   -5

int sf_save(const char *path, Song *s);
int sf_load(const char *path, Song *s);
const char *sf_error(int code);
const char *sf_slot_name(int slot);   /* nome campione letto dall'ultimo load */
#endif
