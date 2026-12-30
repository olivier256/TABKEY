; TKTOOLS.ASM - outils du banc de test qui ont besoin de l'assembleur.
;
; Modele small : appels NEAR, DS = DGROUP. Le C n'a ainsi aucun pointeur FAR :
; il lit la memoire avec peekWord(segment, adresse).

        .MODEL  small, c
        .CODE

ENTER_KEY       EQU     1C0Dh
MULTIPLEX       EQU     0E700h

        EXTRN   keyScript:WORD, keyCount:WORD, keyIndex:WORD, beeps:WORD

dataSegment     DW      0
oldInt10        DD      0
oldInt16        DD      0
oldInt23        DD      0
oldInt21        DD      0
savedSP         DW      0
savedSS         DW      0

; ----------------------------------------------------------------------
; Clavier simule : INT 16h lit keyScript[]. Une fois le script fini, il
; donne des Entree, pour que rien ne puisse rester bloque.
; ----------------------------------------------------------------------
fakeInt16 PROC  FAR
        sti
        test    ah, 0EEh                ; 00h, 01h, 10h, 11h ?
        jz      ours
        jmp     cs:oldInt16
ours:
        push    bx
        push    ds
        mov     ds, cs:dataSegment
        mov     bx, keyIndex
        test    ah, 1
        jnz     peekOnly
        inc     keyIndex
peekOnly:
        mov     ax, ENTER_KEY
        cmp     bx, keyCount
        jae     gotKey
        shl     bx, 1
        mov     ax, keyScript[bx]
gotKey:
        pop     ds
        pop     bx
        or      ax, ax                  ; ZF = 0 : une touche est prete
        sti
        retf    2
fakeInt16 ENDP

; Compte les bips au lieu de les jouer
fakeInt10 PROC  FAR
        cmp     ax, 0E07h
        je      countBeep
        jmp     cs:oldInt10
countBeep:
        push    ds
        mov     ds, cs:dataSegment
        inc     beeps
        pop     ds
        iret
fakeInt10 ENDP

; Ctrl+C : comme COMMAND.COM, on abandonne la saisie sans revenir a DOS
fakeInt23 PROC  FAR
        cli
        mov     ss, cs:savedSS
        mov     sp, cs:savedSP
        sti
        cld
        mov     ds, cs:dataSegment
        call    releaseVectors
        mov     ax, -1
        pop     di
        pop     si
        pop     bp
        retn                            ; retour de readLine
fakeInt23 ENDP

; Un "autre resident" charge apres TABKEY
fakeInt21 PROC  FAR
        jmp     cs:oldInt21
fakeInt21 ENDP

; Echange le vecteur AL avec DX (dans CS), ancien vecteur en CS:[DI]
takeVector PROC NEAR
        push    ds
        push    es
        push    ax
        mov     ah, 35h
        int     21h
        mov     cs:[di], bx
        mov     cs:[di+2], es
        pop     ax
        push    cs
        pop     ds
        mov     ah, 25h
        int     21h
        pop     es
        pop     ds
        ret
takeVector ENDP

giveVector PROC NEAR
        push    ds
        lds     dx, cs:[di]
        mov     ah, 25h
        int     21h
        pop     ds
        ret
giveVector ENDP

holdVectors PROC NEAR
        mov     cs:dataSegment, ds
        mov     al, 10h
        mov     dx, OFFSET fakeInt10
        mov     di, OFFSET oldInt10
        call    takeVector
        mov     al, 16h
        mov     dx, OFFSET fakeInt16
        mov     di, OFFSET oldInt16
        call    takeVector
        mov     al, 23h
        mov     dx, OFFSET fakeInt23
        mov     di, OFFSET oldInt23
        call    takeVector
        ret
holdVectors ENDP

releaseVectors PROC NEAR
        mov     al, 23h
        mov     di, OFFSET oldInt23
        call    giveVector
        mov     al, 16h
        mov     di, OFFSET oldInt16
        call    giveVector
        mov     al, 10h
        mov     di, OFFSET oldInt10
        call    giveVector
        ret
releaseVectors ENDP

; int readLine(char *buffer) : demande une ligne a DOSKEY.
; 1 : ligne lue, 0 : DOSKEY absent, -1 : Ctrl+C
readLine PROC   NEAR C
        push    bp
        mov     bp, sp
        push    si
        push    di
        mov     dx, [bp+4]
        push    dx
        call    holdVectors
        pop     dx
        mov     cs:savedSP, sp
        mov     cs:savedSS, ss
        mov     ax, 4810h
        int     2Fh
        push    ax
        call    releaseVectors
        pop     ax
        or      ax, ax
        mov     ax, 1
        jz      readDone
        dec     ax
readDone:
        pop     di
        pop     si
        pop     bp
        retn
readLine ENDP

