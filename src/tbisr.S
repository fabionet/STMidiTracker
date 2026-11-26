| tbisr.S - l'interrupt che suona i campioni sullo YM2149.
|
| Perche' in assembly, quando tutto il resto del programma e' in C:
| questo interrupt scatta MT_RATE volte al secondo, e ogni ciclo speso qui
| si paga MT_RATE volte. Misurato sull'ST emulato con la versione in C
| (che il compilatore scriveva bene: niente moltiplicazioni, tabelle
| precalcolate), ogni interrupt costava circa il 15% della macchina per
| ogni kHz di frequenza: a 6 kHz restava niente per l'interfaccia.
| Il motivo non e' il mixaggio, sono i preamboli: due movem.l per la
| chiamata C, il salvataggio dei registri in play_service, il passaggio
| degli argomenti. In assembly si salvano cinque registri e basta.
|
| Fa esattamente quello che faceva la versione in C:
|   1. chiude il servizio sul canale Timer B della MFP;
|   2. se si sta registrando, legge un campione dalla cartuccia;
|   3. somma le due voci, prendendo il volume da tabella;
|   4. scrive la terna sui tre volumi dello YM;
|   5. se non c'e' piu' niente da fare, si maschera da solo.
|
| Gli scostamenti dentro Voice sono verificati a compilazione in audio.c:
| se qualcuno cambia la struttura, il C non compila piu'.

        .text
        .globl  _mt_tb_isr

| --- registri dell'hardware, in indirizzamento corto (16 bit con segno) ---
        .set    MFP_ISRA, -1521         | $FFFFFA0F
        .set    MFP_IMRA, -1517         | $FFFFFA13
        .set    PSG_SEL,  -30720        | $FFFF8800
        .set    PSG_DAT,  -30718        | $FFFF8802
        .set    TB_CLEAR, -2            | ~0x01: fine servizio canale Timer B
        .set    TB_MASK,  -2            | ~0x01: maschera il canale Timer B

| --- scostamenti dentro la struct Voice (24 byte) ---
        .set    V_DATA, 0
        .set    V_LEN,  4
        .set    V_POS,  8
        .set    V_STEP, 12
        .set    V_VT,   16
        .set    V_ON,   21
        .set    V_LOOP, 22
        .set    V_SIZE, 24

| Una voce. d0 = somma, d1 = lavoro, d2 = voci vive, a0 = voce, a1 = lavoro.
| Le etichette numeriche si possono ripetere: "9f" guarda sempre la prima
| che viene dopo, quindi ogni copia della macro usa le sue.
        .macro  ONEVOICE
        tst.b   V_ON(%a0)
        beq.s   9f
        moveq   #0,%d1
        move.w  V_POS(%a0),%d1          | indice = parte alta di pos (16.16)
        cmp.l   V_LEN(%a0),%d1
        bcs.s   2f
        tst.b   V_LOOP(%a0)
        beq.s   3f
        clr.l   V_POS(%a0)              | ricomincia da capo
        moveq   #0,%d1
        bra.s   2f
3:      clr.b   V_ON(%a0)               | finito: spegni la voce
        bra.s   9f
2:      move.l  V_DATA(%a0),%a1
        add.l   %d1,%a1
        moveq   #0,%d1
        move.b  (%a1),%d1               | campione, 0..255
        move.l  V_VT(%a0),%a1           | riga della tabella dei volumi
        move.b  (%a1,%d1.l),%d1
        ext.w   %d1                     | il byte scalato, con segno
        add.w   %d1,%d0
        move.l  V_STEP(%a0),%d1
        add.l   %d1,V_POS(%a0)
        addq.w  #1,%d2
9:      lea     V_SIZE(%a0),%a0
        .endm

_mt_tb_isr:
        movem.l %d0-%d2/%a0-%a1,-(%sp)
        move.b  #TB_CLEAR,MFP_ISRA.w

        tst.b   _arec_live
        beq.s   1f
        jsr     _arec_service           | ingresso dal campionatore
1:
        moveq   #0,%d0
        moveq   #0,%d2
        lea     _g_voice,%a0
        ONEVOICE
        ONEVOICE

        ext.l   %d0                     | la somma stava nella word bassa
        cmp.l   #127,%d0
        ble.s   4f
        moveq   #127,%d0
        bra.s   5f
4:      cmp.l   #-128,%d0
        bge.s   5f
        moveq   #-128,%d0
5:      add.l   #128,%d0                | da segnato a 0..255
        move.l  %d0,%d1
        add.l   %d0,%d1
        add.l   %d1,%d0                 | indice * 3 (la tabella e' a terne)
        lea     _g_ymtab,%a1
        add.l   %d0,%a1

        move.b  #8,PSG_SEL.w            | i tre volumi, sommati dall'orecchio
        move.b  (%a1),PSG_DAT.w
        move.b  #9,PSG_SEL.w
        move.b  1(%a1),PSG_DAT.w
        move.b  #10,PSG_SEL.w
        move.b  2(%a1),PSG_DAT.w

        tst.w   %d2                     | qualcuno sta ancora suonando?
        bne.s   6f
        tst.b   _arec_live              | o registrando?
        bne.s   6f
        move.b  #8,PSG_SEL.w            | no: zitto davvero
        move.b  #0,PSG_DAT.w
        move.b  #9,PSG_SEL.w
        move.b  #0,PSG_DAT.w
        move.b  #10,PSG_SEL.w
        move.b  #0,PSG_DAT.w
        and.b   #TB_MASK,MFP_IMRA.w     | e smetti di disturbare
        clr.b   _mt_tbrun
6:      movem.l (%sp)+,%d0-%d2/%a0-%a1
        rte
