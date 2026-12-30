; TABKEY.ASM - partie residente : l'intermediaire entre DOSKEY et DOS.
;
; DOSKEY lit le clavier par INT 21h : fonction 0Bh (une touche est-elle
; prete ?) puis 08h (lire la touche). On detourne ces deux fonctions,
; uniquement quand c'est DOSKEY qui appelle : DS contient alors son segment.
;
; Convention d'appel C : arguments sur la pile, resultat dans AX,
; BP, SI, DI et DS preserves.

; L'ordre de ces declarations fixe l'ordre en memoire. INIT est le dernier :
; il ne sert qu'a l'installation et n'est pas garde en memoire.
_TEXT   SEGMENT WORD PUBLIC 'CODE'
_TEXT   ENDS
_DATA   SEGMENT WORD PUBLIC 'DATA'
_DATA   ENDS
CONST   SEGMENT WORD PUBLIC 'CONST'
CONST   ENDS
_BSS    SEGMENT WORD PUBLIC 'BSS'
_BSS    ENDS
INIT    SEGMENT PARA PUBLIC 'INIT'
INIT    ENDS

DGROUP  GROUP   _TEXT, _DATA, CONST, _BSS, INIT

TAB_KEY         EQU     9
SHIFT_TAB       EQU     0Fh             ; code etendu, precede d'un 0
NO_KEY          EQU     0FFh            ; code etendu inconnu : DOSKEY l'ignore
MULTIPLEX       EQU     0E7h            ; notre numero pour INT 2Fh
LINE_SIZE       EQU     128
STACK_SIZE      EQU     512

        EXTRN   install:NEAR            ; INSTALL.ASM
        EXTRN   _completeWord:NEAR      ; COMPLETE.C
        EXTRN   _keys:BYTE, _keyCount:WORD, _cycling:WORD

        PUBLIC  newInt21, newInt2F, oldInt21, oldInt2F
        PUBLIC  doskeySegment, doskeyLine, doskeyLength, doskeyCursor
        PUBLIC  _line, _lineLength, _cursor, _foundName, _foundAttribute
        PUBLIC  _findFirst, _findNext, _beep, _isPhantomDrive

_DATA   SEGMENT
; Notre pile. La marque, dessous, permet au banc de test de voir si elle
; deborde et de mesurer ce qui sert vraiment.
                DB      'TKSTACK', 0
                DW      STACK_SIZE
                DB      STACK_SIZE DUP (0)
stackTop        LABEL   WORD

oldInt21        DD      0
oldInt2F        DD      0
oldInt23        DD      0
oldInt24        DD      0
oldDta          DD      0

doskeySegment   DW      0               ; remplis par INSTALL.ASM
doskeyLine      DW      0
doskeyLength    DW      0
doskeyCursor    DW      0

nextKey         DW      0               ; prochaine touche de keys[] a donner
extendedKey     DB      0               ; 1 : la touche precedente etait 0
ignoreNext      DB      0               ; 1 : il reste un NO_KEY a donner

; Ces tampons sont dans _DATA et non dans _BSS : LINK place _BSS a la fin
; du .COM, donc apres INIT, dans la memoire rendue a DOS.
_line           DB      LINE_SIZE DUP (0)
_lineLength     DW      0
_cursor         DW      0

dta             DB      21 DUP (0)      ; resultat de FindFirst / FindNext
_foundAttribute DB      0
                DB      8 DUP (0)       ; heure, date, taille
_foundName      DB      13 DUP (0)
                EVEN
callerSP        DW      0
callerSS        DW      0
_DATA   ENDS


_TEXT   SEGMENT
        ASSUME  CS:DGROUP, DS:NOTHING, ES:NOTHING, SS:NOTHING
        ORG     100h
start:  jmp     install

; ----------------------------------------------------------------------
; INT 21h
; ----------------------------------------------------------------------
newInt21 PROC   FAR
        cmp     ah, 08h
        je      checkCaller
        cmp     ah, 0Bh
        je      checkCaller
passOn: jmp     cs:oldInt21

checkCaller:
        push    ax
        mov     ax, ds
        cmp     ax, cs:doskeySegment
        pop     ax
        jne     passOn

        cmp     ah, 08h
        je      readKey

