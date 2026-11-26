/*  midi.h - uscita e ingresso MIDI. */
#ifndef MIDI_H
#define MIDI_H
#include "mt.h"

#define MIDI_TXQ   512      /* byte in coda di trasmissione (potenza di 2) */
#define MIDI_RXQ   256      /* byte in coda di ricezione    (potenza di 2) */

void midi_init(void);
int  midi_tx(u8 b);                      /* accoda; 0 = coda piena        */
void midi_msg(u8 st, u8 d1, u8 d2, int nbytes);  /* con running status    */
void midi_raw(u8 st, u8 d1, u8 d2, int nbytes);  /* senza running status  */
void midi_clear_rs(void);
u32  midi_tx_pending(void);
void midi_panic(void);                   /* tutte le note giu', 16 canali */

void midi_service(u32 tick);             /* da chiamare nell'interrupt    */
int  midi_rx_get(u8 *b, u32 *tick);      /* dal primo piano: un byte      */

#ifdef HOST
typedef void (*MidiHook)(u8 b);
void midi_set_hook(MidiHook h);
void midi_rx_push(u8 b, u32 tick);       /* iniezione per i test          */
#endif
#endif
