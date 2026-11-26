/*  Copyright (C) 2026 fabionet
 *
 *  Questo file fa parte di MIDITRAK ST, software libero: puoi
 *  ridistribuirlo e modificarlo secondo la GNU General Public License
 *  versione 3 o successiva, pubblicata dalla Free Software Foundation.
 *  Nessuna garanzia, nemmeno implicita. Il testo sta in LICENSE; se manca:
 *  <https://www.gnu.org/licenses/>.
 */
/*  MIDITRAK ST - sequencer MIDI multitraccia + campioni per Atari ST (GEM/TOS)
 *  mt.h : tipi base, costanti di configurazione, budget di memoria.
 *
 *  Vincoli di progetto:
 *    - macchina minima: Atari 520ST, 512 KB RAM, TOS 1.00 in ROM
 *    - nessuna malloc() dinamica: una sola arena, allocatore a blocchi
 *    - nessuna stdio nel binario Atari (solo GEMDOS/AES/VDI)
 *    - compilato con m68k-atari-mint-gcc (int = 32 bit) oppure gcc host per i test
 */
#ifndef MT_H
#define MT_H

/* ------------------------------------------------------------------ tipi */
typedef unsigned char  u8;
typedef signed   char  s8;
typedef unsigned short u16;
typedef signed   short s16;
typedef unsigned int   u32;   /* 32 bit sia su m68k-mint sia su host gcc */
typedef signed   int   s32;

#define MT_SIZECHECK(name,t,n) typedef char name[(sizeof(t)==(n))?1:-1]

MT_SIZECHECK(mt_chk_u16, u16, 2);
MT_SIZECHECK(mt_chk_u32, u32, 4);

/* -------------------------------------------------------- configurazione */
#define MT_VERSION      "0.9.1"
#define MT_PPQN         96        /* tick per quarto (classico, divisibile per 3) */
#define MT_TRACKS       32        /* tracce (0 = master/tempo) */
#define MT_SLOTS        8         /* slot campione WAV */
#define MT_MAXNOFF      64        /* note-off pendenti in coda di riproduzione */
#define MT_NAMELEN      10        /* nome traccia, terminatore incluso */

/* blocco base dell'arena: 256 byte. Un chunk eventi = 1 blocco. */
#define MT_BLOCK        256
#define MT_BLOCKSHIFT   8

/* eventi per chunk: 4 byte di header + 4 riservati + 31*8 = 256 */
#define MT_EVPERCHUNK   31
#define MT_NIL          0xFFFFu

/* Dimensione arena richiesta all'avvio. Su 520ST con GEM attivo restano
 * circa 380-420 KB liberi: ne chiediamo al massimo MT_ARENA_MAX e al
 * minimo MT_ARENA_MIN, adattandoci a quanto GEMDOS concede davvero. */
#define MT_ARENA_MIN    (48u*1024u)
#define MT_ARENA_MAX    (960u*1024u)

/* --------------------------------------------------------- tipi di evento */
#define EV_NOTE    0   /* a=nota 0..127  b=velocity 1..127  dur=durata tick */
#define EV_CTRL    1   /* a=controller   b=valore                           */
#define EV_PROG    2   /* a=program                                         */
#define EV_PBEND   3   /* a=lsb          b=msb                              */
#define EV_PRESS   4   /* a=pressione di canale                             */
#define EV_POLYAT  5   /* a=nota         b=pressione                        */
#define EV_SMPL    6   /* a=slot 0..7    b=velocity   dur=durata (0=libera) */
#define EV_TEMPO   7   /* dur=bpm*16                  (solo traccia master)  */
#define EV_SIG     8   /* a=numeratore   b=denominatore (solo master)        */
#define EV_MARK    9   /* a=numero marker                                   */
#define EV_NOP    15   /* riempitivo per delta > 65535                      */

/* flag di evento */
#define EVF_SEL    0x01
#define EVF_MUTE   0x02

/* flag di traccia */
#define TRF_MUTE   0x01
#define TRF_SOLO   0x02
#define TRF_REC    0x04
#define TRF_MASTER 0x08
#define TRF_USED   0x10

/* porta di uscita della traccia */
#define PORT_MIDI  0
#define PORT_SMPL  1

/* ------------------------------------------------------------- strutture */

