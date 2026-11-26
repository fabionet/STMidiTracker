/*  arec.h - registrazione audio da campionatore su porta cartuccia.
 *
 *  ATTENZIONE, VERITA' SULL'HARDWARE: l'Atari ST (520/1040) e anche lo STE
 *  NON hanno ingresso audio. Lo YM2149 e il DMA dello STE sanno solo
 *  suonare. Per registrare serve un campionatore a 8 bit sulla porta
 *  cartuccia (ST Replay, Master Sound, ProSound e simili): leggendo un
 *  byte dallo spazio della cartuccia si ottiene il valore corrente del
 *  convertitore. L'indirizzo e la polarita' cambiano da marca a marca,
 *  percio' sono configurabili.
 *  Sul Falcon c'e' un vero CODEC a 16 bit: non e' gestito qui.
 */
#ifndef AREC_H
#define AREC_H
#include "mt.h"

#define AR_STOP   0
#define AR_ARM    1      /* in attesa che il segnale superi la soglia */
#define AR_REC    2
#define AR_FULL   3      /* memoria esaurita: fermato da se' */

#define AR_PORT_DEFAULT 0xFA0000UL   /* spazio cartuccia dell'ST */

int  arec_init(void);
void arec_set_port(u32 addr, u8 xorbyte);   /* xor 0x80 se unipolare 0..255 */
u32  arec_port(void);
int  arec_available(void);                  /* 0 = nessun ingresso utilizzabile */
const char *arec_why(void);                 /* perche' non e' disponibile      */

int  arec_prepare(u32 maxbytes);            /* alloca il buffer nel pool */
void arec_free(void);
void arec_start(u8 threshold);              /* 0 = parte subito           */
void arec_stop(void);
int  arec_state(void);
/* Lo stesso stato, letto direttamente dall'interrupt: AR_STOP = niente da fare */
extern volatile unsigned char arec_live;
u32  arec_len(void);
u32  arec_capacity(void);
u8   arec_peak(void);                       /* picco dall'ultima lettura  */
s8  *arec_data(void);

void arec_service(void);                    /* dall'interrupt di campionamento */

/* Sul Falcon si registra dal CODEC e non dalla cartuccia: il DMA riempie
 * un buffer circolare e arec_drain() lo svuota dal primo piano. */
int  arec_codec(void);                      /* 1 = si sta usando il CODEC */
void arec_drain(void);                      /* dal ciclo del primo piano */
void arec_feed16(const unsigned char *src, u32 frames);  /* 16 bit stereo */

u32  arec_trim(u8 floor_level);             /* taglia silenzio iniziale/finale */
int  arec_to_slot(int slot, u32 rate);      /* passa il buffer a uno slot      */
int  arec_save_wav(const char *path, u32 rate);

#ifdef HOST
typedef u8 (*AdcHook)(void);
void arec_set_adc(AdcHook h);               /* convertitore simulato, per i test */
#endif
#endif
