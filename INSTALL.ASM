; INSTALL.ASM - installe TABKEY en memoire (TABKEY) ou l'en retire (TABKEY /U).
;
; Ce segment est place en dernier : il est rendu a DOS apres l'installation.

_TEXT   SEGMENT WORD PUBLIC 'CODE'
_TEXT   ENDS
INIT    SEGMENT PARA PUBLIC 'INIT'
INIT    ENDS
DGROUP  GROUP   _TEXT, INIT

MULTIPLEX       EQU     0E7h
SCAN_END        EQU     2000h           ; DOSKEY 6.22 fait moins de 6 Ko
ANY             EQU     100h            ; octet quelconque dans signature
E_ACUTE         EQU     82h             ; accents en page de code 850
A_GRAVE         EQU     85h

        EXTRN   newInt21:FAR, newInt2F:FAR
        EXTRN   oldInt21:DWORD, oldInt2F:DWORD
        EXTRN   doskeySegment:WORD, doskeyLine:WORD
        EXTRN   doskeyLength:WORD, doskeyCursor:WORD

        PUBLIC  install

INIT    SEGMENT
        ASSUME  CS:DGROUP, DS:DGROUP, ES:NOTHING, SS:NOTHING
residentEnd     LABEL   BYTE            ; tout ce qui suit est libere

; Une routine de DOSKEY qui cite les trois adresses cherchees. On les lit
; dans son code plutot que de les supposer fixes d'une version a l'autre.
signature       DW      8Bh, 36h, ANY, ANY              ; mov si, [curseur]
                DW      3Bh, 36h, ANY, ANY              ; cmp si, [longueur]
                DW      72h, 0Ah                        ; jb
                DW      3Bh, 36h, ANY, ANY              ; cmp si, [...]
                DW      74h, 13h                        ; je
                DW      0FFh, 06h, ANY, ANY             ; inc [longueur]
                DW      8Ah, 84h, ANY, ANY              ; mov al, [si+ligne]
SIGNATURE_SIZE  EQU     ($ - signature) / 2
CURSOR_AT       EQU     2
LENGTH_AT       EQU     6
LINE_AT         EQU     22

foundCursor     DW      0
foundLength     DW      0
foundLine       DW      0

installedMsg    DB      'TABKEY install', E_ACUTE, ' : TAB pour compl', E_ACUTE
                DB      'ter, Maj+TAB pour revenir.', 13, 10, '$'
updatedMsg      DB      'TABKEY ', E_ACUTE, 'tait d', E_ACUTE, 'j', A_GRAVE
                DB      ' en m', E_ACUTE, 'moire.', 13, 10, '$'
removedMsg      DB      'TABKEY retir', E_ACUTE, ' de la m', E_ACUTE, 'moire.'
                DB      13, 10, '$'
noDoskeyMsg     DB      'Chargez DOSKEY avant TABKEY.', 13, 10, '$'
unknownMsg      DB      'TABKEY ne reconna', 8Ch, 't pas cette version de '
                DB      'DOSKEY.', 13, 10, '$'
notLoadedMsg    DB      'TABKEY n', 39, 'est pas en m', E_ACUTE, 'moire.'
                DB      13, 10, '$'
hookedMsg       DB      'Impossible : un programme charg', E_ACUTE
                DB      ' apr', 8Ah, 's TABKEY utilise les m', 88h
                DB      'mes interruptions.', 13, 10, '$'
usageMsg        DB      'Compl', E_ACUTE, 'tion des noms de fichiers avec TAB'
                DB      ', en plus de DOSKEY.', 13, 10, 13, 10
                DB      'TABKEY      Installe (apr', 8Ah, 's DOSKEY)', 13, 10
                DB      'TABKEY /U   Retire de la m', E_ACUTE, 'moire', 13, 10
                DB      '$'

install PROC    NEAR
        cld
        mov     si, 81h                 ; ligne de commande, dans le PSP
skipBlanks:
        lodsb
        cmp     al, ' '
        je      skipBlanks
        cmp     al, 9
        je      skipBlanks
        cmp     al, 13
        je      doInstall
        cmp     al, '/'
        jne     usage
        lodsb
        and     al, 0DFh                ; en majuscule
        cmp     al, 'U'
        jne     usage
        jmp     uninstall
usage:  mov     dx, OFFSET DGROUP:usageMsg
        jmp     quitError

doInstall:
        mov     ax, 4800h               ; DOSKEY est-il la ? ES = son segment
        int     2Fh
        or      al, al
        jnz     doskeyHere
        mov     dx, OFFSET DGROUP:noDoskeyMsg
        jmp     quitError
doskeyHere:
        call    findDoskeyData
        jnc     doskeyKnown
        mov     dx, OFFSET DGROUP:unknownMsg
        jmp     quitError