; Fonction 0Bh : AL = 0FFh si une touche attend
        cmp     cs:ignoreNext, 0
        jne     keyReady
        cmp     cs:_keyCount, 0
        je      passOn
keyReady:
        mov     al, 0FFh
        iret

; Fonction 08h : AL = touche. D'abord les notres, ensuite le vrai clavier.
readKey:
        cmp     cs:ignoreNext, 0
        je      noIgnore
        mov     cs:ignoreNext, 0
        mov     al, NO_KEY
        iret
noIgnore:
        cmp     cs:_keyCount, 0
        je      realKey
        call    takeKey
        iret

realKey:
        pushf
        call    cs:oldInt21

        cmp     cs:extendedKey, 0
        jne     secondHalf
        cmp     al, 0
        je      firstHalf
        cmp     al, TAB_KEY
        je      tabPressed
        mov     cs:_cycling, 0          ; autre touche : on oublie le nom
        iret

firstHalf:
        mov     cs:extendedKey, 1
        iret

secondHalf:
        mov     cs:extendedKey, 0
        cmp     al, SHIFT_TAB
        je      shiftTabPressed
        mov     cs:_cycling, 0
        iret

; DOSKEY a deja recu le 0 : on finit par une touche qu'il ignore, et il
; lira les notres ensuite.
shiftTabPressed:
        push    ax
        mov     ax, -1
        call    runCompletion
        pop     ax
        mov     al, NO_KEY
        iret

tabPressed:
        push    ax
        mov     ax, 1
        call    runCompletion
        pop     ax
        cmp     cs:_keyCount, 0
        je      nothingTyped
        call    takeKey
        iret
nothingTyped:                           ; il faut rendre une touche : 0, NO_KEY
        mov     cs:ignoreNext, 1
        mov     al, 0
        iret
newInt21 ENDP

; Retire une touche de keys[]. Sortie : AL.
takeKey PROC    NEAR
        push    bx
        mov     bx, cs:nextKey
        mov     al, cs:_keys[bx]
        inc     bx
        cmp     bx, cs:_keyCount
        jb      moreKeys
        mov     cs:_keyCount, 0
        xor     bx, bx
moreKeys:
        mov     cs:nextKey, bx
        pop     bx
        ret
takeKey ENDP

; Appelle completeWord(AX) sur notre pile, avec notre DTA, sans que
; Ctrl+C ni un lecteur vide ne puissent nous interrompre.
runCompletion PROC NEAR
        push    bx
        push    cx
        push    dx
        push    si
        push    di
        push    bp
        push    ds
        push    es
        cld

        mov     dx, ax                  ; DX = sens (1 ou -1)
        mov     ax, cs
        cli
        mov     cs:callerSS, ss
        mov     cs:callerSP, sp
        mov     ss, ax
        mov     sp, OFFSET DGROUP:stackTop
        sti
        push    dx                      ; argument de completeWord

; Recopie la ligne de DOSKEY (DS = son segment)
        mov     es, ax
        ASSUME  ES:DGROUP
        mov     bx, cs:doskeyCursor
        mov     ax, [bx]
        mov     es:_cursor, ax
        mov     bx, cs:doskeyLength
        mov     cx, [bx]
        mov     es:_lineLength, cx
        mov     si, cs:doskeyLine
        mov     di, OFFSET DGROUP:_line
        cmp     cx, LINE_SIZE
        jbe     sizeOk
        mov     cx, LINE_SIZE
