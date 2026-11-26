/* minilib.c - le sei funzioni di libreria che servono davvero.
 *
 * Il compilatore genera da solo chiamate a memcpy/memset/memmove anche dove
 * nel sorgente non compaiono (assegnamenti di strutture, azzeramenti), e
 * gemlib chiama atexit. Prenderle dalla MiNTLib significa trascinarsi dietro
 * tutta la libreria: qui ci sono le versioni minime, scritte per il 68000.
 *
 * Non sono "ottimizzate": sono brevi. L'unico accorgimento e' muovere per
 * parole lunghe quando gli indirizzi sono pari, che sul 68000 vale circa il
 * triplo della velocita' rispetto al byte a byte.
 */

#include "mt.h"

#ifdef ATARI

#define ALIGNED(p) ((((unsigned long)(p)) & 3u) == 0u)

void *memset(void *d, int c, unsigned long n);
void *memcpy(void *d, const void *s, unsigned long n);
void *memmove(void *d, const void *s, unsigned long n);
int   memcmp(const void *a, const void *b, unsigned long n);
unsigned long strlen(const char *s);
int   atexit(void (*fn)(void));

void *memset(void *d, int c, unsigned long n)
{
    unsigned char *p = (unsigned char *)d;
    unsigned char v = (unsigned char)c;

    while (n && !ALIGNED(p)) { *p++ = v; n--; }
    if (n >= 4) {
        unsigned long w = ((unsigned long)v << 24) | ((unsigned long)v << 16)
                        | ((unsigned long)v << 8) | v;
        unsigned long *q = (unsigned long *)(void *)p;
        while (n >= 4) { *q++ = w; n -= 4; }
        p = (unsigned char *)(void *)q;
    }
    while (n--) *p++ = v;
    return d;
}

void *memcpy(void *d, const void *s, unsigned long n)
{
    unsigned char *p = (unsigned char *)d;
    const unsigned char *q = (const unsigned char *)s;

    if (ALIGNED(p) == ALIGNED(q)) {
        while (n && !ALIGNED(p)) { *p++ = *q++; n--; }
        if (n >= 4) {
            unsigned long *a = (unsigned long *)(void *)p;
            const unsigned long *b = (const unsigned long *)(const void *)q;
            while (n >= 4) { *a++ = *b++; n -= 4; }
            p = (unsigned char *)(void *)a;
            q = (const unsigned char *)(const void *)b;
        }
    }
    while (n--) *p++ = *q++;
    return d;
}

void *memmove(void *d, const void *s, unsigned long n)
{
    unsigned char *p = (unsigned char *)d;
    const unsigned char *q = (const unsigned char *)s;

    if (p == q || !n) return d;
    if (p < q) return memcpy(d, s, n);
    p += n; q += n;                      /* sovrapposti: si copia all'indietro */
    while (n--) *--p = *--q;
    return d;
}

int memcmp(const void *a, const void *b, unsigned long n)
{
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;

    while (n--) {
        if (*x != *y) return (int)*x - (int)*y;
        x++; y++;
    }
    return 0;
}

unsigned long strlen(const char *s)
{
    const char *p = s;
    while (*p) p++;
    return (unsigned long)(p - s);
}

/* atexit: gemlib ne registra uno per chiudere l'applicazione se il programma
 * finisce per vie traverse. Otto posti bastano e avanzano. */
#define MT_ATEXIT 8
static void (*g_atx[MT_ATEXIT])(void);
static int g_natx;

int atexit(void (*fn)(void))
{
    if (!fn || g_natx >= MT_ATEXIT) return -1;
    g_atx[g_natx++] = fn;
    return 0;
}

void mt_run_atexit(void);
void mt_run_atexit(void)
{
    while (g_natx > 0) g_atx[--g_natx]();   /* in ordine inverso, come vuole C */
}

#endif /* ATARI */
