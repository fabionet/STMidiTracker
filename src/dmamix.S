| dmamix.S - il mixer dei campioni per il DMA audio dello STE.
|
| Perche' in assembly, come tbisr.S e per lo stesso motivo: misurato
| sull'STE emulato, la versione in C costava 588 cicli per campione di solo
| impalcato - con le voci SPENTE - piu' circa 166 cicli per ogni voce
| attiva. A 6258 Hz, che e' la frequenza piu' bassa che il DMA sappia fare,
| sono 7,8 milioni di cicli al secondo su una macchina che ne ha 8: non ci
| stava, e non ci stava a nessuna frequenza.
|
| L'impalcato erano una chiamata a funzione per campione e il ricalcolo
| della distanza dal puntatore di lettura dentro il ciclo. Qui spariscono
| tutti e due, e in piu' lo stato della voce - posizione, passo, puntatore
| ai dati, riga della tabella dei volumi - sta nei registri per tutta la
| raffica invece di essere riletto dalla memoria a ogni campione.
|
| COME LAVORA. Non mixa un campione alla volta scorrendo le voci, ma una
| voce alla volta scorrendo i campioni: cosi' i registri si caricano una
| volta per voce invece che una volta per campione. La somma si accumula in
| un buffer di appoggio a 16 bit (quattro voci fanno al massimo +-508, che
| in un byte non ci starebbe), e solo alla fine si satura a -128..127 e si
| scrive nel buffer del DMA.
|
|     void mt_dmamix(signed char *dst, unsigned long n);
|
| Scrive n campioni CONTIGUI a partire da dst. Il buffer del DMA e'
| circolare: a spezzare la raffica in due tratti ci pensa audio.c, che il
| giro del buffer lo sa fare meglio in C che qui.
|
| Gli scostamenti dentro Voice sono verificati a compilazione in audio.c:
| se qualcuno cambia la struttura, il C non compila piu'.

        .text
        .globl  _mt_dmamix

| --- scostamenti dentro la struct Voice (24 byte) ---
        .set    V_DATA, 0
        .set    V_LEN,  4
        .set    V_POS,  8
        .set    V_STEP, 12
        .set    V_VT,   16
        .set    V_ON,   21
        .set    V_LOOP, 22
        .set    V_SIZE, 24

| --- quanti campioni al massimo per chiamata (AU_MIXMAX in audio.c: i due
| --- numeri devono essere lo stesso, e audio.c lo verifica a compilazione) ---
        .set    MIXMAX, 768

| registri salvati: d2-d7/a2-a3/a5 = 9, cioe' 36 byte di pila
        .set    ARG, 36

_mt_dmamix:
        movem.l %d2-%d7/%a2-%a3/%a5,-(%sp)
        move.l  ARG+4(%sp),%a3          | dst, il buffer del DMA
        move.l  ARG+8(%sp),%d7          | n, quanti campioni
        tst.l   %d7
        beq     .Lfine
        cmp.l   #MIXMAX,%d7             | cintura: il buffer di appoggio
        bls.s   .Lazzera                | non si sfonda nemmeno per sbaglio
        move.l  #MIXMAX,%d7

| ---------------------------------------- 1) azzera l'accumulatore
.Lazzera:
        move.l  _mt_mixbuf,%a5
        move.w  %d7,%d0
        subq.w  #1,%d0
.Lazzera1:
        clr.w   (%a5)+
        dbra    %d0,.Lazzera1

| ---------------------------------------- 2) una voce alla volta
        move.l  _g_nvoice,%d6
        ble     .Lsatura
        lea     _g_voice,%a2

.Lvoce:
        tst.b   V_ON(%a2)
        beq     .Lprossima

        move.l  V_DATA(%a2),%a0         | i campioni
        move.l  V_VT(%a2),%a1           | la riga dei volumi
        move.l  V_POS(%a2),%d0          | posizione 16.16
        move.l  V_STEP(%a2),%d1         | passo 16.16
        move.l  V_LEN(%a2),%d2          | quanti campioni ha
        move.l  %d7,%d3                 | contatore
        move.l  _mt_mixbuf,%a5

.Lcampione:
        move.l  %d0,%d4
        clr.w   %d4
        swap    %d4                     | d4 = parte intera di pos
        cmp.l   %d2,%d4
        bcs.s   .Lsuona                 | ancora dentro il campione
        tst.b   V_LOOP(%a2)
        beq.s   .Lspegni                | non ciclico: ha finito
        moveq   #0,%d0                  | ciclico: ricomincia da capo
        moveq   #0,%d4
.Lsuona:
        moveq   #0,%d5
        move.b  (%a0,%d4.l),%d5         | campione, 0..255
        move.b  (%a1,%d5.l),%d5         | gia' scalato dal volume, con segno
        ext.w   %d5
        add.w   %d5,(%a5)+
        add.l   %d1,%d0                 | avanti di un passo
        subq.l  #1,%d3
        bne.s   .Lcampione
        bra.s   .Lsalva

.Lspegni:
        clr.b   V_ON(%a2)               | la voce si spegne da se'
.Lsalva:
        move.l  %d0,V_POS(%a2)          | posizione aggiornata

.Lprossima:
        lea     V_SIZE(%a2),%a2
        subq.l  #1,%d6
        bne     .Lvoce

| ---------------------------------------- 3) satura e scrivi nel DMA
.Lsatura:
        move.l  _mt_mixbuf,%a5
        move.l  %d7,%d3
.Lsatura1:
        move.w  (%a5)+,%d0
        cmp.w   #127,%d0
        ble.s   .Lbasso
        moveq   #127,%d0
        bra.s   .Lscrivi
.Lbasso:
        cmp.w   #-128,%d0
        bge.s   .Lscrivi
        move.w  #-128,%d0
.Lscrivi:
        move.b  %d0,(%a3)+
        subq.l  #1,%d3
        bne.s   .Lsatura1

.Lfine:
        movem.l (%sp)+,%d2-%d7/%a2-%a3/%a5
        rts

| L'accumulatore: una word per campione, perche' quattro voci sommate
| arrivano a +-508 e in un byte non ci starebbero. Qui c'e' solo il
| puntatore: la memoria vera la prende audio.c dal pool, insieme al buffer
| del DMA, e solo sulle macchine che il DMA lo usano davvero. Tenerla in
| BSS vorrebbe dire portarsi dietro 1,5 KB morti anche su un ST, che su 512
| KB non e' una cifra da ignorare.
        .bss
        .even
        .globl  _mt_mixbuf
_mt_mixbuf:
        .ds.l   1
