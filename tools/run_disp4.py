#!/usr/bin/env python3
"""
Lanzador todo-en-uno para probar 4 displays de 7 segmentos multiplexados
usando UN SOLO PUERTO (PA en 300h) del Intel 8255A hacia Proteus.

Pinout en DOSBOX_8255_DB25 -> Proteus:
  PA0..PA3 (pines 1..4) -> A, B, C, D de un 74LS48 (catodo comun) o 74LS47 (anodo comun)
  PA4..PA5 (pines 5..6) -> A, B de un 74LS139 (decodificador 2-a-4, salidas activas en bajo)
                           Salidas Y0..Y3 -> pines comunes 1..4 de 7SEG-MPX4-CC
"""

import os
import struct
import subprocess
import sys

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
DOSBOX_BIN = os.path.abspath(os.path.join(TOOLS_DIR, "..", "src", "dosbox"))
COM_PATH = os.path.join(TOOLS_DIR, "DISP4.COM")


class MiniAsm16:
    def __init__(self, org: int = 0x100):
        self.org = org
        self.buf = bytearray()
        self.labels: dict[str, int] = {}
        self.fixups: list[tuple[int, str, str]] = []

    def pc(self) -> int:
        return self.org + len(self.buf)

    def label(self, name: str) -> None:
        self.labels[name] = self.pc()

    def emit(self, *bs: int) -> None:
        self.buf.extend(bs)

    def db(self, data: bytes) -> None:
        self.buf.extend(data)

    def mov_r16_label(self, opcode: int, name: str) -> None:
        self.emit(opcode)
        self.fixups.append((len(self.buf), "abs16", name))
        self.buf.extend(b"\x00\x00")

    def call(self, name: str) -> None:
        self.emit(0xE8)
        self.fixups.append((len(self.buf), "rel16", name))
        self.buf.extend(b"\x00\x00")

    def jmp(self, name: str) -> None:
        self.emit(0xE9)
        self.fixups.append((len(self.buf), "rel16", name))
        self.buf.extend(b"\x00\x00")

    def jcc8(self, opcode: int, name: str) -> None:
        self.emit(opcode)
        self.fixups.append((len(self.buf), "rel8", name))
        self.buf.append(0)

    def ref16(self, prefix: bytes, name: str) -> None:
        self.buf.extend(prefix)
        self.fixups.append((len(self.buf), "abs16", name))
        self.buf.extend(b"\x00\x00")

    def build(self) -> bytes:
        for pos, kind, name in self.fixups:
            target = self.labels[name]
            if kind == "abs16":
                self.buf[pos : pos + 2] = struct.pack("<H", target)
            elif kind == "rel16":
                next_pc = self.org + pos + 2
                self.buf[pos : pos + 2] = struct.pack("<h", target - next_pc)
            elif kind == "rel8":
                next_pc = self.org + pos + 1
                delta = target - next_pc
                if not (-128 <= delta <= 127):
                    raise ValueError(f"rel8 out of range for {name}: {delta}")
                self.buf[pos] = delta & 0xFF
        return bytes(self.buf)


