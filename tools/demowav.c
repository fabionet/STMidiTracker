/*  tools/demowav.c - rende in un WAV il brano dimostrativo, sul PC.
 *
 *  Serve a sentire la demo senza accendere un Atari ne' un emulatore, e a
 *  sentirla COM'E' DAVVERO su una macchina data: il mixer in C di audio.c
 *  e' il gemello dell'assembly che gira sullo STE (dmamix.S), quindi
 *  bastano la frequenza e il numero di voci della macchina per avere lo
 *  stesso risultato, limite delle voci compreso.
 *
 *      ./dist/demowav [file.wav] [frequenza] [voci]
 *      ./dist/demowav build/DEMO.WAV 6258 4      <- STE/Falcon (DMA)
 *      ./dist/demowav build/DEMO.WAV 4800 2      <- ST (trucco dello YM)
 *
 *  Sullo ST il suono vero passa anche per i tre registri di volume dello
 *  YM, che quantizzano a circa 5 bit: quello qui non c'e', e per sentirlo
 *  serve l'emulatore (tools/emurun.sh demost).
 */
#include "mt.h"
#include "demo.h"
#include "audio.h"
#include "play.h"
#include "midi.h"
#include "clock.h"
#include "wav.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned char g_arena[400 * 1024];
static s8   g_out[2u * 1024u * 1024u];
static Song g_song;
static Player g_play;

int main(int argc, char **argv)
{
    const char *path = (argc > 1) ? argv[1] : "build/DEMO.WAV";
    u32 rate = (argc > 2) ? (u32)atoi(argv[2]) : 6258u;
    int voci = (argc > 3) ? atoi(argv[3]) : 4;
    u32 n = 0, acc = 0, i, nint, fine;

    if (rate < 2000u || rate > 50000u) { printf("frequenza fuori scala\n"); return 2; }
    if (voci < 1) voci = 1;
    if (voci > AU_VOICES) voci = AU_VOICES;

    if (!pool_init(g_arena, sizeof(g_arena))) { printf("pool KO\n"); return 1; }
    song_init(&g_song);
    midi_init();
    audio_init((u16)rate);
    audio_voices(voci);

    if (!demo_make(&g_song)) { printf("la demo non entra in memoria\n"); return 1; }
    g_song.loop_on = 0;                       /* una volta sola */

    /* una battuta in piu' per lasciar finire l'ultima coda */
    fine = (u32)(demo_bars() + 1u) * 4u * MT_PPQN;
    nint = fine * 60u * PLAY_HZ / (112u * MT_PPQN);

    play_init(&g_play, &g_song, PLAY_HZ);
    clock_start(&g_play, &g_song, PLAY_HZ);
    play_locate(&g_play, &g_song, 0);
    play_start(&g_play, &g_song, 0);
    for (i = 0; i < nint && n < sizeof(g_out); i++) {
        clock_pump(1);
        acc += rate;
        while (acc >= PLAY_HZ && n < sizeof(g_out)) {
            audio_render(g_out + n, 1);
            n++;
            acc -= PLAY_HZ;
        }
    }
    play_stop(&g_play, &g_song);
    clock_stop();

    if (!wav_write8(path, g_out, n, rate)) { printf("non riesco a scrivere %s\n", path); return 1; }
    printf("%s: %lu campioni, %lu.%lu s, %lu Hz, %d voci, %d campioni in memoria\n",
           path, (unsigned long)n, (unsigned long)(n / rate),
           (unsigned long)((n % rate) * 10u / rate), (unsigned long)rate,
           voci, demo_slots());
    return 0;
}
