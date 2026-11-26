/*  fio.c - un solo punto di contatto col file system. */
#include "fio.h"

#ifdef ATARI
#include <osbind.h>
int  fio_open(const char *path)   { long h = Fopen(path, 0); return (h < 0) ? -1 : (int)h; }
int  fio_create(const char *path) { long h = Fcreate(path, 0); return (h < 0) ? -1 : (int)h; }
s32  fio_read(int h, void *b, s32 n)        { return (s32)Fread(h, n, b); }
s32  fio_write(int h, const void *b, s32 n) { return (s32)Fwrite(h, n, (void *)b); }
s32  fio_seek(int h, s32 o, int m)          { return (s32)Fseek(o, h, m); }
void fio_close(int h)                       { Fclose(h); }
s32  fio_size(int h)
{
    s32 cur = (s32)Fseek(0, h, 1), end = (s32)Fseek(0, h, 2);
    Fseek(cur, h, 0);
    return end;
}
#else
#include <fcntl.h>
#include <unistd.h>
int  fio_open(const char *path)   { return open(path, O_RDONLY); }
int  fio_create(const char *path) { return open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644); }
s32  fio_read(int h, void *b, s32 n)        { return (s32)read(h, b, (unsigned)n); }
s32  fio_write(int h, const void *b, s32 n) { return (s32)write(h, b, (unsigned)n); }
s32  fio_seek(int h, s32 o, int m)          { return (s32)lseek(h, o, m); }
void fio_close(int h)                       { close(h); }
s32  fio_size(int h)
{
    s32 cur = (s32)lseek(h, 0, 1), end = (s32)lseek(h, 0, 2);
    lseek(h, cur, 0);
    return end;
}
#endif
