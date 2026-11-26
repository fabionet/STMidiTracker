/*  pool.c - allocatore a blocchi da 256 byte su arena unica.
 *
 *  Perche' non malloc(): su TOS la malloc della libreria frammenta e non si
 *  puo' misurare. Qui l'intera memoria libera viene chiesta UNA volta a
 *  GEMDOS e poi gestita con una bitmap: 1 bit per blocco di 256 byte.
 *  Costo della contabilita': 1/2048 della RAM (128 byte ogni 256 KB).
 *
 *  Un chunk di eventi occupa 1 blocco. Un campione occupa N blocchi
 *  contigui: per questo serve la bitmap e non una semplice free-list.
 */
#include "mt.h"
#include <string.h>

static u8  *g_blocks;      /* base del primo blocco              */
static u32 *g_bits;        /* bitmap: bit a 1 = blocco occupato   */
static u32  g_nblk;        /* numero di blocchi gestiti           */
static u32  g_nwords;      /* parole della bitmap                 */
static u32  g_used;        /* blocchi occupati                    */
static u32  g_hint;        /* da dove ricominciare a cercare      */

#define BTEST(b)  ((g_bits[(b) >> 5] >> ((b) & 31)) & 1u)
#define BSET(b)   (g_bits[(b) >> 5] |=  (1u << ((b) & 31)))
#define BCLR(b)   (g_bits[(b) >> 5] &= ~(1u << ((b) & 31)))

int pool_init(void *base, u32 bytes)
{
    unsigned long p;
    u32 nb, bm;

    g_blocks = 0; g_bits = 0; g_nblk = g_nwords = g_used = g_hint = 0;
    if (!base || bytes < 4u * MT_BLOCK) return 0;

    /* stima, riserva bitmap, ricalcola */
    nb = bytes / MT_BLOCK;
    bm = ((nb + 31u) / 32u) * 4u;

    p = (unsigned long)base + bm;
    p = (p + (MT_BLOCK - 1)) & ~(unsigned long)(MT_BLOCK - 1);   /* blocchi allineati */

    if ((unsigned long)base + bytes <= p) return 0;
    nb = (u32)(((unsigned long)base + bytes) - p) / MT_BLOCK;
    if (nb < 2) return 0;
    if (nb > 65534u) nb = 65534u;          /* indici a 16 bit, MT_NIL riservato */

    g_bits   = (u32 *)base;
    g_blocks = (u8 *)p;
    g_nblk   = nb;
    g_nwords = (nb + 31u) / 32u;
    memset(g_bits, 0, g_nwords * 4u);

    /* i bit oltre g_nblk restano a 1 per non essere mai scelti */
    {
        u32 b;
        for (b = nb; b < g_nwords * 32u; b++) BSET(b);
    }
    return 1;
}

void *pool_ptr(u16 block)
{
    if (block == MT_NIL || (u32)block >= g_nblk) return 0;
    return g_blocks + ((u32)block << MT_BLOCKSHIFT);
}

u16 pool_alloc(u16 nblocks)
{
    u32 start, run, b, scanned;

    if (nblocks == 0 || (u32)nblocks > g_nblk) return MT_NIL;

    /* caso rapido: un solo blocco, salto le parole piene */
    if (nblocks == 1) {
        u32 w, w0 = g_hint >> 5;
        for (scanned = 0; scanned <= g_nwords; scanned++) {
            w = (w0 + scanned) % g_nwords;
            if (g_bits[w] != 0xFFFFFFFFu) {
                u32 i;
                for (i = 0; i < 32u; i++) {
                    b = (w << 5) + i;
                    if (b < g_nblk && !BTEST(b)) {
                        BSET(b); g_used++; g_hint = b + 1;
                        if (g_hint >= g_nblk) g_hint = 0;
                        return (u16)b;
                    }
                }
            }
        }
        return MT_NIL;
    }

    /* corsa contigua di nblocks: scansione lineare con riavvolgimento */
    start = 0; run = 0;
    for (b = 0; b < g_nblk; b++) {
        if (BTEST(b)) { run = 0; continue; }
        if (run == 0) start = b;
        if (++run == (u32)nblocks) {
            for (b = start; b < start + run; b++) BSET(b);
            g_used += run;
            return (u16)start;
        }
    }
    return MT_NIL;
}

void pool_free(u16 first, u16 nblocks)
{
    u32 b, end;
    if (first == MT_NIL) return;
    end = (u32)first + nblocks;
    if (end > g_nblk) end = g_nblk;
    for (b = first; b < end; b++) {
        if (BTEST(b)) { BCLR(b); g_used--; }
    }
    if ((u32)first < g_hint) g_hint = first;
}

u32 pool_total(void)  { return g_nblk; }
u32 pool_used(void)   { return g_used; }

u32 pool_largest_run(void)
{
    u32 b, run = 0, best = 0;
    for (b = 0; b < g_nblk; b++) {
        if (BTEST(b)) run = 0;
        else if (++run > best) best = run;
    }
    return best;
}
