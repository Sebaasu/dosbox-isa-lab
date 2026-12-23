#!/usr/bin/env python3
"""
ExtBus Interactive Monitor & Virtual Protoboard Client for DOSBox ISA Lab.
Connects to DOSBox's local TCP JSON Lines server (default 127.0.0.1:4242)
to visualize Intel 8255A pins in real time and inject external signals.
"""

import argparse
import json
import socket
import sys
import threading


def fmt_bits(val: int) -> str:
    return f"{val:08b} (0x{val:02X}, {val:3d})"


def format_event(obj: dict) -> str:
    t_ms = obj.get("t_us", 0) / 1000.0
    dev = obj.get("dev", "bus")
    ev = obj.get("event", "?")

    if ev == "state":
        return (
            f"[{t_ms:9.3f} ms] {dev} STATE | "
            f"ModeA={obj.get('mode_a')}({obj.get('dir_a')}) "
            f"ModeB={obj.get('mode_b')}({obj.get('dir_b')}) "
            f"CH={obj.get('dir_ch')} CL={obj.get('dir_cl')} | "
            f"PA={fmt_bits(obj.get('pa', 0))} "
            f"PB={fmt_bits(obj.get('pb', 0))} "
            f"PC={fmt_bits(obj.get('pc', 0))} | "
            f"IRQ_A={obj.get('irq_a')} IRQ_B={obj.get('irq_b')}"
        )
    if ev == "port_out":
        p = obj.get("port", "?")
        v = obj.get("val", 0)
        return f"[{t_ms:9.3f} ms] {dev} OUT P{p} = {fmt_bits(v)}"
    if ev == "ctrl":
        v = obj.get("val", 0)
        kind = "BSR" if obj.get("bsr") else "MODE"
        return (
            f"[{t_ms:9.3f} ms] {dev} CTRL({kind})=0x{v:02X} | "
            f"ModeA={obj.get('mode_a')}({obj.get('dir_a')}) "
            f"ModeB={obj.get('mode_b')}({obj.get('dir_b')}) "
            f"CH={obj.get('dir_ch')} CL={obj.get('dir_cl')}"
        )
    if ev == "handshake":
        p = obj.get("port", "?")
        return (
            f"[{t_ms:9.3f} ms] {dev} HANDSHAKE P{p} | "
            f"OBF#={obj.get('obf')} IBF={obj.get('ibf')} INTR={obj.get('intr')}"
        )
    return f"[{t_ms:9.3f} ms] {dev} {json.dumps(obj)}"


def send_json(sock: socket.socket, payload: dict) -> None:
    line = json.dumps(payload, separators=(",", ":")) + "\n"
    sock.sendall(line.encode("utf-8"))


def rx_loop(sock: socket.socket, raw: bool, stop_ev: threading.Event) -> None:
    buf = b""
    while not stop_ev.is_set():
        try:
            chunk = sock.recv(4096)
            if not chunk:
                print("\n[Disconnected from DOSBox ExtBus]")
                stop_ev.set()
                break
            buf += chunk
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                text = line.decode("utf-8", errors="replace").strip()
                if not text:
                    continue
                if raw:
                    print(f"\r{text}\n> ", end="", flush=True)
                else:
                    try:
                        obj = json.loads(text)
                        print(f"\r{format_event(obj)}\n> ", end="", flush=True)
                    except json.JSONDecodeError:
                        print(f"\r[RAW] {text}\n> ", end="", flush=True)
        except OSError:
            if not stop_ev.is_set():
                stop_ev.set()
            break


def print_help() -> None:
    print(
        "Commands:\n"
        "  in  <A|B|C> <val>   Set external input pins (hex 0x55 or dec 85)\n"
        "  stb <A|B>   <val>   Strobe byte into Mode 1/2 input latch\n"
        "  ack <A|B>           Pulse ACK# for Mode 1/2 output handshake\n"
        "  state               Request full device state snapshot\n"
        "  list                List all virtual ISA devices on ExtBus\n"
        "  help                Show this help\n"
        "  quit                Exit monitor"
    )


def main() -> int:
    parser = argparse.ArgumentParser(description="DOSBox ExtBus TCP Monitor")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=4242)
    parser.add_argument("--dev", default="8255@300")
    parser.add_argument("--raw", action="store_true", help="Print raw JSON lines")
    args = parser.parse_args()

    try:
        sock = socket.create_connection((args.host, args.port), timeout=5.0)
        sock.settimeout(None)
        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    except OSError as exc:
        print(f"Could not connect to {args.host}:{args.port}: {exc}", file=sys.stderr)
        return 1

    print(f"Connected to DOSBox ExtBus at {args.host}:{args.port} (default dev: {args.dev})")
    print_help()

    stop_ev = threading.Event()
    t = threading.Thread(target=rx_loop, args=(sock, args.raw, stop_ev), daemon=True)
    t.start()

    try:
        while not stop_ev.is_set():
            try:
                cmd_line = input("> ").strip()
            except EOFError:
                break
            if not cmd_line:
                continue
            parts = cmd_line.split()
            op = parts[0].lower()

            if op in ("q", "quit", "exit"):
                break
            elif op in ("h", "help"):
                print_help()
            elif op == "state":
                send_json(sock, {"cmd": "get_state"})
            elif op == "list":
                send_json(sock, {"cmd": "list_devices"})
            elif op == "in" and len(parts) == 3:
                send_json(sock, {
                    "dev": args.dev,
                    "cmd": "port_in",
                    "port": parts[1].upper(),
                    "val": int(parts[2], 0) & 0xFF,
                })
            elif op == "stb" and len(parts) == 3:
                send_json(sock, {
                    "dev": args.dev,
                    "cmd": "stb",
                    "port": parts[1].upper(),
                    "val": int(parts[2], 0) & 0xFF,
                })
            elif op == "ack" and len(parts) == 2:
                send_json(sock, {
                    "dev": args.dev,
                    "cmd": "ack",
                    "port": parts[1].upper(),
                })
            else:
                print("Invalid command. Type 'help' for usage.")
    except KeyboardInterrupt:
        pass
    finally:
        stop_ev.set()
        try:
            sock.close()
        except OSError:
            pass
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
