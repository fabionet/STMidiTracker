/*  wav.c - parser RIFF/WAVE minimale e conversione a 8 bit mono.
 *
 *  La conversione avviene UNA volta sola, al caricamento: il campione
 *  finisce in memoria gia' alla frequenza del motore, mono, 8 bit con
 *  segno. Ragioni: su 512 KB un WAV stereo a 44.1 kHz/16 bit occuperebbe
 *  176 KB al secondo, cioe' tutta la macchina; ridotto a 12.5 kHz mono
 *  8 bit scende a 12.5 KB al secondo (1/14). E l'interrupt di replay non
 *  deve fare nessuna conversione, solo leggere un byte.
 *
 *  I campi RIFF sono little endian, il 68000 e' big endian: la lettura
 *  avviene byte per byte, senza cast di puntatori (che sul 68000
 *  genererebbero anche address error su indirizzi dispari).
 */
#include "wav.h"
#include "fio.h"
#include <string.h>

static u32 rd32(const u8 *p) { return (u32)p[0] | ((u32)p[1] << 8) |
                                      ((u32)p[2] << 16) | ((u32)p[3] << 24); }
static u16 rd16(const u8 *p) { return (u16)((u16)p[0] | ((u16)p[1] << 8)); }

const char *wav_error(int code)
{
    switch (code) {
    case WAV_OK:        return "ok";
    case WAV_ENOFILE:   return "file non apribile";
    case WAV_ENOTRIFF:  return "non e' un file WAV";
    case WAV_EFORMAT:   return "formato non gestito (serve PCM 8 o 16 bit)";
    case WAV_ENODATA:   return "blocco dati assente";
    default:            return "errore sconosciuto";
    }
}

int wav_probe(int h, WavInfo *wi)
{
    u8  hdr[12], ch[8], fmt[16];
    u32 pos, size, csz;
    int gotfmt = 0;

    memset(wi, 0, sizeof(*wi));
    if (fio_seek(h, 0, FIO_SET) != 0) return WAV_ENOFILE;
    if (fio_read(h, hdr, 12) != 12) return WAV_ENOTRIFF;
    if (memcmp(hdr, "RIFF", 4) || memcmp(hdr + 8, "WAVE", 4)) return WAV_ENOTRIFF;

    size = (u32)fio_size(h);
    pos = 12;
    while (pos + 8 <= size) {
        if (fio_seek(h, (s32)pos, FIO_SET) != (s32)pos) break;
        if (fio_read(h, ch, 8) != 8) break;
        csz = rd32(ch + 4);
        if (!memcmp(ch, "fmt ", 4)) {
            if (csz < 16 || fio_read(h, fmt, 16) != 16) return WAV_EFORMAT;
            if (rd16(fmt) != 1) return WAV_EFORMAT;          /* solo PCM */
            wi->chans = rd16(fmt + 2);
            wi->rate  = rd32(fmt + 4);
            wi->bits  = rd16(fmt + 14);
            if ((wi->bits != 8 && wi->bits != 16) ||
                (wi->chans != 1 && wi->chans != 2)) return WAV_EFORMAT;
            gotfmt = 1;
        } else if (!memcmp(ch, "data", 4)) {
            wi->datapos = pos + 8;
            wi->datalen = csz;
            if (wi->datapos + wi->datalen > size)            /* file troncato */
                wi->datalen = size - wi->datapos;
        }
        pos += 8 + csz + (csz & 1);                          /* padding RIFF */
    }
    if (!gotfmt) return WAV_EFORMAT;
    if (!wi->datalen) return WAV_ENODATA;
    if (!wi->rate) wi->rate = 22050;
    wi->frames = wi->datalen / ((u32)wi->chans * (wi->bits / 8));
    return WAV_OK;
}

#define WBUF 512

u32 wav_convert(int h, const WavInfo *wi, u32 target_rate,
                s8 *dst, u32 dstmax)
{
    u8  buf[WBUF];
    u32 fsz, step, phase, out = 0, inframe = 0, have = 0, base = 0;
    s32 got;
    int i;

    if (!wi->rate || !target_rate || !dstmax) return 0;
    fsz = (u32)wi->chans * (wi->bits / 8);            /* byte per frame */
    if (!fsz) return 0;

    /* passo di lettura in virgola fissa 16.16 */
    step = (u32)(((u32)wi->rate << 10) / target_rate) << 6;
    if (!step) step = 1 << 16;
    phase = 0;

    if (fio_seek(h, (s32)wi->datapos, FIO_SET) != (s32)wi->datapos) return 0;

    for (;;) {
        inframe = phase >> 16;
        if (inframe >= wi->frames || out >= dstmax) break;

        /* il frame richiesto e' nel buffer? */
        while (inframe < base || (inframe - base + 1) * fsz > have) {
            if (inframe < base) return out;           /* non torniamo indietro */
            base += have / fsz;
            if (fio_seek(h, (s32)(wi->datapos + base * fsz), FIO_SET) < 0) return out;
            got = fio_read(h, buf, (s32)(WBUF - (WBUF % fsz)));
            if (got < (s32)fsz) return out;
            have = (u32)got;
        }
        {
            const u8 *f = buf + (inframe - base) * fsz;
            s32 acc = 0;
            for (i = 0; i < (int)wi->chans; i++) {
                if (wi->bits == 8) acc += (s32)f[i] - 128;
                else               acc += (s32)(s16)rd16(f + i * 2) >> 8;
            }
            acc /= (s32)wi->chans;
            if (acc > 127) acc = 127;
            if (acc < -128) acc = -128;
            dst[out++] = (s8)acc;
        }
        phase += step;
    }
    return out;
}

/* --------------------------------------------------------- scrittura */

static void wr_le16(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void wr_le32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8);
                                    p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

int wav_write8(const char *path, const s8 *data, u32 len, u32 rate)
{
    u8  hdr[44], buf[WBUF];
    int h;
    u32 done = 0, n, i;

    if (!data || !len) return 0;
    if (!rate) rate = 12500;
    h = fio_create(path);
    if (h < 0) return 0;

    memcpy(hdr, "RIFF", 4);          wr_le32(hdr + 4, 36u + len);
    memcpy(hdr + 8, "WAVEfmt ", 8);  wr_le32(hdr + 16, 16);
    wr_le16(hdr + 20, 1);            wr_le16(hdr + 22, 1);
    wr_le32(hdr + 24, rate);         wr_le32(hdr + 28, rate);
    wr_le16(hdr + 32, 1);            wr_le16(hdr + 34, 8);
    memcpy(hdr + 36, "data", 4);     wr_le32(hdr + 40, len);
    if (fio_write(h, hdr, 44) != 44) { fio_close(h); return 0; }

    while (done < len) {
        n = len - done;
        if (n > WBUF) n = WBUF;
        for (i = 0; i < n; i++) buf[i] = (u8)((u8)data[done + i] ^ 0x80);
        if (fio_write(h, buf, (s32)n) != (s32)n) { fio_close(h); return 0; }
        done += n;
    }
    fio_close(h);
    return 1;
}
