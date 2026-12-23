#!/usr/bin/env python3
"""
Lanzador todo-en-uno para probar el Intel 8255A virtual en DOSBox ISA Lab.
1. Genera DEMO8255.COM (programa DOS 16-bit interactivo en Modo 0).
2. Abre DOSBox ejecutando DEMO8255.COM automaticamente.
3. Conecta esta misma terminal por TCP (127.0.0.1:4242) para:
   - Ver en tiempo real los LEDs de PA (lo que enciendes con teclas 0..7 en DOSBox).
   - Cambiar los switches de PB (escribiendo 0..7 o un valor hex como 0xA5)
     y verlo reflejado en tiempo real dentro de DOSBox.
"""

import json
import os
import socket
import struct
import subprocess
import sys
import threading
import time

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
DOSBOX_BIN = os.path.abspath(os.path.join(TOOLS_DIR, "..", "src", "dosbox"))
COM_PATH = os.path.join(TOOLS_DIR, "DEMO8255.COM")


class MiniAsm16:
    """Tiny two-pass 8086 assembler helper for generating DEMO8255.COM cleanly."""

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


def build_demo_com() -> bytes:
    a = MiniAsm16(0x100)

    # Clear screen: MOV AX, 0003h; INT 10h
    a.emit(0xB8, 0x03, 0x00, 0xCD, 0x10)

    # 8255A Mode 0: PA=OUT, PB=IN, PC=OUT (CTRL=82h at 303h)
    a.emit(0xBA, 0x03, 0x03, 0xB0, 0x82, 0xEE)

    # PA = 0 (300h)
    a.emit(0xBA, 0x00, 0x03, 0x30, 0xC0, 0xEE)

    # Print header: MOV AH, 09h; MOV DX, msg_hdr; INT 21h
    a.emit(0xB4, 0x09)
    a.mov_r16_label(0xBA, "msg_hdr")
    a.emit(0xCD, 0x21)

    # --- MAIN_LOOP ---
    a.label("main_loop")
    # Read PB (301h): MOV DX, 0301h; IN AL, DX; MOV [cur_pb], AL
    a.emit(0xBA, 0x01, 0x03, 0xEC)
    a.ref16(b"\xA2", "cur_pb")

    # CMP AL, [last_pb]; JNE redraw
    a.ref16(b"\x3A\x06", "last_pb")
    a.jcc8(0x75, "redraw")

    # MOV AL, [pa_val]; CMP AL, [last_pa]; JE check_key
    a.ref16(b"\xA0", "pa_val")
    a.ref16(b"\x3A\x06", "last_pa")
    a.jcc8(0x74, "check_key")

    # --- REDRAW ---
    a.label("redraw")
    a.ref16(b"\xA0", "pa_val")
    a.ref16(b"\xA2", "last_pa")
    a.ref16(b"\xA0", "cur_pb")
    a.ref16(b"\xA2", "last_pb")

    # Row 5: PA (OUT)
    a.emit(0xB4, 0x02, 0x30, 0xFF, 0xBA, 0x00, 0x05, 0xCD, 0x10)
    a.emit(0xB4, 0x09)
    a.mov_r16_label(0xBA, "msg_pa")
    a.emit(0xCD, 0x21)
    a.ref16(b"\xA0", "pa_val")
    a.call("print_bin_hex")

    # Row 7: PB (IN)
    a.emit(0xB4, 0x02, 0x30, 0xFF, 0xBA, 0x00, 0x07, 0xCD, 0x10)
    a.emit(0xB4, 0x09)
    a.mov_r16_label(0xBA, "msg_pb")
    a.emit(0xCD, 0x21)
    a.ref16(b"\xA0", "cur_pb")
    a.call("print_bin_hex")

    # --- CHECK_KEY ---
    a.label("check_key")
    # MOV AH, 01h; INT 16h; JZ wait_tick
    a.emit(0xB4, 0x01, 0xCD, 0x16)
    a.jcc8(0x74, "wait_tick")

    # XOR AH, AH; INT 16h
    a.emit(0x30, 0xE4, 0xCD, 0x16)
    # CMP AL, 1Bh (ESC); JE exit_dos
    a.emit(0x3C, 0x1B)
    a.jcc8(0x74, "exit_dos")
    # CMP AL, 'q'; JE exit_dos
    a.emit(0x3C, ord("q"))
    a.jcc8(0x74, "exit_dos")
    # CMP AL, 'Q'; JE exit_dos
    a.emit(0x3C, ord("Q"))
    a.jcc8(0x74, "exit_dos")
    # CMP AL, '0'; JB wait_tick
    a.emit(0x3C, ord("0"))
    a.jcc8(0x72, "wait_tick")
    # CMP AL, '7'; JA wait_tick
    a.emit(0x3C, ord("7"))
    a.jcc8(0x77, "wait_tick")

    # Toggle bit (AL - '0') in pa_val and OUT to 300h
    # SUB AL, '0'; MOV CL, AL; MOV BL, 1; SHL BL, CL
    a.emit(0x2C, ord("0"), 0x88, 0xC1, 0xB3, 0x01, 0xD2, 0xE3)
    # MOV AL, [pa_val]; XOR AL, BL; MOV [pa_val], AL
    a.ref16(b"\xA0", "pa_val")
    a.emit(0x30, 0xD8)
    a.ref16(b"\xA2", "pa_val")
    # MOV DX, 0300h; OUT DX, AL
    a.emit(0xBA, 0x00, 0x03, 0xEE)
    a.jmp("main_loop")

    a.label("wait_tick")
    # HLT; JMP main_loop
    a.emit(0xF4)
    a.jmp("main_loop")

    a.label("exit_dos")
    a.emit(0xB8, 0x00, 0x4C, 0xCD, 0x21)

    # --- SUBROUTINE: print_bin_hex (prints AL as "BBBBBBBB (XXh)") ---
    a.label("print_bin_hex")
    # PUSH AX, BX, CX, DX
    a.emit(0x50, 0x53, 0x51, 0x52)
    # PUSH AX (save original byte for hex)
    a.emit(0x50)
    # MOV BL, AL; MOV CX, 8
    a.emit(0x88, 0xC3, 0xB9, 0x08, 0x00)
    a.label("pbh_loop")
    # SHL BL, 1; MOV DL, '0'; JNC pbh_zero; MOV DL, '1'
    a.emit(0xD0, 0xE3, 0xB2, ord("0"))
    a.jcc8(0x73, "pbh_zero")
    a.emit(0xB2, ord("1"))
    a.label("pbh_zero")
    # MOV AH, 02h; INT 21h; LOOP pbh_loop
    a.emit(0xB4, 0x02, 0xCD, 0x21)
    a.jcc8(0xE2, "pbh_loop")

    # Print " ("
    a.emit(0xB4, 0x02, 0xB2, ord(" "), 0xCD, 0x21)
    a.emit(0xB2, ord("("), 0xCD, 0x21)

    # POP AX (original byte) -> PUSH AX
    a.emit(0x58, 0x50)
    # High nibble: MOV CL, 4; SHR AL, CL; AND AL, 0Fh; MOV BX, hex_tab; XLAT
    a.emit(0xB1, 0x04, 0xD2, 0xE8, 0x24, 0x0F)
    a.mov_r16_label(0xBB, "hex_tab")
    a.emit(0xD7, 0x88, 0xC2, 0xB4, 0x02, 0xCD, 0x21)

    # POP AX -> Low nibble: AND AL, 0Fh; XLAT
    a.emit(0x58, 0x24, 0x0F, 0xD7, 0x88, 0xC2, 0xB4, 0x02, 0xCD, 0x21)

    # Print "h)"
    a.emit(0xB2, ord("h"), 0xCD, 0x21)
    a.emit(0xB2, ord(")"), 0xCD, 0x21)

    # POP DX, CX, BX, AX; RET
    a.emit(0x5A, 0x59, 0x5B, 0x58, 0xC3)

    # --- DATA ---
    a.label("pa_val")
    a.emit(0x00)
    a.label("cur_pb")
    a.emit(0x00)
    a.label("last_pa")
    a.emit(0xFF)
    a.label("last_pb")
    a.emit(0xFF)
    a.label("hex_tab")
    a.db(b"0123456789ABCDEF")
    a.label("msg_hdr")
    a.db(
        b"=== Intel 8255A Virtual (300h) - Modo 0 ===\r\n"
        b"En DOSBox: teclas [0..7] encienden/apagan bits de PA (Salida)\r\n"
        b"En Terminal: escribe 0..7 o 0xAA para cambiar PB (Entrada)\r\n"
        b"Presiona [ESC] o [Q] para salir.\r\n$"
    )
    a.label("msg_pa")
    a.db(b"PA (OUT): $")
    a.label("msg_pb")
    a.db(b"PB (IN) : $")

    return a.build()


