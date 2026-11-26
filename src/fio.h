/*  fio.h - accesso ai file: GEMDOS su Atari, POSIX sull'host. */
#ifndef FIO_H
#define FIO_H
#include "mt.h"
#define FIO_SET 0
#define FIO_CUR 1
#define FIO_END 2
int  fio_open(const char *path);              /* lettura  */
int  fio_create(const char *path);            /* scrittura */
s32  fio_read(int h, void *buf, s32 n);
s32  fio_write(int h, const void *buf, s32 n);
s32  fio_seek(int h, s32 off, int mode);
void fio_close(int h);
s32  fio_size(int h);
#endif
