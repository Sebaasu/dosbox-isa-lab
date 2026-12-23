; ============================================================================
; DISP4_8255.ASM - 4 Displays 7-Segmentos Multiplexados con 1 solo puerto (PA)
; Intel 8255A en 300h (Modo 0, PA=Salida) - Sintaxis MASM 5.0
;
; Cableado en Proteus desde DOSBOX_8255 (PA0..PA5):
;   PA0..PA3 -> Entradas BCD (A,B,C,D) del 74LS47 (anodo comun) o 74LS48/CD4511 (catodo comun)
;   PA4..PA5 -> Entradas de seleccion (A,B) de un 74LS139 / 74LS138 (decodificador 2-a-4)
;               Salidas Y0..Y3 -> pines comunes de los 4 displays (7SEG-MPX4-CA / CC)
;
; Byte escrito en PA (300h):
;   Bit 7..6: 00
;   Bit 5..4: indice del display (00=D0, 01=D1, 10=D2, 11=D3)
;   Bit 3..0: valor BCD del digito (0..9)
;
; Teclas en DOSBox:
;   [ESPACIO]: incrementar contador (0000..9999)
;   [ESC]    : salir
; ============================================================================

.MODEL SMALL
.STACK 100h

.DATA
    ; 4 digitos iniciales: "1234"
    digitos DB 1, 2, 3, 4
    msg     DB 'Multiplexando 4 displays en PA (300h): PA0..3=BCD, PA4..5=SEL', 0Dh, 0Ah
            DB 'Presiona [ESPACIO] para incrementar | [ESC] para salir.', 0Dh, 0Ah, '$'

.CODE
START:
    MOV AX, @DATA
    MOV DS, AX

    ; Configurar 8255A en 300h: Modo 0, todos salidas (CTRL = 80h)
    MOV DX, 0303h
    MOV AL, 80h
    OUT DX, AL

    MOV AH, 09h
    LEA DX, msg
    INT 21h

MAIN_LOOP:
    XOR SI, SI          ; SI = indice de display (0..3)

SCAN_LOOP:
    MOV AL, [digitos + SI]  ; AL = BCD (0..9) en nibble bajo
    MOV BX, SI
    MOV CL, 4
    SHL BL, CL              ; BL = (SI << 4) en bits 5..4
    OR  AL, BL              ; AL = [00 | SEL1 SEL0 | BCD3..BCD0]

    MOV DX, 0300h
    OUT DX, AL

    ; Pequeno retardo para que Proteus muestre estable cada digito (~5-10 ms)
    MOV CX, 2500
DELAY_LOOP:
    NOP
    LOOP DELAY_LOOP

    INC SI
    CMP SI, 4
    JB  SCAN_LOOP

    ; Revisar teclado sin bloquear
    MOV AH, 01h
    INT 16h
    JZ  MAIN_LOOP

    XOR AH, AH
    INT 16h
    CMP AL, 1Bh         ; ESC
    JE  EXIT_DOS
    CMP AL, ' '         ; ESPACIO -> incrementar numero 0000..9999
    JNE MAIN_LOOP

    CALL INC_COUNTER
    JMP MAIN_LOOP

EXIT_DOS:
    MOV AX, 4C00h
    INT 21h

; Incrementa los 4 digitos BCD [0..3] (digitos[3] = unidades)
INC_COUNTER PROC
    MOV SI, 3
INC_NEXT:
    INC BYTE PTR [digitos + SI]
    CMP BYTE PTR [digitos + SI], 10
    JB  INC_DONE
    MOV BYTE PTR [digitos + SI], 0
    DEC SI
    JNS INC_NEXT
INC_DONE:
    RET
INC_COUNTER ENDP

END START
