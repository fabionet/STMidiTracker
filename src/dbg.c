/* dbg.c - vedi dbg.h. Compilato solo con -DMTDEBUG. */
#ifdef MTDEBUG
#ifdef ATARI

#include <osbind.h>
#include "dbg.h"

void dbg_s(const char *s)
{
    (void)Cconws(s);
    (void)Cconws("\r\n");
}

void dbg_n(const char *s, long v)
{
    char b[16];
    int i = 15, neg = 0;
    unsigned long u;

    b[i] = 0;
    if (v < 0) { neg = 1; u = (unsigned long)(-v); } else u = (unsigned long)v;
    if (!u) b[--i] = '0';
    while (u) { b[--i] = (char)('0' + (u % 10)); u /= 10; }
    if (neg) b[--i] = '-';
    (void)Cconws(s);
    (void)Cconws(" ");
    (void)Cconws(b + i);
    (void)Cconws("\r\n");
}

#endif
#endif

#ifdef MTDEBUG
#ifdef ATARI

static long g_bn;

static long bench_run(void)
{
    volatile long *hz = (volatile long *)0x4BAL;   /* _hz_200 */
    long t0 = *hz;
    long n = 0;
    while (*hz - t0 < 100L) n++;                   /* mezzo secondo */
    g_bn = n;
    return 0;
}

long dbg_bench(void)
{
    Supexec(bench_run);
    return g_bn;
}

#endif
#endif