; int registersKept(int doskeySegment) : lit une touche comme DOSKEY.
; Renvoie 1 si tous les registres reviennent intacts.
registersKept PROC NEAR C
        push    bp
        mov     bp, sp
        push    si
        push    di
        call    holdVectors
        mov     ax, [bp+4]
        push    ds
        push    es
        push    bp
        mov     cs:savedSP, sp
        mov     ds, ax
        mov     bx, 7777h
        mov     es, bx
        mov     bx, 1111h
        mov     cx, 2222h
        mov     dx, 3333h
        mov     si, 4444h
        mov     di, 5555h
        mov     bp, 6666h
        mov     ah, 08h
        int     21h
        cmp     ah, 08h
        jne     lost
        cmp     sp, cs:savedSP
        jne     lost
        cmp     bx, 1111h
        jne     lost
        cmp     cx, 2222h
        jne     lost
        cmp     dx, 3333h
        jne     lost
        cmp     si, 4444h
        jne     lost
        cmp     di, 5555h
        jne     lost
        cmp     bp, 6666h
        jne     lost
        mov     ax, es
        cmp     ax, 7777h
        jne     lost
        mov     ax, ds
        mov     bx, ax
        mov     cx, 1
        jmp     SHORT kept
lost:   xor     cx, cx
        xor     bx, bx
kept:
        mov     sp, cs:savedSP
        pop     bp
        pop     es
        pop     ds
        cmp     bx, [bp+4]              ; DS
        je      dsKept
        xor     cx, cx
dsKept:
        push    cx
        call    releaseVectors
        pop     ax
        pop     di
        pop     si
        pop     bp
        retn
registersKept ENDP

; int residentSegment(void) : segment du TABKEY resident, ou 0
residentSegment PROC NEAR C
        mov     ax, MULTIPLEX
        mov     bx, 'TK'
        int     2Fh
        cmp     ax, 'KT'
        mov     ax, 0
        jne     noResident
        mov     ax, es
noResident:
        push    ds
        pop     es
        retn
residentSegment ENDP

; int doskeySegment(void) : segment de DOSKEY, ou 0
doskeySegment PROC NEAR C
        mov     ax, 4800h
        int     2Fh
        or      al, al
        mov     ax, 0
        jz      noDoskey
        mov     ax, es
noDoskey:
        push    ds
        pop     es
        retn
doskeySegment ENDP

; void hookInt21(void), void unhookInt21(void)
hookInt21 PROC  NEAR C
        push    di
        mov     al, 21h
        mov     dx, OFFSET fakeInt21
        mov     di, OFFSET oldInt21
        call    takeVector
        pop     di
        retn
hookInt21 ENDP

unhookInt21 PROC NEAR C
        push    di
        mov     al, 21h
        mov     di, OFFSET oldInt21
        call    giveVector
        pop     di
        retn
unhookInt21 ENDP

; unsigned peekWord(unsigned segment, unsigned offset)
peekWord PROC   NEAR C
        push    bp
        mov     bp, sp
        push    es
        mov     es, [bp+4]
        mov     bx, [bp+6]
        mov     ax, es:[bx]
        pop     es
        pop     bp
        retn
peekWord ENDP

; void pokeWord(unsigned segment, unsigned offset, unsigned value)
pokeWord PROC   NEAR C
        push    bp
        mov     bp, sp
        push    es
        mov     es, [bp+4]
        mov     bx, [bp+6]
        mov     ax, [bp+8]
        mov     es:[bx], ax
        pop     es
        pop     bp
        retn
pokeWord ENDP

; unsigned listOfLists(int wantSegment) : INT 21h/52h, ES ou BX
listOfLists PROC NEAR C
        push    bp
        mov     bp, sp
        push    es
        mov     ah, 52h
        int     21h
        mov     ax, bx
        cmp     WORD PTR [bp+4], 0
        je      wantOffset
        mov     ax, es
wantOffset:
        pop     es
        pop     bp
        retn
listOfLists ENDP

; unsigned getDta(int wantSegment) : INT 21h/2Fh, ES ou BX
getDta  PROC    NEAR C
        push    bp
        mov     bp, sp
        push    es
        mov     ah, 2Fh
        int     21h
        mov     ax, bx
        cmp     WORD PTR [bp+4], 0
        je      dtaOffset
        mov     ax, es
dtaOffset:
        pop     es
        pop     bp
        retn
getDta  ENDP

; void fillMemory(unsigned segment, unsigned paragraphs, unsigned value)
fillMemory PROC NEAR C
        push    bp
        mov     bp, sp
        push    di
        push    es
        cld
        mov     dx, [bp+4]
        mov     bx, [bp+6]
        mov     ax, [bp+8]
fillNext:
        or      bx, bx
        jz      fillDone
        mov     es, dx
        xor     di, di
        mov     cx, 8
        rep     stosw
        inc     dx
        dec     bx
        jmp     fillNext
fillDone:
        pop     es
        pop     di
        pop     bp
        retn
fillMemory ENDP

; unsigned checkMemory(unsigned segment, unsigned paragraphs, unsigned value)
; Renvoie 0 si tout est intact, sinon le segment du premier paragraphe abime
checkMemory PROC NEAR C
        push    bp
        mov     bp, sp
        push    di
        push    es
        cld
        mov     dx, [bp+4]
        mov     bx, [bp+6]
        mov     ax, [bp+8]
checkNext:
        or      bx, bx
        jz      allIntact
        mov     es, dx
        xor     di, di
        mov     cx, 8
        repe    scasw
        jne     damaged
        inc     dx
        dec     bx
        jmp     checkNext
allIntact:
        xor     dx, dx
damaged:
        mov     ax, dx
        pop     es
        pop     di
        pop     bp
        retn
checkMemory ENDP

        END
