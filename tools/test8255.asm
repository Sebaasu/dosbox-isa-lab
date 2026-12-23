; ============================================================================
; TEST8255.ASM - Prueba del Intel 8255A virtual en DOSBox ISA Lab (MASM 5.0)
; Base I/O: 300h (PA=300h, PB=301h, PC=302h, CTRL=303h)
;
; Ensamblado en MASM 5.0:
;   MASM TEST8255.ASM;
;   LINK TEST8255.OBJ;
;   TEST8255.EXE
; ============================================================================

.MODEL SMALL
.STACK 100h

PPI_PA   EQU 300h
PPI_PB   EQU 301h
PPI_PC   EQU 302h
PPI_CTRL EQU 303h

.DATA
    msg_intro  DB '=== Prueba Intel 8255A Virtual (300h..303h) ===', 0Dh, 0Ah, '$'
    msg_m0     DB '1) Modo 0: PA=OUT (0AAh, 055h), PC=OUT, PB=IN -> PB=', '$'
    msg_bsr    DB 0Dh, 0Ah, '2) BSR: Set PC0 y PC7, luego Reset PC0', 0Dh, 0Ah, '$'
    msg_m1     DB '3) Modo 1 Salida en PA: enviando 042h (esperando ACK# por TCP: ack A)...', 0Dh, 0Ah, '$'
    msg_ack    DB '   ACK# recibido (OBF#=1)! Prueba completada.', 0Dh, 0Ah, '$'
    hex_digits DB '0123456789ABCDEF'

.CODE
START:
    MOV AX, @DATA
    MOV DS, AX

    LEA DX, msg_intro
    MOV AH, 09h
    INT 21h

    ; --- 1) Modo 0: PA=OUT, PC_HI=OUT, PB=IN, PC_LO=OUT => CTRL = 10000010b (82h) ---
    MOV DX, PPI_CTRL
    MOV AL, 82h
    OUT DX, AL

    MOV DX, PPI_PA
    MOV AL, 0AAh
    OUT DX, AL
    MOV AL, 055h
    OUT DX, AL

    LEA DX, msg_m0
    MOV AH, 09h
    INT 21h

    MOV DX, PPI_PB
    IN  AL, DX
    CALL PRINT_HEX_BYTE

    ; --- 2) BSR en Puerto C (bit 7 = 0) ---
    LEA DX, msg_bsr
    MOV AH, 09h
    INT 21h

    MOV DX, PPI_CTRL
    MOV AL, 01h        ; Set PC0   (0000_000_1)
    OUT DX, AL
    MOV AL, 0Fh        ; Set PC7   (0000_111_1)
    OUT DX, AL
    MOV AL, 00h        ; Reset PC0 (0000_000_0)
    OUT DX, AL

    ; --- 3) Modo 1 Salida en PA: CTRL = 10100000b (0A0h) ---
    LEA DX, msg_m1
    MOV AH, 09h
    INT 21h

    MOV DX, PPI_CTRL
    MOV AL, 0A0h
    OUT DX, AL

    MOV DX, PPI_PA
    MOV AL, 42h        ; Dato hacia el periferico externo (baja OBF_A# en PC7)
    OUT DX, AL

WAIT_ACK:
    MOV DX, PPI_PC
    IN  AL, DX
    TEST AL, 80h       ; PC7 = OBF_A# (vuelve a 1 cuando llega 'ack A')
    JZ  WAIT_ACK

    LEA DX, msg_ack
    MOV AH, 09h
    INT 21h

    MOV AX, 4C00h
    INT 21h

; Imprime AL como dos digitos hexadecimales seguidos de 'h'
PRINT_HEX_BYTE PROC
    PUSH AX
    PUSH BX
    PUSH DX

    MOV BL, AL
    SHR AL, 1
    SHR AL, 1
    SHR AL, 1
    SHR AL, 1
    AND AL, 0Fh
    LEA BX, hex_digits
    XLAT
    MOV DL, AL
    MOV AH, 02h
    INT 21h

    POP DX
    POP BX
    POP AX
    PUSH AX
    PUSH BX
    PUSH DX

    AND AL, 0Fh
    LEA BX, hex_digits
    XLAT
    MOV DL, AL
    MOV AH, 02h
    INT 21h

    MOV DL, 'h'
    MOV AH, 02h
    INT 21h

    POP DX
    POP BX
    POP AX
    RET
PRINT_HEX_BYTE ENDP

END START