def build_disp4_com() -> bytes:
    a = MiniAsm16(0x100)

    # Clear screen: MOV AX, 0003h; INT 10h
    a.emit(0xB8, 0x03, 0x00, 0xCD, 0x10)

    # 8255A CTRL = 80h (Mode 0, PA=OUT, PB=OUT, PC=OUT) at 303h
    a.emit(0xBA, 0x03, 0x03, 0xB0, 0x80, 0xEE)

    # Print header
    a.emit(0xB4, 0x09)
    a.mov_r16_label(0xBA, "msg_hdr")
    a.emit(0xCD, 0x21)

    a.call("draw_num")

    # --- MAIN_LOOP: scan 4 digits ---
    a.label("main_loop")
    a.emit(0x31, 0xF6)                          # XOR SI, SI (0..3)

    a.label("scan_loop")
    # AL = [digits + SI]
    a.ref16(b"\x8A\x84", "digits")              # MOV AL, [SI + digits]
    # BL = SI << 4
    a.emit(0x89, 0xF3, 0xB1, 0x04, 0xD2, 0xE3)  # MOV BX, SI; MOV CL, 4; SHL BL, CL
    a.emit(0x08, 0xD8)                          # OR AL, BL
    # OUT 300h, AL
    a.emit(0xBA, 0x00, 0x03, 0xEE)

    # Delay loop: CX = [delay_cnt]
    a.ref16(b"\x8B\x0E", "delay_cnt")           # MOV CX, [delay_cnt]
    a.label("delay_loop")
    a.emit(0x90)                                # NOP
    a.jcc8(0xE2, "delay_loop")                  # LOOP delay_loop

    # INC SI; CMP SI, 4; JB scan_loop
    a.emit(0x46, 0x83, 0xFE, 0x04)
    a.jcc8(0x72, "scan_loop")

    # Non-blocking keyboard check
    a.emit(0xB4, 0x01, 0xCD, 0x16)
    a.jcc8(0x74, "main_loop")

    a.emit(0x30, 0xE4, 0xCD, 0x16)              # XOR AH, AH; INT 16h
    a.emit(0x3C, 0x1B)                          # ESC
    a.jcc8(0x74, "exit_dos")

    a.emit(0x3C, ord(" "))                      # SPACE -> increment counter
    a.jcc8(0x74, "do_inc")

    a.emit(0x3C, ord("+"))                      # '+' -> faster scan (delay /= 2)
    a.jcc8(0x74, "do_fast")

    a.emit(0x3C, ord("-"))                      # '-' -> slower scan (delay *= 2)
    a.jcc8(0x74, "do_slow")

    a.emit(0x3C, ord("0"))
    a.jcc8(0x72, "main_loop")
    a.emit(0x3C, ord("9"))
    a.jcc8(0x77, "main_loop")

    # Shift digits left and insert new digit (AL - '0') at digits[3]
    a.emit(0x2C, ord("0"))                      # SUB AL, '0'
    a.emit(0x88, 0xC3)                          # MOV BL, AL
    a.ref16(b"\xA0", "d1")
    a.ref16(b"\xA2", "d0")
    a.ref16(b"\xA0", "d2")
    a.ref16(b"\xA2", "d1")
    a.ref16(b"\xA0", "d3")
    a.ref16(b"\xA2", "d2")
    a.emit(0x88, 0xD8)                          # MOV AL, BL
    a.ref16(b"\xA2", "d3")
    a.call("draw_num")
    a.jmp("main_loop")

    a.label("do_inc")
    # Increment 4-digit BCD counter
    a.emit(0xBE, 0x03, 0x00)                    # MOV SI, 3
    a.label("inc_next")
    a.ref16(b"\xFE\x84", "digits")              # INC BYTE PTR [SI + digits]
    a.ref16(b"\x80\xBC", "digits")              # CMP BYTE PTR [SI + digits], 10
    a.emit(0x0A)
    a.jcc8(0x72, "inc_done")                    # JB inc_done
    a.ref16(b"\xC6\x84", "digits")              # MOV BYTE PTR [SI + digits], 0
    a.emit(0x00)
    a.emit(0x4E)                                # DEC SI
    a.jcc8(0x79, "inc_next")                    # JNS inc_next
    a.label("inc_done")
    a.call("draw_num")
    a.jmp("main_loop")

    a.label("do_fast")
    a.ref16(b"\xA1", "delay_cnt")               # MOV AX, [delay_cnt]
    a.emit(0xD1, 0xE8)                          # SHR AX, 1
    a.emit(0x3D, 0x40, 0x00)                    # CMP AX, 64
    a.jcc8(0x73, "store_delay")
    a.emit(0xB8, 0x40, 0x00)                    # MOV AX, 64
    a.jmp("store_delay")

    a.label("do_slow")
    a.ref16(b"\xA1", "delay_cnt")
    a.emit(0xD1, 0xE0)                          # SHL AX, 1
    a.emit(0x3D, 0x00, 0x80)                    # CMP AX, 32768
    a.jcc8(0x76, "store_delay")
    a.emit(0xB8, 0x00, 0x80)

    a.label("store_delay")
    a.ref16(b"\xA3", "delay_cnt")               # MOV [delay_cnt], AX
    a.jmp("main_loop")

    a.label("exit_dos")
    a.emit(0xB8, 0x00, 0x4C, 0xCD, 0x21)

    # --- SUBROUTINE: draw_num (prints "Display: XXXX" at row 6) ---
    a.label("draw_num")
    a.emit(0x50, 0x53, 0x51, 0x52, 0x56)
    a.emit(0xB4, 0x02, 0x30, 0xFF, 0xBA, 0x00, 0x06, 0xCD, 0x10)
    a.emit(0xB4, 0x09)
    a.mov_r16_label(0xBA, "msg_disp")
    a.emit(0xCD, 0x21)
    a.emit(0x31, 0xF6)                          # XOR SI, SI
    a.label("dn_loop")
    a.ref16(b"\x8A\x94", "digits")              # MOV DL, [SI + digits]
    a.emit(0x80, 0xC2, ord("0"))                # ADD DL, '0'
    a.emit(0xB4, 0x02, 0xCD, 0x21)
    a.emit(0x46, 0x83, 0xFE, 0x04)
    a.jcc8(0x72, "dn_loop")
    a.emit(0x5E, 0x5A, 0x59, 0x5B, 0x58, 0xC3)

    # --- DATA ---
    a.label("digits")
    a.label("d0"); a.emit(1)
    a.label("d1"); a.emit(2)
    a.label("d2"); a.emit(3)
    a.label("d3"); a.emit(4)

    a.label("delay_cnt")
    a.emit(0x00, 0x10)                          # 4096 iterations (~4-8 ms per digit)

    a.label("msg_hdr")
    a.db(
        b"=== 4 Displays 7-Seg Multiplexados en PA (8255A @ 300h) ===\r\n"
        b"PA0..PA3 = BCD (0..9)  |  PA4..PA5 = Selector Display (0..3)\r\n"
        b"Teclas: [0..9] escribir digitos | [ESPACIO] contar | [+/-] velocidad | [ESC] salir\r\n$"
    )
    a.label("msg_disp")
    a.db(b"Numero en displays: $")

    return a.build()


def main() -> int:
    com_data = build_disp4_com()
    with open(COM_PATH, "wb") as f:
        f.write(com_data)
    print(f"Generado {COM_PATH} ({len(com_data)} bytes). Abriendo DOSBox...")
    return subprocess.call([
        DOSBOX_BIN,
        "-c", f"mount c {TOOLS_DIR}",
        "-c", "c:",
        "-c", "DISP4.COM",
        "-c", "exit",
    ])


if __name__ == "__main__":
    raise SystemExit(main())