def render_leds(val: int) -> str:
    # Bit 7 -> Bit 0 visual LEDs
    leds = " ".join("●" if (val & (1 << b)) else "○" for b in range(7, -1, -1))
    return f"[{leds}]  {val:08b} (0x{val:02X})"


def send_json(sock: socket.socket, obj: dict) -> None:
    sock.sendall((json.dumps(obj, separators=(",", ":")) + "\n").encode("utf-8"))


def main() -> int:
    if not os.path.exists(DOSBOX_BIN):
        print(f"No se encontró el binario de DOSBox en {DOSBOX_BIN}", file=sys.stderr)
        return 1

    # 1. Generate DEMO8255.COM
    com_data = build_demo_com()
    with open(COM_PATH, "wb") as f:
        f.write(com_data)
    print(f"[1/3] Generado {COM_PATH} ({len(com_data)} bytes)")

    # 2. Launch DOSBox running DEMO8255.COM
    print("[2/3] Abriendo DOSBox con DEMO8255.COM...")
    dosbox_proc = subprocess.Popen(
        [
            DOSBOX_BIN,
            "-c", f"mount c {TOOLS_DIR}",
            "-c", "c:",
            "-c", "DEMO8255.COM",
            "-c", "exit",
        ],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )

    # 3. Connect to DOSBox ExtBus TCP server
    sock = None
    for _ in range(50):
        if dosbox_proc.poll() is not None:
            print("DOSBox se cerró antes de abrir el servidor TCP.", file=sys.stderr)
            return 1
        try:
            sock = socket.create_connection(("127.0.0.1", 4242), timeout=0.5)
            sock.settimeout(None)
            sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            break
        except OSError:
            time.sleep(0.1)

    if sock is None:
        print("No se pudo conectar a 127.0.0.1:4242.", file=sys.stderr)
        dosbox_proc.terminate()
        return 1

    print("[3/3] Conectado a 8255@300 en 127.0.0.1:4242!")
    print("-" * 64)
    print("  * En la ventana de DOSBox: presiona teclas 0..7 para cambiar PA (LEDs aqui)")
    print("  * En esta terminal: escribe:")
    print("      0..7     -> encender/apagar ese bit en PB (lo veras en DOSBox)")
    print("      0xAA     -> escribir un byte completo en PB (hex o decimal)")
    print("      q        -> salir y cerrar DOSBox")
    print("-" * 64)

    pb_val = 0
    stop_ev = threading.Event()

    def rx_worker() -> None:
        buf = b""
        while not stop_ev.is_set():
            try:
                chunk = sock.recv(4096)
                if not chunk:
                    print("\n[DOSBox cerrado]")
                    stop_ev.set()
                    break
                buf += chunk
                while b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    text = line.decode("utf-8", errors="replace").strip()
                    if not text:
                        continue
                    obj = json.loads(text)
                    ev = obj.get("event")
                    if ev == "port_out" and obj.get("port") == "A":
                        v = obj.get("val", 0)
                        print(f"\rLEDs PA (OUT): {render_leds(v)}\nPB> ", end="", flush=True)
                    elif ev == "state":
                        v = obj.get("pa", 0)
                        print(f"\rLEDs PA (OUT): {render_leds(v)}\nPB> ", end="", flush=True)
            except OSError:
                stop_ev.set()
                break

    t = threading.Thread(target=rx_worker, daemon=True)
    t.start()

    try:
        while not stop_ev.is_set() and dosbox_proc.poll() is None:
            try:
                raw = input("PB> ").strip()
            except EOFError:
                break
            if not raw:
                continue
            low = raw.lower()
            if low in ("q", "quit", "exit"):
                break
            if len(low) == 1 and low in "01234567":
                bit = int(low)
                pb_val ^= (1 << bit)
            else:
                try:
                    pb_val = int(low, 0) & 0xFF
                except ValueError:
                    print("Escribe un bit (0..7), un byte (ej. 0x5A o 255), o 'q' para salir.")
                    continue
            send_json(sock, {"dev": "8255@300", "cmd": "port_in", "port": "B", "val": pb_val})
            print(f"Switches PB (IN): {render_leds(pb_val)}")
    except KeyboardInterrupt:
        pass
    finally:
        stop_ev.set()
        try:
            sock.close()
        except OSError:
            pass
        if dosbox_proc.poll() is None:
            dosbox_proc.terminate()
            try:
                dosbox_proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                dosbox_proc.kill()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
