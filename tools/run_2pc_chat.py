#!/usr/bin/env python3
"""
Comunicacion PC1 <-> PC2 usando DOS instancias de DOSBox conectadas mediante
un "cable paralelo virtual" entre sus integrados Intel 8255A (puertos 300h..303h).

Uso:
  python3 run_2pc_chat.py            # Modo 2 (Bidireccional en PA: chat en ambos sentidos)
  python3 run_2pc_chat.py --mode 1   # Modo 1 (Handshake unidireccional: PC1 -> PC2)
"""

import argparse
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

    def jmp(self, name: str) -> None:
        self.emit(0xE9)
        self.fixups.append((len(self.buf), "rel16", name))
        self.buf.extend(b"\x00\x00")

    def jcc8(self, opcode: int, name: str) -> None:
        self.emit(opcode)
        self.fixups.append((len(self.buf), "rel8", name))
        self.buf.append(0)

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


def build_chat_com(ctrl_word: int, can_tx: bool, can_rx: bool, banner: bytes) -> bytes:
    """
    Generates a 16-bit DOS .COM program for Intel 8255A Mode 1 or Mode 2 chat:
      - Mode 2 bidir: ctrl=0xC0, can_tx=True,  can_rx=True
      - Mode 1 TX:    ctrl=0xA0, can_tx=True,  can_rx=False
      - Mode 1 RX:    ctrl=0xB0, can_tx=False, can_rx=True
    """
    a = MiniAsm16(0x100)

    # Clear screen: MOV AX, 0003h; INT 10h
    a.emit(0xB8, 0x03, 0x00, 0xCD, 0x10)

    # Configure 8255A CTRL at 303h
    a.emit(0xBA, 0x03, 0x03, 0xB0, ctrl_word & 0xFF, 0xEE)

    # Print banner
    a.emit(0xB4, 0x09)
    a.mov_r16_label(0xBA, "banner")
    a.emit(0xCD, 0x21)

    a.label("main_loop")

    # 1) Check RX (IBF_A = PC5 = 0x20)
    if can_rx:
        a.emit(0xBA, 0x02, 0x03, 0xEC)        # MOV DX, 302h; IN AL, DX
        a.emit(0xA8, 0x20)                    # TEST AL, 20h
        a.jcc8(0x74, "check_key")             # JZ check_key

        a.emit(0xBA, 0x00, 0x03, 0xEC)        # MOV DX, 300h; IN AL, DX (clears IBF -> ACK#)
        a.emit(0x88, 0xC2, 0xB4, 0x02, 0xCD, 0x21)  # MOV DL, AL; MOV AH, 02h; INT 21h
        a.emit(0x3C, 0x0D)                    # CMP AL, 0Dh (Enter)
        a.jcc8(0x75, "check_key")             # JNE check_key
        a.emit(0xB2, 0x0A, 0xB4, 0x02, 0xCD, 0x21)  # Print LF (0Ah)

    # 2) Check keyboard (non-blocking)
    a.label("check_key")
    a.emit(0xB4, 0x01, 0xCD, 0x16)            # MOV AH, 01h; INT 16h
    a.jcc8(0x74, "wait_tick")                 # JZ wait_tick

    a.emit(0x30, 0xE4, 0xCD, 0x16)            # XOR AH, AH; INT 16h (AL = char)
    a.emit(0x3C, 0x1B)                        # CMP AL, 1Bh (ESC)
    a.jcc8(0x74, "exit_dos")                  # JE exit_dos

    if can_tx:
        a.emit(0x88, 0xC3)                    # MOV BL, AL (save char)
        # Wait until OBF_A# == 1 (PC7 = 0x80) meaning output buffer is free
        a.label("wait_obf")
        a.emit(0xBA, 0x02, 0x03, 0xEC)        # MOV DX, 302h; IN AL, DX
        a.emit(0xA8, 0x80)                    # TEST AL, 80h
        a.jcc8(0x74, "wait_obf")              # JZ wait_obf

        # Send byte to Port A (300h) -> drops OBF_A# -> cable pulses STB# on peer
        a.emit(0x88, 0xD8, 0xBA, 0x00, 0x03, 0xEE)  # MOV AL, BL; MOV DX, 300h; OUT DX, AL

        # Local echo
        a.emit(0x88, 0xDA, 0xB4, 0x02, 0xCD, 0x21)  # MOV DL, BL; MOV AH, 02h; INT 21h
        a.emit(0x80, 0xFB, 0x0D)                    # CMP BL, 0Dh
        a.jcc8(0x75, "main_loop")
        a.emit(0xB2, 0x0A, 0xB4, 0x02, 0xCD, 0x21)  # Print LF

    a.jmp("main_loop")

    a.label("wait_tick")
    a.emit(0xF4)                              # HLT
    a.jmp("main_loop")

    a.label("exit_dos")
    a.emit(0xB8, 0x00, 0x4C, 0xCD, 0x21)

    a.label("banner")
    a.db(banner)
    return a.build()


