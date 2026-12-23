; ============================================================================
; CHAT_M2.ASM - Chat bidireccional PC1 <-> PC2 en Intel 8255A Modo 2 (MASM 5.0)
;   - CTRL = 0C0h -> Grupo A en Modo 2 (Bus bidireccional en PA, 300h)
;   - PC7 (80h) = OBF_A# (1 = listo para transmitir otro byte)
;   - PC5 (20h) = IBF_A  (1 = llego un byte desde la otra PC)
; ============================================================================

.MODEL SMALL
.STACK 100h

.DATA
    msg_hdr DB '=== Intel 8255A MODO 2 (Bidireccional en PA, 300h) ===', 0Dh, 0Ah
            DB 'Escribe aqui para enviar a la otra PC (ESC para salir):', 0Dh, 0Ah, 0Dh, 0Ah, '$'

.CODE
START:
    MOV AX, @DATA
    MOV DS, AX

    MOV AX, 0003h
    INT 10h

    ; Modo 2 en Grupo A: CTRL = 11000000b (0C0h)
    MOV DX, 0303h
    MOV AL, 0C0h
    OUT DX, AL

    MOV AH, 09h
    LEA DX, msg_hdr
    INT 21h

MAIN_LOOP:
    ; 1) Revisar si llego un byte (PC5 = IBF_A)
    MOV DX, 0302h
    IN  AL, DX
    TEST AL, 20h
    JZ  CHECK_KEY

    ; Leer byte desde PA (baja IBF_A y dispara ACK# hacia la otra PC)
    MOV DX, 0300h
    IN  AL, DX
    MOV DL, AL
    MOV AH, 02h
    INT 21h
    CMP AL, 0Dh
    JNE CHECK_KEY
    MOV DL, 0Ah
    MOV AH, 02h
    INT 21h

CHECK_KEY:
    MOV AH, 01h
    INT 16h
    JZ  WAIT_TICK

    XOR AH, AH
    INT 16h
    CMP AL, 1Bh
    JE  EXIT_DOS

    MOV BL, AL
WAIT_OBF:
    ; Esperar a que OBF_A# (PC7) vuelva a 1 (ACK# recibido de la otra PC)
    MOV DX, 0302h
    IN  AL, DX
    TEST AL, 80h
    JZ  WAIT_OBF

    ; Enviar byte por PA (baja OBF_A# y dispara STB# en la otra PC)
    MOV AL, BL
    MOV DX, 0300h
    OUT DX, AL

    ; Eco local
    MOV DL, BL
    MOV AH, 02h
    INT 21h
    CMP BL, 0Dh
    JNE MAIN_LOOP
    MOV DL, 0Ah
    MOV AH, 02h
    INT 21h
    JMP MAIN_LOOP

WAIT_TICK:
    HLT
    JMP MAIN_LOOP

EXIT_DOS:
    MOV AX, 4C00h
    INT 21h

END START
