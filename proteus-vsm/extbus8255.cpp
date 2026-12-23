/*
 * EXTBUS8255.DLL - Proteus VSM Digital Model for DOSBox ISA Lab Intel 8255A
 * Connects over local TCP (JSON Lines) to DOSBox ExtBus (default 127.0.0.1:4242)
 * and maps PA0..7, PB0..7, PC0..7, GND (PLO), and optional VCC (PHI) to Proteus.
 *
 * Faithful Intel 8255A tri-state & handshake behavior:
 *   - Mode 0: Input ports/nibbles are tri-state (FLT); outputs drive SHI/SLO.
 *   - Mode 1: Per-bit Port C direction (STB#/ACK# inputs are FLT; OBF#/IBF/INTR are outputs)
 *             with falling-edge STB#/ACK# detection toward DOSBox.
 *   - Mode 2: PA0..7 stays in tri-state (FLT) and ONLY drives pa_out while ACK_A# (PC6) is LOW.
 *
 * Cross-compile on Linux (Debian 13) for Windows/Wine (32-bit):
 *   i686-w64-mingw32-g++ -shared -O2 -Wall -Wno-write-strings -o EXTBUS8255.DLL extbus8255.cpp \
 *       -lws2_32 -static-libgcc -static-libstdc++ -Wl,--add-stdcall-alias
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "vsm.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <string>

#define EXTBUS_VSM_KEY   0x00000000
#define EV_TCP_POLL      1
#define POLL_PERIOD_PS   1000000000LL   /* 1 ms in picoseconds (DSIMTICK = 1e-12) */
#define PROP_DELAY_PS    10000LL        /* 10 ns pin propagation delay */

/* ---------------- Minimal JSON Helpers ---------------- */

static size_t FindKeyColon(const std::string& line, const char* key) {
    std::string pattern = "\"";
    pattern += key;
    pattern += "\"";
    size_t pos = line.find(pattern);
    if (pos == std::string::npos) return std::string::npos;
    pos += pattern.size();
    while (pos < line.size() && std::isspace((unsigned char)line[pos])) pos++;
    if (pos >= line.size() || line[pos] != ':') return std::string::npos;
    pos++;
    while (pos < line.size() && std::isspace((unsigned char)line[pos])) pos++;
    return pos;
}

static bool JsonGetString(const std::string& line, const char* key, std::string& out) {
    size_t pos = FindKeyColon(line, key);
    if (pos == std::string::npos || pos >= line.size() || line[pos] != '"') return false;
    pos++;
    std::string res;
    while (pos < line.size() && line[pos] != '"') {
        if (line[pos] == '\\' && pos + 1 < line.size()) pos++;
        res.push_back(line[pos++]);
    }
    if (pos >= line.size() || line[pos] != '"') return false;
    out = res;
    return true;
}

static bool JsonGetInt(const std::string& line, const char* key, long& out) {
    size_t pos = FindKeyColon(line, key);
    if (pos == std::string::npos || pos >= line.size()) return false;
    const char* start = line.c_str() + pos;
    char* endptr = NULL;
    long val = std::strtol(start, &endptr, 0);
    if (endptr == start) return false;
    out = val;
    return true;
}

/* ---------------- Proteus VSM Digital Model ---------------- */

class ExtBus8255Model : public IDSIMMODEL {
private:
    IINSTANCE* inst;
    IDSIMCKT* ckt;

    IDSIMPIN* pin_pa[8];
    IDSIMPIN* pin_pb[8];
    IDSIMPIN* pin_pc[8];
    IDSIMPIN* pin_gnd;
    IDSIMPIN* pin_vcc;

    std::string host;
    int tcp_port;
    std::string dev_name;

    SOCKET sock;
    bool wsa_ok;
    bool connected;
    int reconnect_cooldown;
    std::string rx_buf;

    /* Decoded 8255A configuration from DOSBox */
    int mode_a;      /* 0, 1, or 2 */
    int mode_b;      /* 0 or 1 */
    bool pa_in;
    bool pb_in;
    bool pch_in;
    bool pcl_in;

