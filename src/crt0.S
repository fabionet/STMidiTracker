| crt0.S - avvio del programma, al posto di quello della MiNTLib.
|
| Perche': l'avvio standard della MiNTLib tira dentro stdio, le fasce orarie,
| la formattazione dei numeri in virgola mobile e la stat dei file. Sono circa
| 140 KB che MIDITRAK non usa mai, e su una macchina da 512 KB quei 140 KB
| sono il 30% della memoria: tolti al programma, diventano note registrabili.
|
| Quel che serve davvero all'avvio di un programma GEMDOS e' poco:
|   1. prendere l'indirizzo della basepage, che TOS lascia a 4(sp);
|   2. restituire al sistema la memoria che non useremo (Mshrink): TOS assegna
|      al programma TUTTA la RAM libera, e finche' non la rende nessuno puo'
|      allocare niente - nemmeno il programma stesso;
|   3. mettersi una pila propria;
|   4. chiamare main() e poi Pterm().
| Il BSS non va azzerato: lo azzera TOS caricando il programma.

        .text
        .globl  _start
        .globl  __mt_base

_start:
        move.l  4(sp),a0                | la basepage, lasciata li' da TOS
        move.l  a0,__mt_base

        | quanto teniamo: basepage + testo + dati + bss (la pila sta nel bss)
        move.l  12(a0),d0               | p_tlen
        add.l   20(a0),d0               | p_dlen
        add.l   28(a0),d0               | p_blen
        add.l   #256,d0                 | la basepage stessa

        | la pila nostra, prima di rendere la memoria: quella di TOS sta in
        | cima alla TPA, cioe' proprio nella parte che stiamo per restituire
        lea     __mt_stack_top,sp

        | Mshrink(0, basepage, d0)
        move.l  d0,-(sp)
        move.l  a0,-(sp)
        clr.w   -(sp)
        move.w  #0x4a,-(sp)
        trap    #1
        lea     12(sp),sp

        jsr     _main
        move.l  d0,-(sp)                | il risultato, da tenere
        jsr     _mt_run_atexit          | gemlib registra qui la sua chiusura
        move.l  (sp)+,d0

        | Pterm(risultato di main)
        move.w  d0,-(sp)
        move.w  #0x4c,-(sp)
        trap    #1
        | non si torna

        .bss
        .even
        .globl  __mt_stack
__mt_base:
        .ds.l   1
__mt_stack:
        .ds.b   16384                   | 16 KB di pila: GEM ne vuole parecchia
__mt_stack_top:
        .ds.l   1
