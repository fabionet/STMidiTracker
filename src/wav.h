/*  wav.h - lettura di file WAV (RIFF/PCM). */
#ifndef WAV_H
#define WAV_H
#include "mt.h"

typedef struct {
    u32 rate;        /* frequenza di campionamento   */
    u16 chans;       /* 1 = mono, 2 = stereo         */
    u16 bits;        /* 8 o 16                       */
    u32 datapos;     /* offset del blocco data       */
    u32 datalen;     /* byte di dati                 */
    u32 frames;      /* campioni per canale          */
} WavInfo;

#define WAV_OK        0
#define WAV_ENOFILE  -1
#define WAV_ENOTRIFF -2
#define WAV_EFORMAT  -3   /* non PCM, oppure bit/canali non gestiti */
#define WAV_ENODATA  -4

int  wav_probe(int h, WavInfo *wi);
/* Converte in 8 bit mono con segno alla frequenza richiesta.
 * Ritorna i byte scritti, 0 in caso di errore. */
u32  wav_convert(int h, const WavInfo *wi, u32 target_rate,
                 s8 *dst, u32 dstmax);
const char *wav_error(int code);

/* Scrive un WAV 8 bit mono (PCM unipolare, come vuole lo standard per 8 bit)
 * partendo da campioni a 8 bit con segno. Ritorna 1 se riuscito. */
int  wav_write8(const char *path, const s8 *data, u32 len, u32 rate);
#endif
