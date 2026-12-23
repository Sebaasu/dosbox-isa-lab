; ============================================================================
; DEMO8255.ASM - Demo interactiva del Intel 8255A (Modo 0) para MASM 5.0
;   - PA (300h): SALIDA  -> Presiona teclas 0..7 en DOSBox para encender/apagar bits
;   - PB (301h): ENTRADA -> Muestra en tiempo real los 8 bits que llegan por TCP
;   - ESC o Q  : Salir
;
; Ensamblado en MASM 5.0:
;   MASM DEMO8255.ASM;
;   LINK DEMO8255.OBJ;
;   DEMO8255.EXE
; ============================================================================

.MODEL SMALL
.STACK 100h

.DATA
    pa_val  DB 0
    cur_pb  DB 0
    last_pa DB 0FFh
    last_pb DB 0FFh
    hex_tab DB '0123456789ABCDEF'
    msg_hdr DB '=== Intel 8255A Virtual (300h) - Modo 0 ===', 0Dh, 0Ah
            DB 'En DOSBox: teclas [0..7] encienden/apagan bits de PA (Salida)', 0Dh, 0Ah
            DB 'En Terminal: escribe 0..7 o 0xAA para cambiar PB (Entrada)', 0Dh, 0Ah
            DB 'Presiona [ESC] o [Q] para salir.', 0Dh, 0Ah, '$'
    msg_pa  DB 'PA (OUT): $'
    msg_pb  DB 'PB (IN) : $'

.CODE
START:
    MOV AX, @DATA
    MOV DS, AX

    ; Limpiar pantalla (modo texto 80x25)
    MOV AX, 0003h
    INT 10h

    ; Configurar 8255A en 300h: Modo 0 (PA=OUT, PB=IN, PC=OUT -> 82h)
    MOV DX, 0303h
    MOV AL, 82h
    OUT DX, AL

    ; Inicializar PA = 0
    MOV DX, 0300h
    XOR AL, AL
    OUT DX, AL

    ; Imprimir encabezado
    MOV AH, 09h
    LEA DX, msg_hdr
    INT 21h

MAIN_LOOP:
    ; Leer Puerto B (Entrada)
    MOV DX, 0301h
    IN  AL, DX
    MOV cur_pb, AL

    ; Redibujar solo si cambio PA o PB
    CMP AL, last_pb
    JNE REDRAW
    MOV AL, pa_val
    CMP AL, last_pa
    JE  CHECK_KEY

REDRAW:
    MOV AL, pa_val
    MOV last_pa, AL
    MOV AL, cur_pb
    MOV last_pb, AL

    ; Mostrar PA en fila 5
    MOV AH, 02h
    XOR BH, BH
    MOV DX, 0500h
    INT 10h
    MOV AH, 09h
    LEA DX, msg_pa
    INT 21h
    MOV AL, pa_val
    CALL PRINT_BIN_HEX

    ; Mostrar PB en fila 7
    MOV AH, 02h
    XOR BH, BH
    MOV DX, 0700h
    INT 10h
    MOV AH, 09h
    LEA DX, msg_pb
    INT 21h
    MOV AL, cur_pb
    CALL PRINT_BIN_HEX

CHECK_KEY:
    MOV AH, 01h
    INT 16h
    JZ  WAIT_TICK

    XOR AH, AH
    INT 16h
    CMP AL, 1Bh       ; ESC
    JE  EXIT_DOS
    CMP AL, 'q'
    JE  EXIT_DOS
    CMP AL, 'Q'
    JE  EXIT_DOS
    CMP AL, '0'
    JB  WAIT_TICK
    CMP AL, '7'
    JA  WAIT_TICK

    SUB AL, '0'
    MOV CL, AL
    MOV BL, 1
    SHL BL, CL
    XOR pa_val, BL
    MOV AL, pa_val
    MOV DX, 0300h
    OUT DX, AL
    JMP MAIN_LOOP

WAIT_TICK:
    HLT
    JMP MAIN_LOOP

EXIT_DOS:
    MOV AX, 4C00h
    INT 21h

; Imprime AL como "BBBBBBBB (XXh)"
PRINT_BIN_HEX PROC
    PUSH AX
    PUSH BX
    PUSH CX
    PUSH DX
    PUSH AX           ; Guardar valor original para hex

    MOV BL, AL
    MOV CX, 8
PBH_BIT:
    SHL BL, 1
    MOV DL, '0'
    JNC PBH_ZERO
    MOV DL, '1'
PBH_ZERO:
    MOV AH, 02h
    INT 21h
    LOOP PBH_BIT

    MOV AH, 02h
    MOV DL, ' '
    INT 21h
    MOV DL, '('
    INT 21h

    POP AX
    PUSH AX
    MOV CL, 4
    SHR AL, CL
    AND AL, 0Fh
    LEA BX, hex_tab
    XLAT
    MOV DL, AL
    MOV AH, 02h
    INT 21h

    POP AX
    AND AL, 0Fh
    LEA BX, hex_tab
    XLAT
    MOV DL, AL
    MOV AH, 02h
    INT 21h

    MOV DL, 'h'
    INT 21h
    MOV DL, ')'
    INT 21h

    POP DX
    POP CX
    POP BX
    POP AX
    RET
PRINT_BIN_HEX ENDP

END START