/* 8 byte esatti: delta e durata a 16 bit, il resto a 8. */
typedef struct {
    u16 delta;      /* tick trascorsi dall'evento precedente della traccia */
    u16 dur;        /* NOTE/SMPL: durata; TEMPO: bpm*16; altrimenti 0      */
    u8  kind;
    u8  a;
    u8  b;
    u8  flag;
} Event;
MT_SIZECHECK(mt_chk_event, Event, 8);

/* 256 byte esatti su qualunque piattaforma: nessun puntatore, solo indici. */
typedef struct {
    u16   next;         /* indice del chunk successivo, o MT_NIL */
    u16   count;        /* eventi occupati (0..MT_EVPERCHUNK)    */
    u16   rsv1, rsv2;   /* riservati (allineamento a 8)          */
    Event ev[MT_EVPERCHUNK];
} EvChunk;
MT_SIZECHECK(mt_chk_chunk, EvChunk, MT_BLOCK);

typedef struct {
    u16  head, tail;            /* catena di chunk, MT_NIL se vuota        */
    u32  nev;                   /* numero eventi                           */
    u32  len;                   /* tick di fine (ultimo evento + durata)   */
    u32  last;                  /* tick assoluto ultimo evento (append O(1))*/
    u8   chan;                  /* canale MIDI 0..15                       */
    u8   prog;                  /* program all'avvio, 255 = nessuno        */
    s8   transpose;             /* semitoni -64..63                        */
    u8   velscale;              /* 64 = 1.00                               */
    u8   flags;                 /* TRF_*                                   */
    u8   port;                  /* PORT_*                                  */
    char name[MT_NAMELEN];
} Track;
MT_SIZECHECK(mt_chk_track, Track, 32);

typedef struct {
    Track trk[MT_TRACKS];
    u16   ppqn;
    u16   tempo16;              /* bpm * 16 */
    u8    sig_num, sig_den;
    u32   loop_start, loop_end;
    u8    loop_on;
    u8    click_on;
    u8    click_note;
    u8    click_chan;
    u8    rec_track;
    u8    dirty;
    char  name[16];
} Song;

/* iteratore / cursore di lettura su una traccia */
typedef struct {
    u16 chunk;
    u16 idx;
    u32 abs;        /* tick assoluto dell'evento corrente */
} TrkIter;

/* ------------------------------------------------------------- prototipi */
/* pool.c */
int   pool_init(void *base, u32 bytes);
u16   pool_alloc(u16 nblocks);
void  pool_free(u16 first, u16 nblocks);
void *pool_ptr(u16 block);
u32   pool_total(void);
u32   pool_used(void);
u32   pool_largest_run(void);

#define CHUNK(i) ((EvChunk *)pool_ptr(i))

/* song.c - primitive sulla singola traccia */
void   trk_init(Track *tr);
void   trk_clear(Track *tr);
int    trk_insert(Track *tr, u32 at, const Event *e);
int    trk_append(Track *tr, u32 at, const Event *e);
void   trk_recalc(Track *tr);
int    trk_first(Track *tr, TrkIter *it);
int    trk_next(TrkIter *it);
int    trk_seek(Track *tr, u32 at, TrkIter *it);
int    trk_delete(Track *tr, TrkIter *it);
Event *trk_event(TrkIter *it);
u32    trk_chunks(Track *tr);

/* song.c - livello canzone */
void  song_init(Song *s);
void  song_clear(Song *s);
u32   song_length(Song *s);
int   song_tempo_at(Song *s, u32 tick);     /* bpm*16 */
int   song_free_track(Song *s);

/* edit.c */
u32   edit_quantize(Track *tr, u32 from, u32 to, u16 grid, u8 strength, int sel_only);
u32   edit_transpose(Track *tr, u32 from, u32 to, int semi, int sel_only);
u32   edit_velocity(Track *tr, u32 from, u32 to, int delta, int sel_only);
u32   edit_length(Track *tr, u32 from, u32 to, int percent, int sel_only);
u32   edit_delete_range(Track *tr, u32 from, u32 to, int sel_only);
u32   edit_select_range(Track *tr, u32 from, u32 to, int on);
int   edit_copy(Track *tr, u32 from, u32 to);
int   edit_paste(Track *tr, u32 at, int mix);
void  edit_clip_free(void);
void  edit_clip_forget(void);
u32   edit_clip_count(void);
u32   edit_clip_len(void);

#endif /* MT_H */
