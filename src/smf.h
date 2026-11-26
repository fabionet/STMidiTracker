/*  smf.h - import/export Standard MIDI File (formato 0 e 1). */
#ifndef SMF_H
#define SMF_H
#include "mt.h"

#define SMF_OK        0
#define SMF_ENOFILE  -1
#define SMF_EHEADER  -2
#define SMF_EFORMAT  -3
#define SMF_EMEM     -4
#define SMF_EWRITE   -5

int smf_load(const char *path, Song *s);
int smf_save(const char *path, Song *s);
const char *smf_error(int code);
#endif