sizeOk: rep     movsb

        push    cs
        pop     ds
        ASSUME  DS:DGROUP

        mov     ah, 2Fh                 ; sauve la DTA, INT 23h et INT 24h
        int     21h
        mov     WORD PTR oldDta, bx
        mov     WORD PTR oldDta+2, es
        mov     ax, 3523h
        int     21h
        mov     WORD PTR oldInt23, bx
        mov     WORD PTR oldInt23+2, es
        mov     ax, 3524h
        int     21h
        mov     WORD PTR oldInt24, bx
        mov     WORD PTR oldInt24+2, es

        mov     dx, OFFSET DGROUP:dta
        mov     ah, 1Ah
        int     21h
        mov     dx, OFFSET DGROUP:ignoreCtrlC
        mov     ax, 2523h
        int     21h
        mov     dx, OFFSET DGROUP:failError
        mov     ax, 2524h
        int     21h

        push    ds                      ; le C attend ES = DS
        pop     es
        call    _completeWord           ; l'argument est deja sur la pile

        push    ds
        lds     dx, oldInt24
        mov     ax, 2524h
        int     21h
        pop     ds
        push    ds
        lds     dx, oldInt23
        mov     ax, 2523h
        int     21h
        pop     ds
        lds     dx, oldDta
        mov     ah, 1Ah
        int     21h

        cli
        mov     ss, cs:callerSS
        mov     sp, cs:callerSP
        sti
        ASSUME  DS:NOTHING, ES:NOTHING
        pop     es
        pop     ds
        pop     bp
        pop     di
        pop     si
        pop     dx
        pop     cx
        pop     bx
        ret
runCompletion ENDP

ignoreCtrlC PROC FAR                    ; INT 23h : on continue
        iret
ignoreCtrlC ENDP

failError PROC  FAR                     ; INT 24h : AL = 3, echec de la fonction
        mov     al, 3
        iret
failError ENDP

; ----------------------------------------------------------------------
; INT 2Fh : permet a TABKEY de savoir s'il est deja en memoire, et le
; previent quand DOSKEY commence une nouvelle ligne (4810h).
; ----------------------------------------------------------------------
newInt2F PROC   FAR
        cmp     ax, 4810h
        je      newLine
        cmp     ax, MULTIPLEX SHL 8
        jne     notForUs
        cmp     bx, 'TK'
        jne     notForUs
        mov     ax, 'KT'
        push    cs
        pop     es
        iret
notForUs:
        jmp     cs:oldInt2F

; Un Ctrl+C a pu interrompre la ligne precedente : on oublie ses touches,
; sinon elles seraient tapees sur celle-ci.
newLine:
        mov     cs:_keyCount, 0
        mov     cs:nextKey, 0
        mov     cs:_cycling, 0
        mov     cs:extendedKey, 0
        mov     cs:ignoreNext, 0
        jmp     cs:oldInt2F
newInt2F ENDP

; ----------------------------------------------------------------------
; Fonctions appelees par COMPLETE.C
; ----------------------------------------------------------------------
        ASSUME  DS:DGROUP

; int findFirst(char *pattern);
_findFirst PROC NEAR
        push    bp
        mov     bp, sp
        mov     dx, [bp+4]
        mov     cx, 10h                 ; fichiers normaux et repertoires
        mov     ah, 4Eh
        int     21h
        pop     bp
        jmp     SHORT foundOrNot
_findFirst ENDP

; int findNext(void);
_findNext PROC  NEAR
        mov     ah, 4Fh
        int     21h
foundOrNot::                           ; "::" : visible hors de la PROC
        mov     ax, 0                   ; MOV ne touche pas a la retenue
        jc      notFound
        inc     ax
notFound:
        ret
_findNext ENDP

; int isPhantomDrive(char letter);
; Avec un seul lecteur de disquettes, A: et B: sont le meme. Renvoie 1 si
; y acceder ferait afficher "Inserez la disquette dans le lecteur B:".
_isPhantomDrive PROC NEAR
        push    bp
        mov     bp, sp
        mov     bl, [bp+4]
        and     bl, 1Fh                 ; 'A' ou 'a' devient 1
        mov     ax, 440Eh
        int     21h
        pop     bp
        jc      notPhantom              ; lecteur inconnu
        cmp     al, 0                   ; lecteur a une seule lettre
        je      notPhantom
        cmp     al, bl                  ; lettre active en ce moment
        je      notPhantom
        mov     ax, 1
        ret
notPhantom:
        xor     ax, ax
        ret
_isPhantomDrive ENDP

; void beep(void);
_beep   PROC    NEAR
        push    bp
        mov     ax, 0E07h
        xor     bx, bx
        int     10h
        pop     bp
        ret
_beep   ENDP
_TEXT   ENDS

        END     start
