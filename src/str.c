#include "str.h"

int slen(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

char *scpy(char *d, const char *s, int max)
{
    int i = 0;
    while (s[i] && i < max - 1) { d[i] = s[i]; i++; }
    d[i] = 0;
    return d;
}

char *scat(char *d, const char *s, int max)
{
    int i = slen(d), j = 0;
    while (s[j] && i < max - 1) d[i++] = s[j++];
    d[i] = 0;
    return d;
}

char *u2s(u32 v, char *buf, int width, char pad)
{
    char t[12];
    int n = 0, i = 0;
    do { t[n++] = (char)('0' + (v % 10u)); v /= 10u; } while (v && n < 11);
    while (i < width - n) buf[i++] = pad;
    while (n > 0) buf[i++] = t[--n];
    buf[i] = 0;
    return buf;
}

char *i2s(s32 v, char *buf)
{
    if (v < 0) { buf[0] = '-'; u2s((u32)(-v), buf + 1, 0, ' '); }
    else u2s((u32)v, buf, 0, ' ');
    return buf;
}

/* Campo fisso di 4 caratteri: due per il nome, due per l'ottava allineata
 * a destra. Nota 60 = ottava 3, come su Cubase ST; l'estremo basso (nota 0)
 * cade in ottava -2 e l'estremo alto (nota 127) in ottava 8, quindi una
 * cifra e l'eventuale segno bastano sempre.
 *      0 -> "C -2"   60 -> "C  3"   61 -> "C# 3"   127 -> "G  8" */
char *notename(u8 note, char *buf)
{
    static const char *const nm = "C C#D D#E F F#G G#A A#B ";
    int o, n;
    if (note > 127) { scpy(buf, "----", 5); return buf; }
    n = note % 12;
    o = (int)note / 12 - 2;
    buf[0] = nm[n * 2];
    buf[1] = nm[n * 2 + 1];
    if (o < 0) { buf[2] = '-'; buf[3] = (char)('0' - o); }
    else       { buf[2] = ' '; buf[3] = (char)('0' + o); }
    buf[4] = 0;
    return buf;
}

char *fmtpos(u32 bar, u16 beat, u16 tick, char *buf)
{
    char t[8];
    scpy(buf, u2s(bar + 1, t, 3, '0'), 12);
    scat(buf, ".", 12);
    scat(buf, u2s((u32)beat + 1, t, 1, '0'), 12);
    scat(buf, ".", 12);
    scat(buf, u2s(tick, t, 2, '0'), 12);
    return buf;
}

char *fmtbpm(u16 tempo16, char *buf)
{
    char t[8];
    u32 w = (u32)tempo16 / 16u;
    u32 f = (((u32)tempo16 % 16u) * 10u + 8u) / 16u;
    if (f > 9) { f = 0; w++; }
    scpy(buf, u2s(w, t, 0, ' '), 10);
    scat(buf, ".", 10);
    scat(buf, u2s(f, t, 1, '0'), 10);
    return buf;
}

int s2u(const char *s, u32 *out)
{
    u32 v = 0;
    int any = 0;
    while (*s == ' ') s++;
    while (*s >= '0' && *s <= '9') { v = v * 10u + (u32)(*s - '0'); s++; any = 1; }
    while (*s == ' ') s++;
    if (!any || *s) return 0;
    *out = v;
    return 1;
}

const char *kindname(u8 kind)
{
    switch (kind) {
    case EV_NOTE:   return "NOTA ";
    case EV_CTRL:   return "CTRL ";
    case EV_PROG:   return "PROG ";
    case EV_PBEND:  return "BEND ";
    case EV_PRESS:  return "PRESS";
    case EV_POLYAT: return "POLY ";
    case EV_SMPL:   return "CAMP ";
    case EV_TEMPO:  return "TEMPO";
    case EV_SIG:    return "METRO";
    case EV_MARK:   return "MARK ";
    case EV_NOP:    return "-    ";
    default:        return "?    ";
    }
}