def send_json(sock: socket.socket, obj: dict) -> None:
    sock.sendall((json.dumps(obj, separators=(",", ":")) + "\n").encode("utf-8"))


def connect_extbus(port: int, proc: subprocess.Popen) -> socket.socket:
    for _ in range(60):
        if proc.poll() is not None:
            raise RuntimeError(f"DOSBox en puerto {port} se cerro inesperadamente")
        try:
            s = socket.create_connection(("127.0.0.1", port), timeout=0.5)
            s.settimeout(None)
            s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            return s
        except OSError:
            time.sleep(0.1)
    raise RuntimeError(f"Timeout conectando a 127.0.0.1:{port}")


def fmt_char(v: int) -> str:
    if 32 <= v <= 126:
        return repr(chr(v))
    if v == 13:
        return "'<CR>'"
    if v == 10:
        return "'<LF>'"
    return f"0x{v:02X}"


def main() -> int:
    parser = argparse.ArgumentParser(description="Conecta 2 DOSBox via Intel 8255A")
    parser.add_argument("--mode", type=int, choices=[1, 2], default=2,
                        help="2 = Modo 2 bidireccional (default), 1 = Modo 1 PC1->PC2")
    parser.add_argument("--port1", type=int, default=4242)
    parser.add_argument("--port2", type=int, default=4243)
    args = parser.parse_args()

    if not os.path.exists(DOSBOX_BIN):
        print(f"No existe {DOSBOX_BIN}", file=sys.stderr)
        return 1

    if args.mode == 2:
        pc1_com = os.path.join(TOOLS_DIR, "PC1_M2.COM")
        pc2_com = os.path.join(TOOLS_DIR, "PC2_M2.COM")
        with open(pc1_com, "wb") as f:
            f.write(build_chat_com(
                0xC0, True, True,
                b"=== PC1 - Intel 8255A MODO 2 (Bidireccional en PA, 300h) ===\r\n"
                b"Escribe aqui para enviar a PC2 (ESC para salir):\r\n\r\n$"
            ))
        with open(pc2_com, "wb") as f:
            f.write(build_chat_com(
                0xC0, True, True,
                b"=== PC2 - Intel 8255A MODO 2 (Bidireccional en PA, 300h) ===\r\n"
                b"Escribe aqui para enviar a PC1 (ESC para salir):\r\n\r\n$"
            ))
        cmd1, cmd2 = "PC1_M2.COM", "PC2_M2.COM"
    else:
        pc1_com = os.path.join(TOOLS_DIR, "TX_M1.COM")
        pc2_com = os.path.join(TOOLS_DIR, "RX_M1.COM")
        with open(pc1_com, "wb") as f:
            f.write(build_chat_com(
                0xA0, True, False,
                b"=== PC1 (TRANSMISOR) - Intel 8255A MODO 1 Salida (300h) ===\r\n"
                b"Escribe texto aqui; viaja a PC2 con handshake OBF#/STB#/IBF/ACK#:\r\n\r\n$"
            ))
        with open(pc2_com, "wb") as f:
            f.write(build_chat_com(
                0xB0, False, True,
                b"=== PC2 (RECEPTOR) - Intel 8255A MODO 1 Entrada (300h) ===\r\n"
                b"Esperando caracteres desde PC1 (ESC para salir):\r\n\r\n$"
            ))
        cmd1, cmd2 = "TX_M1.COM", "RX_M1.COM"

    env1 = os.environ.copy()
    env1["EXTBUS_PORT"] = str(args.port1)
    env2 = os.environ.copy()
    env2["EXTBUS_PORT"] = str(args.port2)

    print(f"[1/3] Lanzando PC1 (EXTBUS_PORT={args.port1}) con {cmd1}...")
    p1 = subprocess.Popen(
        [DOSBOX_BIN, "-c", f"mount c {TOOLS_DIR}", "-c", "c:", "-c", cmd1, "-c", "exit"],
        env=env1, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    )
    print(f"[2/3] Lanzando PC2 (EXTBUS_PORT={args.port2}) con {cmd2}...")
    p2 = subprocess.Popen(
        [DOSBOX_BIN, "-c", f"mount c {TOOLS_DIR}", "-c", "c:", "-c", cmd2, "-c", "exit"],
        env=env2, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    )

    try:
        s1 = connect_extbus(args.port1, p1)
        s2 = connect_extbus(args.port2, p2)
    except Exception as exc:
        print(f"Error conectando el cable virtual: {exc}", file=sys.stderr)
        p1.terminate()
        p2.terminate()
        return 1

    print(f"[3/3] Cable virtual 8255A conectado! (Modo {args.mode})")
    print("      OBF_A# -> STB_A#  |  IBF_A(1->0) -> ACK_A#")
    print("      Escribe en las ventanas de DOSBox; aqui veras el handshake en vivo.")
    print("      Presiona Ctrl+C aqui o ESC en DOSBox para cerrar.\n")

    stop_ev = threading.Event()
    ibf_state = {"PC1": 0, "PC2": 0}

    def bridge(src_name: str, dst_name: str, src_sock: socket.socket, dst_sock: socket.socket) -> None:
        buf = b""
        while not stop_ev.is_set():
            try:
                chunk = src_sock.recv(4096)
                if not chunk:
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

                    # Data written to Port A -> strobe into peer's Port A
                    if ev == "port_out" and obj.get("port") == "A":
                        v = obj.get("val", 0)
                        print(f"  {src_name} ──[ 0x{v:02X} {fmt_char(v):>6}  OBF# -> STB# ]──► {dst_name}", flush=True)
                        send_json(dst_sock, {"dev": "8255@300", "cmd": "stb", "port": "A", "val": v})

                    # Peer read Port A (IBF went 1 -> 0) -> send ACK# back to sender
                    elif ev == "handshake" and obj.get("port") == "A":
                        new_ibf = obj.get("ibf", 0)
                        if ibf_state[src_name] == 1 and new_ibf == 0:
                            print(f"  {src_name} ──[ ACK# (IBF=0)            ]──► {dst_name}", flush=True)
                            send_json(dst_sock, {"dev": "8255@300", "cmd": "ack", "port": "A"})
                        ibf_state[src_name] = new_ibf
            except OSError:
                stop_ev.set()
                break

    t1 = threading.Thread(target=bridge, args=("PC1", "PC2", s1, s2), daemon=True)
    t2 = threading.Thread(target=bridge, args=("PC2", "PC1", s2, s1), daemon=True)
    t1.start()
    t2.start()

    try:
        while not stop_ev.is_set() and p1.poll() is None and p2.poll() is None:
            time.sleep(0.1)
    except KeyboardInterrupt:
        pass
    finally:
        stop_ev.set()
        for s in (s1, s2):
            try:
                s.close()
            except OSError:
                pass
        for p in (p1, p2):
            if p.poll() is None:
                p.terminate()
                try:
                    p.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    p.kill()
    print("\n[Cable virtual desconectado y ambas PCs cerradas]")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