    /* Output latches from DOSBox */
    BYTE pa_out_val;
    BYTE pb_out_val;
    BYTE pc_out_val;

    /* Handshake state from DOSBox */
    bool obf_a;
    bool ibf_a;
    bool intr_a;
    bool obf_b;
    bool ibf_b;
    bool intr_b;

    /* Mode 2 real tri-state gating: PA drives only while ACK_A# (PC6) is LOW */
    bool ack_a_low;

    /* Edge tracking for external active-low handshake pins (true = LOW/asserted) */
    bool prev_pc4_low;
    bool prev_pc6_low;
    bool prev_pc2_low;

    /* Last input bytes sent to DOSBox */
    int last_in_pa;
    int last_in_pb;
    int last_in_pc;

    void CloseSocket() {
        if (sock != INVALID_SOCKET) {
            closesocket(sock);
            sock = INVALID_SOCKET;
        }
        connected = false;
        rx_buf.clear();
    }

    void TryConnect() {
        if (connected || !wsa_ok) return;
        CloseSocket();

        sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (sock == INVALID_SOCKET) return;

        struct sockaddr_in addr;
        std::memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = inet_addr(host.c_str());
        addr.sin_port = htons((u_short)tcp_port);

        u_long nb = 1;
        ioctlsocket(sock, FIONBIO, &nb);

        int rc = connect(sock, (struct sockaddr*)&addr, sizeof(addr));
        if (rc == 0) {
            connected = true;
        } else if (WSAGetLastError() == WSAEWOULDBLOCK) {
            fd_set wfds;
            FD_ZERO(&wfds);
            FD_SET(sock, &wfds);
            struct timeval tv;
            tv.tv_sec = 0;
            tv.tv_usec = 5000;
            if (select(0, NULL, &wfds, NULL, &tv) > 0) {
                int err = 0;
                int len = sizeof(err);
                getsockopt(sock, SOL_SOCKET, SO_ERROR, (char*)&err, &len);
                if (err == 0) connected = true;
            }
        }

        if (connected) {
            int nodelay = 1;
            setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, (const char*)&nodelay, sizeof(nodelay));
            SendRaw("{\"cmd\":\"get_state\"}\n");
            last_in_pa = last_in_pb = last_in_pc = -1;
        } else {
            CloseSocket();
        }
    }

    void SendRaw(const std::string& msg) {
        if (!connected || sock == INVALID_SOCKET) return;
        int n = send(sock, msg.data(), (int)msg.size(), 0);
        if (n == SOCKET_ERROR) {
            int err = WSAGetLastError();
            if (err != WSAEWOULDBLOCK) {
                CloseSocket();
            }
        }
    }

    void DrivePowerPins(ABSTIME time) {
        if (pin_gnd) pin_gnd->setstate(time, 0, PLO);
        if (pin_vcc) pin_vcc->setstate(time, 0, PHI);
    }

    void DrivePortA(ABSTIME time) {
        bool drive_en = false;
        if (mode_a == 2) {
            /* Intel 8255A Mode 2: PA is tri-state unless ACK_A# (PC6) is held LOW */
            drive_en = ack_a_low;
        } else {
            drive_en = !pa_in;
        }

        for (int i = 0; i < 8; ++i) {
            if (!pin_pa[i]) continue;
            STATE st = drive_en ? ((pa_out_val & (1 << i)) ? SHI : SLO) : FLT;
            pin_pa[i]->setstate(time, PROP_DELAY_PS, st);
        }
    }

    void DrivePortB(ABSTIME time) {
        bool drive_en = !pb_in;
        for (int i = 0; i < 8; ++i) {
            if (!pin_pb[i]) continue;
            STATE st = drive_en ? ((pb_out_val & (1 << i)) ? SHI : SLO) : FLT;
            pin_pb[i]->setstate(time, PROP_DELAY_PS, st);
        }
    }

    void ComputePortCConfig(bool out_en[8], bool bit_val[8]) const {
        for (int i = 0; i < 8; ++i) {
            out_en[i] = (i >= 4) ? !pch_in : !pcl_in;
            bit_val[i] = ((pc_out_val >> i) & 1) != 0;
        }

        if (mode_a == 1) {
            if (pa_in) {
                /* PA Input: PC5=IBF_A(out), PC4=STB_A#(in/FLT), PC3=INTR_A(out) */
                out_en[5] = true;  bit_val[5] = ibf_a;
                out_en[4] = false;
                out_en[3] = true;  bit_val[3] = intr_a;
            } else {
                /* PA Output: PC7=OBF_A#(out), PC6=ACK_A#(in/FLT), PC3=INTR_A(out) */
                out_en[7] = true;  bit_val[7] = obf_a;
                out_en[6] = false;
                out_en[3] = true;  bit_val[3] = intr_a;
            }
        } else if (mode_a == 2) {
            /* PA Bidir: PC7=OBF_A#(out), PC6=ACK_A#(in), PC5=IBF_A(out), PC4=STB_A#(in), PC3=INTR_A(out) */
            out_en[7] = true;  bit_val[7] = obf_a;
            out_en[6] = false;
            out_en[5] = true;  bit_val[5] = ibf_a;
            out_en[4] = false;
            out_en[3] = true;  bit_val[3] = intr_a;
        }

        if (mode_b == 1) {
            /* PB Mode 1: PC2=STB_B#/ACK_B#(in/FLT), PC1=IBF_B/OBF_B#(out), PC0=INTR_B(out) */
            out_en[2] = false;
            out_en[1] = true;  bit_val[1] = pb_in ? ibf_b : obf_b;
            out_en[0] = true;  bit_val[0] = intr_b;
        }
    }

    void DrivePortC(ABSTIME time) {
        bool out_en[8];
        bool bit_val[8];
        ComputePortCConfig(out_en, bit_val);
        for (int i = 0; i < 8; ++i) {
            if (!pin_pc[i]) continue;
            STATE st = out_en[i] ? (bit_val[i] ? SHI : SLO) : FLT;
            pin_pc[i]->setstate(time, PROP_DELAY_PS, st);
        }
    }

    void DriveAllPins(ABSTIME time) {
        DrivePowerPins(time);
        DrivePortA(time);
        DrivePortB(time);
        DrivePortC(time);
    }

    BYTE SamplePortPins(IDSIMPIN* pins[8]) const {
        BYTE v = 0;
        for (int i = 0; i < 8; ++i) {
            if (pins[i] && ishigh(pins[i]->istate())) {
                v |= (BYTE)(1 << i);
            }
        }
        return v;
    }

    bool IsPinLow(IDSIMPIN* p) const {
        return (p != NULL) && islow(p->istate());
    }

    void HandleJsonLine(const std::string& line, ABSTIME time) {
        std::string dev, ev;
        if (!JsonGetString(line, "dev", dev) || dev != dev_name) return;
        if (!JsonGetString(line, "event", ev)) return;

        if (ev == "state" || ev == "ctrl") {
            long m = 0;
            if (JsonGetInt(line, "mode_a", m)) mode_a = (int)m;
            if (JsonGetInt(line, "mode_b", m)) mode_b = (int)m;

            std::string da, db, dch, dcl;
            if (JsonGetString(line, "dir_a", da))   pa_in  = (da == "IN");
            if (JsonGetString(line, "dir_b", db))   pb_in  = (db == "IN");
            if (JsonGetString(line, "dir_ch", dch)) pch_in = (dch == "IN");
            if (JsonGetString(line, "dir_cl", dcl)) pcl_in = (dcl == "IN");

            long v = 0;
            if (JsonGetInt(line, "pa", v)) pa_out_val = (BYTE)(v & 0xFF);
            if (JsonGetInt(line, "pb", v)) pb_out_val = (BYTE)(v & 0xFF);
            if (JsonGetInt(line, "pc", v)) pc_out_val = (BYTE)(v & 0xFF);

            if (JsonGetInt(line, "obf_a", v))  obf_a  = (v != 0);
            if (JsonGetInt(line, "ibf_a", v))  ibf_a  = (v != 0);
            if (JsonGetInt(line, "intr_a", v)) intr_a = (v != 0);
            if (JsonGetInt(line, "obf_b", v))  obf_b  = (v != 0);
            if (JsonGetInt(line, "ibf_b", v))  ibf_b  = (v != 0);
            if (JsonGetInt(line, "intr_b", v)) intr_b = (v != 0);

            ack_a_low = (mode_a == 2) && IsPinLow(pin_pc[6]);
            DriveAllPins(time);
        } else if (ev == "port_out") {
            std::string port;
            long v = 0;
            if (!JsonGetString(line, "port", port) || !JsonGetInt(line, "val", v)) return;
            BYTE b = (BYTE)(v & 0xFF);
            if (port == "A") {
                pa_out_val = b;
                DrivePortA(time);
            } else if (port == "B") {
                pb_out_val = b;
                DrivePortB(time);
            } else if (port == "C") {
                pc_out_val = b;
                DrivePortC(time);
            }
        } else if (ev == "handshake") {
            std::string port;
            long obf = 1, ibf = 0, intr = 0;
            if (!JsonGetString(line, "port", port)) return;
            if (port == "A") {
                if (JsonGetInt(line, "obf", obf))   obf_a  = (obf != 0);
                if (JsonGetInt(line, "ibf", ibf))   ibf_a  = (ibf != 0);
                if (JsonGetInt(line, "intr", intr)) intr_a = (intr != 0);
            } else if (port == "B") {
                if (JsonGetInt(line, "obf", obf))   obf_b  = (obf != 0);
                if (JsonGetInt(line, "ibf", ibf))   ibf_b  = (ibf != 0);
                if (JsonGetInt(line, "intr", intr)) intr_b = (intr != 0);
            }
            DrivePortC(time);
        }
    }

    void PollTcp(ABSTIME time) {
        if (!connected) {
            if (++reconnect_cooldown >= 200) {
                reconnect_cooldown = 0;
                TryConnect();
            }
            return;
        }

        char buf[1024];
        while (connected) {
            int n = recv(sock, buf, sizeof(buf), 0);
            if (n > 0) {
                rx_buf.append(buf, (size_t)n);
                size_t nl;
                while ((nl = rx_buf.find('\n')) != std::string::npos) {
                    std::string line = rx_buf.substr(0, nl);
                    if (!line.empty() && line[line.size() - 1] == '\r') {
                        line.erase(line.size() - 1);
                    }
                    rx_buf.erase(0, nl + 1);
                    if (!line.empty()) HandleJsonLine(line, time);
                }
            } else if (n == 0) {
                CloseSocket();
                break;
            } else {
                int err = WSAGetLastError();
                if (err != WSAEWOULDBLOCK) CloseSocket();
                break;
            }
        }
    }

    void SampleHandshakeAndInputs(ABSTIME time) {
        bool cur_pc4_low = IsPinLow(pin_pc[4]);
        bool cur_pc6_low = IsPinLow(pin_pc[6]);
        bool cur_pc2_low = IsPinLow(pin_pc[2]);

        /* Mode 2 real tri-state gating on PA controlled by ACK_A# (PC6) */
        if (mode_a == 2) {
            if (cur_pc6_low != ack_a_low) {
                ack_a_low = cur_pc6_low;
                DrivePortA(time);
            }
        } else {
            ack_a_low = false;
        }

        if (connected) {
            char msg[160];

            /* Mode 1 / Mode 2 Handshake pulses */
            if (mode_a == 1 && pa_in) {
                /* PC4 = STB_A# falling edge latches PA */
                if (cur_pc4_low && !prev_pc4_low) {
                    int v = SamplePortPins(pin_pa);
                    std::snprintf(msg, sizeof(msg),
                        "{\"dev\":\"%s\",\"cmd\":\"stb\",\"port\":\"A\",\"val\":%d}\n",
                        dev_name.c_str(), v);
                    SendRaw(msg);
                }
            } else if (mode_a == 1 && !pa_in) {
                /* PC6 = ACK_A# falling edge acknowledges PA output */
                if (cur_pc6_low && !prev_pc6_low) {
                    std::snprintf(msg, sizeof(msg),
                        "{\"dev\":\"%s\",\"cmd\":\"ack\",\"port\":\"A\"}\n",
                        dev_name.c_str());
                    SendRaw(msg);
                }
            } else if (mode_a == 2) {
                /* PC6 = ACK_A# rising edge releases bus and completes ACK */
                if (!cur_pc6_low && prev_pc6_low) {
                    std::snprintf(msg, sizeof(msg),
                        "{\"dev\":\"%s\",\"cmd\":\"ack\",\"port\":\"A\"}\n",
                        dev_name.c_str());
                    SendRaw(msg);
                }
                /* PC4 = STB_A# falling edge (when not driving PA) latches PA */
                if (cur_pc4_low && !prev_pc4_low && !ack_a_low) {
                    int v = SamplePortPins(pin_pa);
                    std::snprintf(msg, sizeof(msg),
                        "{\"dev\":\"%s\",\"cmd\":\"stb\",\"port\":\"A\",\"val\":%d}\n",
                        dev_name.c_str(), v);
                    SendRaw(msg);
                }
            }

            if (mode_b == 1) {
                if (pb_in && cur_pc2_low && !prev_pc2_low) {
                    int v = SamplePortPins(pin_pb);
                    std::snprintf(msg, sizeof(msg),
                        "{\"dev\":\"%s\",\"cmd\":\"stb\",\"port\":\"B\",\"val\":%d}\n",
                        dev_name.c_str(), v);
                    SendRaw(msg);
                } else if (!pb_in && cur_pc2_low && !prev_pc2_low) {
                    std::snprintf(msg, sizeof(msg),
                        "{\"dev\":\"%s\",\"cmd\":\"ack\",\"port\":\"B\"}\n",
                        dev_name.c_str());
                    SendRaw(msg);
                }
            }

            /* Level-sampled Mode 0 inputs (and remaining free input bits on PC) */
            if (mode_a == 0 && pa_in) {
                int v = SamplePortPins(pin_pa);
                if (v != last_in_pa) {
                    last_in_pa = v;
                    std::snprintf(msg, sizeof(msg),
                        "{\"dev\":\"%s\",\"cmd\":\"port_in\",\"port\":\"A\",\"val\":%d}\n",
                        dev_name.c_str(), v);
                    SendRaw(msg);
                }
            }
            if (mode_b == 0 && pb_in) {
                int v = SamplePortPins(pin_pb);
                if (v != last_in_pb) {
                    last_in_pb = v;
                    std::snprintf(msg, sizeof(msg),
                        "{\"dev\":\"%s\",\"cmd\":\"port_in\",\"port\":\"B\",\"val\":%d}\n",
                        dev_name.c_str(), v);
                    SendRaw(msg);
                }
            }
            if (pch_in || pcl_in) {
                int v = SamplePortPins(pin_pc);
                if (v != last_in_pc) {
                    last_in_pc = v;
                    std::snprintf(msg, sizeof(msg),
                        "{\"dev\":\"%s\",\"cmd\":\"port_in\",\"port\":\"C\",\"val\":%d}\n",
                        dev_name.c_str(), v);
                    SendRaw(msg);
                }
            }
        }

        prev_pc4_low = cur_pc4_low;
        prev_pc6_low = cur_pc6_low;
        prev_pc2_low = cur_pc2_low;
    }