doskeyKnown:
        push    es
        call    findResident
        pop     bx                      ; BX = segment de DOSKEY
        jne     firstTime

        call    setDoskeyData           ; DOSKEY a pu etre recharge ailleurs
        mov     dx, OFFSET DGROUP:updatedMsg
        jmp     quitOk

firstTime:
        push    cs
        pop     es
        call    setDoskeyData

        mov     ax, 3521h
        int     21h
        mov     WORD PTR oldInt21, bx
        mov     WORD PTR oldInt21+2, es
        mov     ax, 352Fh
        int     21h
        mov     WORD PTR oldInt2F, bx
        mov     WORD PTR oldInt2F+2, es

        mov     dx, OFFSET DGROUP:newInt2F
        mov     ax, 252Fh
        int     21h
        mov     dx, OFFSET DGROUP:newInt21
        mov     ax, 2521h
        int     21h

        mov     es, ds:[2Ch]            ; l'environnement ne sert plus
        mov     ah, 49h
        int     21h

        mov     dx, OFFSET DGROUP:installedMsg
        mov     ah, 9
        int     21h

        mov     bx, 19                  ; un resident garde ses fichiers ouverts :
closeFiles:                             ; on ferme les 20 possibles
        mov     ah, 3Eh
        int     21h
        dec     bx
        jns     closeFiles

        mov     dx, OFFSET DGROUP:residentEnd + 15
        mov     cl, 4
        shr     dx, cl                  ; en paragraphes, PSP compris
        mov     ax, 3100h               ; termine et reste resident
        int     21h
install ENDP

uninstall PROC  NEAR
        call    findResident
        je      isLoaded
        mov     dx, OFFSET DGROUP:notLoadedMsg
        jmp     quitError
isLoaded:
        mov     bp, es                  ; BP = segment du TABKEY resident

; Les deux vecteurs doivent encore pointer sur lui
        mov     ax, 3521h
        int     21h
        mov     ax, es
        cmp     ax, bp
        jne     hooked
        cmp     bx, OFFSET DGROUP:newInt21
        jne     hooked
        mov     ax, 352Fh
        int     21h
        mov     ax, es
        cmp     ax, bp
        jne     hooked
        cmp     bx, OFFSET DGROUP:newInt2F
        jne     hooked

        push    ds
        lds     dx, es:oldInt21
        mov     ax, 2521h
        int     21h
        lds     dx, es:oldInt2F
        mov     ax, 252Fh
        int     21h
        pop     ds
        mov     ah, 49h                 ; libere son bloc memoire (ES)
        int     21h
        mov     dx, OFFSET DGROUP:removedMsg
        jmp     quitOk
hooked: mov     dx, OFFSET DGROUP:hookedMsg
        jmp     quitError
uninstall ENDP

; Un TABKEY est-il resident ? Sortie : ZF = 1 si oui, ES = son segment.
findResident PROC NEAR
        mov     ax, MULTIPLEX SHL 8
        mov     bx, 'TK'
        int     2Fh
        cmp     ax, 'KT'
        ret
findResident ENDP

; Donne au TABKEY du segment ES les adresses trouvees dans DOSKEY (BX).
setDoskeyData PROC NEAR
        mov     es:doskeySegment, bx
        mov     ax, foundCursor
        mov     es:doskeyCursor, ax
        mov     ax, foundLength
        mov     es:doskeyLength, ax
        mov     ax, foundLine
        mov     es:doskeyLine, ax
        ret
setDoskeyData ENDP

; Cherche signature dans le segment ES. Sortie : retenue = 1 si absente.
findDoskeyData PROC NEAR
        mov     di, 100h
tryHere:
        xor     bx, bx
compareByte:
        mov     si, bx
        shl     si, 1
        mov     ax, signature[si]
        cmp     ax, ANY
        je      sameByte
        cmp     al, es:[di+bx]
        jne     tryNext
sameByte:
        inc     bx
        cmp     bx, SIGNATURE_SIZE
        jb      compareByte

        mov     ax, es:[di+CURSOR_AT]
        mov     foundCursor, ax
        mov     ax, es:[di+LENGTH_AT]
        mov     foundLength, ax
        mov     ax, es:[di+LINE_AT]
        mov     foundLine, ax
        clc
        ret
tryNext:
        inc     di
        cmp     di, SCAN_END
        jb      tryHere
        stc
        ret
findDoskeyData ENDP

quitOk: mov     ah, 9
        int     21h
        mov     ax, 4C00h
        int     21h
quitError:
        mov     ah, 9
        int     21h
        mov     ax, 4C01h
        int     21h
INIT    ENDS

        END
