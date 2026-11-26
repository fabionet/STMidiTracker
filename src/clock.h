#ifndef CLOCK_H
#define CLOCK_H
#include "play.h"
int  clock_start(Player *p, Song *s, u16 hz);
void clock_stop(void);
u16  clock_real_hz(void);
#ifndef ATARI
void clock_pump(u32 n);
#endif
#endif