public:
    ExtBus8255Model()
        : inst(NULL), ckt(NULL), pin_gnd(NULL), pin_vcc(NULL),
          host("127.0.0.1"), tcp_port(4242), dev_name("8255@300"),
          sock(INVALID_SOCKET), wsa_ok(false), connected(false), reconnect_cooldown(0),
          mode_a(0), mode_b(0), pa_in(true), pb_in(true), pch_in(true), pcl_in(true),
          pa_out_val(0), pb_out_val(0), pc_out_val(0),
          obf_a(true), ibf_a(false), intr_a(false),
          obf_b(true), ibf_b(false), intr_b(false),
          ack_a_low(false), prev_pc4_low(false), prev_pc6_low(false), prev_pc2_low(false),
          last_in_pa(-1), last_in_pb(-1), last_in_pc(-1) {
        for (int i = 0; i < 8; ++i) {
            pin_pa[i] = NULL;
            pin_pb[i] = NULL;
            pin_pc[i] = NULL;
        }
    }

    void Shutdown() {
        CloseSocket();
        if (wsa_ok) {
            WSACleanup();
            wsa_ok = false;
        }
    }

    INT isdigital(CHAR* /*pinname*/) {
        return 1;
    }

    VOID setup(IINSTANCE* instance, IDSIMCKT* dsim) {
        inst = instance;
        ckt = dsim;

        char pname[8];
        for (int i = 0; i < 8; ++i) {
            std::snprintf(pname, sizeof(pname), "PA%d", i);
            pin_pa[i] = inst->getdsimpin(pname, FALSE);
            std::snprintf(pname, sizeof(pname), "PB%d", i);
            pin_pb[i] = inst->getdsimpin(pname, FALSE);
            std::snprintf(pname, sizeof(pname), "PC%d", i);
            pin_pc[i] = inst->getdsimpin(pname, FALSE);
        }
        pin_gnd = inst->getdsimpin((CHAR*)"GND", FALSE);
        pin_vcc = inst->getdsimpin((CHAR*)"VCC", FALSE);

        CHAR* h = inst->getstrval((CHAR*)"HOST", (CHAR*)"127.0.0.1");
        if (h && h[0]) host = h;

        CHAR* p = inst->getstrval((CHAR*)"PORT", (CHAR*)"4242");
        if (p && p[0]) {
            int pv = std::atoi(p);
            if (pv > 0 && pv <= 65535) tcp_port = pv;
        }

        CHAR* d = inst->getstrval((CHAR*)"DEV", (CHAR*)"8255@300");
        if (d && d[0]) dev_name = d;

        WSADATA wsa;
        if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) {
            wsa_ok = true;
        }

        TryConnect();
        ckt->setcallback(POLL_PERIOD_PS, this, EV_TCP_POLL);
    }

    VOID runctrl(RUNMODES mode) {
        if (mode == RM_STOP) {
            CloseSocket();
        } else if (mode == RM_START && !connected) {
            TryConnect();
        }
    }

    VOID actuate(REALTIME /*time*/, ACTIVESTATE /*newstate*/) {}
    BOOL indicate(REALTIME /*time*/, ACTIVEDATA* /*data*/) { return FALSE; }

    VOID simulate(ABSTIME time, DSIMMODES mode) {
        if (mode == DSIMBOOT) {
            DriveAllPins(0);
            return;
        }
        SampleHandshakeAndInputs(time);
    }

    VOID callback(ABSTIME time, EVENTID eventid) {
        if (eventid == EV_TCP_POLL) {
            PollTcp(time);
            SampleHandshakeAndInputs(time);
            ckt->setcallback(time + POLL_PERIOD_PS, this, EV_TCP_POLL);
        }
    }
};

extern "C" __declspec(dllexport) IDSIMMODEL* createdsimmodel(CHAR* /*device*/, ILICENCESERVER* ils) {
    if (ils && ils->authorize(EXTBUS_VSM_KEY)) {
        return new ExtBus8255Model();
    }
    return NULL;
}

extern "C" __declspec(dllexport) VOID deletedsimmodel(IDSIMMODEL* model) {
    ExtBus8255Model* m = static_cast<ExtBus8255Model*>(model);
    if (m) {
        m->Shutdown();
        delete m;
    }
}
