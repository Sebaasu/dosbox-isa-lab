/*
 * Virtual ISA Expansion Bus (ExtBus) over local TCP (JSON Lines)
 * Single-threaded, non-blocking TCP server polled from DOSBox's 1 ms tick
 * handler so all device & PIC 8259 interactions remain strictly thread-safe.
 */

#include "extbus.h"
#include "i8255.h"
#include "pic.h"
#include "timer.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <sstream>

#ifdef WIN32
	#include <winsock2.h>
	#include <ws2tcpip.h>
	typedef SOCKET ext_socket_t;
	#define EXT_INVALID_SOCKET INVALID_SOCKET
	#define EXT_CLOSE_SOCKET(s) closesocket(s)
#else
	#include <sys/types.h>
	#include <sys/socket.h>
	#include <netinet/in.h>
	#include <netinet/tcp.h>
	#include <arpa/inet.h>
	#include <fcntl.h>
	#include <unistd.h>
	#include <errno.h>
	typedef int ext_socket_t;
	#define EXT_INVALID_SOCKET (-1)
	#define EXT_CLOSE_SOCKET(s) close(s)
#endif

static const Bit16u EXTBUS_DEFAULT_TCP_PORT = 4242;
static const size_t EXTBUS_MAX_CLIENTS = 16;
static const size_t EXTBUS_MAX_LINE_LEN = 4096;

/* ---------------- Minimal JSON Helpers ---------------- */

namespace ExtBusJson {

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

bool ExtractString(const std::string& line, const char* key, std::string& out) {
	size_t pos = FindKeyColon(line, key);
	if (pos == std::string::npos || pos >= line.size() || line[pos] != '"') return false;
	pos++;
	std::string res;
	while (pos < line.size() && line[pos] != '"') {
		if (line[pos] == '\\' && pos + 1 < line.size()) {
			pos++;
		}
		res.push_back(line[pos++]);
	}
	if (pos >= line.size() || line[pos] != '"') return false;
	out = res;
	return true;
}

bool ExtractInt(const std::string& line, const char* key, long& out) {
	size_t pos = FindKeyColon(line, key);
	if (pos == std::string::npos || pos >= line.size()) return false;
	const char* start = line.c_str() + pos;
	char* endptr = NULL;
	long val = std::strtol(start, &endptr, 0);
	if (endptr == start) return false;
	out = val;
	return true;
}

bool ExtractBool(const std::string& line, const char* key, bool& out) {
	size_t pos = FindKeyColon(line, key);
	if (pos == std::string::npos || pos >= line.size()) return false;
	if (line.compare(pos, 4, "true") == 0) { out = true; return true; }
	if (line.compare(pos, 5, "false") == 0) { out = false; return true; }
	return false;
}

} /* namespace ExtBusJson */

/* ---------------- Non-blocking Socket Helpers ---------------- */

static bool SetNonBlocking(ext_socket_t s) {
#ifdef WIN32
	u_long mode = 1;
	return ioctlsocket(s, FIONBIO, &mode) == 0;
#else
	int flags = fcntl(s, F_GETFL, 0);
	if (flags < 0) return false;
	return fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
#endif
}

static void SetTcpNoDelay(ext_socket_t s) {
	int flag = 1;
	setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&flag, sizeof(flag));
}

static bool WouldBlock() {
#ifdef WIN32
	int err = WSAGetLastError();
	return (err == WSAEWOULDBLOCK || err == WSAEINPROGRESS);
#else
	return (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR);
#endif
}

static bool SendAllNonBlocking(ext_socket_t s, const char* data, size_t len) {
	size_t sent_total = 0;
	while (sent_total < len) {
#ifdef MSG_NOSIGNAL
		int flags = MSG_NOSIGNAL;
#else
		int flags = 0;
#endif
		int n = send(s, data + sent_total, (int)(len - sent_total), flags);
		if (n > 0) {
			sent_total += (size_t)n;
		} else if (n < 0 && WouldBlock()) {
			/* Drop remainder rather than stalling the DOSBox emulation loop */
			return true;
		} else {
			return false;
		}
	}
	return true;
}

/* ---------------- ExtBus Server ---------------- */

struct ExtBusClient {
	ext_socket_t fd;
	std::string rx_buf;
};

class ExtBusManager : public Module_base {
private:
	ext_socket_t listen_fd;
	std::vector<ExtBusClient> clients;
	std::vector<ExtBusDevice*> devices;
	bool wsa_started;

	void SendLineToClient(ExtBusClient& client, const std::string& json_line) {
		std::string payload = json_line;
		payload.push_back('\n');
		SendAllNonBlocking(client.fd, payload.data(), payload.size());
	}

	void SendAllStatesToClient(ExtBusClient& client) {
		unsigned long long t_us = EXTBUS_TimeUs();
		for (size_t i = 0; i < devices.size(); ++i) {
			SendLineToClient(client, devices[i]->BuildStateJson(t_us));
		}
	}

	void DispatchLine(ExtBusClient& client, const std::string& line) {
		std::string cmd;
		if (!ExtBusJson::ExtractString(line, "cmd", cmd)) {
			return;
		}
		if (cmd == "get_state") {
			std::string dev_name;
			if (ExtBusJson::ExtractString(line, "dev", dev_name)) {
				unsigned long long t_us = EXTBUS_TimeUs();
				for (size_t i = 0; i < devices.size(); ++i) {
					if (devices[i]->GetName() == dev_name) {
						SendLineToClient(client, devices[i]->BuildStateJson(t_us));
					}
				}
			} else {
				SendAllStatesToClient(client);
			}
			return;
		}
		if (cmd == "list_devices") {
			std::ostringstream oss;
			oss << "{\"t_us\":" << EXTBUS_TimeUs() << ",\"event\":\"devices\",\"devices\":[";
			for (size_t i = 0; i < devices.size(); ++i) {
				if (i > 0) oss << ",";
				oss << "{\"dev\":\"" << devices[i]->GetName()
				    << "\",\"type\":\"" << devices[i]->GetType()
				    << "\",\"base\":" << devices[i]->GetBasePort()
				    << ",\"ports\":" << devices[i]->GetPortCount() << "}";
			}
			oss << "]}";
			SendLineToClient(client, oss.str());
			return;
		}

		std::string dev_name;
		if (!ExtBusJson::ExtractString(line, "dev", dev_name)) {
			return;
		}
		for (size_t i = 0; i < devices.size(); ++i) {
			if (devices[i]->GetName() == dev_name) {
				devices[i]->HandleCommand(cmd, line);
				return;
			}
		}
	}

public:
	ExtBusManager(Section* sec, const std::string& bind_ip, Bit16u tcp_port)
		: Module_base(sec), listen_fd(EXT_INVALID_SOCKET), wsa_started(false) {
#ifdef WIN32
		WSADATA wsa;
		if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) {
			wsa_started = true;
		}
#endif
		StartServer(bind_ip, tcp_port);
	}

	~ExtBusManager() {
		for (size_t i = 0; i < devices.size(); ++i) {
			delete devices[i];
		}
		devices.clear();

		for (size_t i = 0; i < clients.size(); ++i) {
			EXT_CLOSE_SOCKET(clients[i].fd);
		}
		clients.clear();

		if (listen_fd != EXT_INVALID_SOCKET) {
			EXT_CLOSE_SOCKET(listen_fd);
			listen_fd = EXT_INVALID_SOCKET;
		}
#ifdef WIN32
		if (wsa_started) WSACleanup();
#endif
	}

	void StartServer(const std::string& bind_ip, Bit16u tcp_port) {
		listen_fd = socket(AF_INET, SOCK_STREAM, 0);
		if (listen_fd == EXT_INVALID_SOCKET) {
			LOG_MSG("EXTBUS: Failed to create TCP listening socket");
			return;
		}
		int opt = 1;
		setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, (const char*)&opt, sizeof(opt));
		SetNonBlocking(listen_fd);

		struct sockaddr_in addr;
		std::memset(&addr, 0, sizeof(addr));
		addr.sin_family = AF_INET;
		std::string eff_ip = bind_ip.empty() ? "127.0.0.1" : bind_ip;
		if (eff_ip == "0.0.0.0") {
			addr.sin_addr.s_addr = htonl(INADDR_ANY);
		} else {
			unsigned long parsed = inet_addr(eff_ip.c_str());
			if (parsed == INADDR_NONE) {
				LOG_MSG("EXTBUS WARNING: Invalid bind address '%s', falling back to 127.0.0.1", eff_ip.c_str());
				eff_ip = "127.0.0.1";
				addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
			} else {
				addr.sin_addr.s_addr = parsed;
			}
		}
		addr.sin_port = htons(tcp_port);

		if (bind(listen_fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
			LOG_MSG("EXTBUS: Failed to bind %s:%u", eff_ip.c_str(), (unsigned)tcp_port);
			EXT_CLOSE_SOCKET(listen_fd);
			listen_fd = EXT_INVALID_SOCKET;
			return;
		}
		if (listen(listen_fd, 8) < 0) {
			LOG_MSG("EXTBUS: Failed to listen on %s:%u", eff_ip.c_str(), (unsigned)tcp_port);
			EXT_CLOSE_SOCKET(listen_fd);
			listen_fd = EXT_INVALID_SOCKET;
			return;
		}
		LOG_MSG("EXTBUS: Virtual ISA bus TCP server listening on %s:%u", eff_ip.c_str(), (unsigned)tcp_port);
	}

	bool HasConflict(Bitu base, Bitu count, const std::string& dev_name) const {
		if (count == 0 || base + count > 0x10000) {
			LOG_MSG("EXTBUS ERROR: I/O range 0x%03X (%u ports) out of ISA bounds", (unsigned)base, (unsigned)count);
			return true;
		}
		Bitu end = base + count - 1;
		for (size_t i = 0; i < devices.size(); ++i) {
			Bitu d_base = devices[i]->GetBasePort();
			Bitu d_end = d_base + devices[i]->GetPortCount() - 1;
			if (!(end < d_base || base > d_end)) {
				LOG_MSG("EXTBUS ERROR: I/O port range 0x%03X..0x%03X overlaps with %s (0x%03X..0x%03X)",
					(unsigned)base, (unsigned)end,
					devices[i]->GetName().c_str(), (unsigned)d_base, (unsigned)d_end);
				return true;
			}
			if (devices[i]->GetName() == dev_name) {
				LOG_MSG("EXTBUS ERROR: Duplicate device name '%s'", dev_name.c_str());
				return true;
			}
		}
		return false;
	}

	bool RegisterDevice(ExtBusDevice* dev) {
		if (!dev) return false;
		if (HasConflict(dev->GetBasePort(), dev->GetPortCount(), dev->GetName())) {
			return false;
		}
		devices.push_back(dev);
		LOG_MSG("EXTBUS: Registered %s (%s) at I/O 0x%03X..0x%03X",
			dev->GetName().c_str(), dev->GetType(),
			(unsigned)dev->GetBasePort(),
			(unsigned)(dev->GetBasePort() + dev->GetPortCount() - 1));
		return true;
	}

	void Broadcast(const std::string& json_line) {
		if (clients.empty()) return;
		std::string payload = json_line;
		payload.push_back('\n');

		for (size_t i = 0; i < clients.size(); ) {
			if (!SendAllNonBlocking(clients[i].fd, payload.data(), payload.size())) {
				EXT_CLOSE_SOCKET(clients[i].fd);
				clients.erase(clients.begin() + i);
			} else {
				++i;
			}
		}
	}

	void Poll() {
		if (listen_fd != EXT_INVALID_SOCKET) {
			while (clients.size() < EXTBUS_MAX_CLIENTS) {
				struct sockaddr_in caddr;
				socklen_t clen = sizeof(caddr);
				ext_socket_t cfd = accept(listen_fd, (struct sockaddr*)&caddr, &clen);
				if (cfd == EXT_INVALID_SOCKET) break;
				SetNonBlocking(cfd);
				SetTcpNoDelay(cfd);
				ExtBusClient c;
				c.fd = cfd;
				clients.push_back(c);
				SendAllStatesToClient(clients.back());
			}
		}

		char buf[1024];
		for (size_t i = 0; i < clients.size(); ) {
			bool alive = true;
			while (alive) {
				int n = recv(clients[i].fd, buf, sizeof(buf), 0);
				if (n > 0) {
					clients[i].rx_buf.append(buf, (size_t)n);
					if (clients[i].rx_buf.size() > EXTBUS_MAX_LINE_LEN * 4) {
						clients[i].rx_buf.clear();
					}
					size_t nl;
					while ((nl = clients[i].rx_buf.find('\n')) != std::string::npos) {
						std::string line = clients[i].rx_buf.substr(0, nl);
						if (!line.empty() && line[line.size() - 1] == '\r') {
							line.erase(line.size() - 1);
						}
						clients[i].rx_buf.erase(0, nl + 1);
						if (!line.empty()) {
							DispatchLine(clients[i], line);
						}
					}
				} else if (n == 0) {
					alive = false;
				} else {
					if (!WouldBlock()) alive = false;
					break;
				}
			}

			if (!alive) {
				EXT_CLOSE_SOCKET(clients[i].fd);
				clients.erase(clients.begin() + i);
			} else {
				++i;
			}
		}

		for (size_t i = 0; i < devices.size(); ++i) {
			devices[i]->OnTick();
		}
	}
};

static ExtBusManager* extbus_mgr = NULL;

unsigned long long EXTBUS_TimeUs() {
	double ms = PIC_FullIndex();
	if (ms < 0.0) ms = 0.0;
	return (unsigned long long)(ms * 1000.0);
}

bool EXTBUS_RegisterDevice(ExtBusDevice* dev) {
	if (!extbus_mgr) return false;
	return extbus_mgr->RegisterDevice(dev);
}

void EXTBUS_Broadcast(const std::string& json_line) {
	if (extbus_mgr) extbus_mgr->Broadcast(json_line);
}

void EXTBUS_PollNow() {
	if (extbus_mgr) extbus_mgr->Poll();
}

static void EXTBUS_TickHandler(void) {
	if (extbus_mgr) extbus_mgr->Poll();
}

static void EXTBUS_ShutDown(Section* /*sec*/) {
	TIMER_DelTickHandler(&EXTBUS_TickHandler);
	if (extbus_mgr) {
		delete extbus_mgr;
		extbus_mgr = NULL;
	}
}

/* ---------------- Slot Config Parser ---------------- */

static std::string ToLower(const std::string& s) {
	std::string res = s;
	for (size_t i = 0; i < res.size(); ++i) {
		res[i] = (char)std::tolower((unsigned char)res[i]);
	}
	return res;
}

static bool ParsePortAddr(const std::string& raw, Bitu& out) {
	if (raw.empty()) return false;
	std::string s = ToLower(raw);
	int base = 10;
	if (s.size() > 2 && s[0] == '0' && s[1] == 'x') {
		base = 16;
		s = s.substr(2);
	} else if (s[s.size() - 1] == 'h') {
		base = 16;
		s.erase(s.size() - 1);
	}
	if (s.empty()) return false;
	char* endptr = NULL;
	unsigned long val = std::strtoul(s.c_str(), &endptr, base);
	if (*endptr != '\0' || val > 0xFFFF) return false;
	out = (Bitu)val;
	return true;
}

static bool ParseIrq(const std::string& raw, int& out) {
	std::string s = ToLower(raw);
	if (s == "none" || s == "off" || s == "-1") {
		out = -1;
		return true;
	}
	if (s.empty()) return false;
	char* endptr = NULL;
	long val = std::strtol(s.c_str(), &endptr, 10);
	if (*endptr != '\0' || val < 0 || val > 15) return false;
	out = (int)val;
	return true;
}

static void ConfigureSlot(ExtBusManager* mgr, int slot_num, const std::string& spec) {
	std::istringstream iss(spec);
	std::string type_tok;
	if (!(iss >> type_tok)) return;

	std::string dev_type = ToLower(type_tok);
	if (dev_type == "none" || dev_type == "off" || dev_type == "empty") {
		return;
	}

	if (dev_type == "8255" || dev_type == "8255a") {
		Bitu base = 0x300;
		int irq_a = -1;
		int irq_b = -1;
		std::string custom_name;

		std::string tok;
		while (iss >> tok) {
			size_t eq = tok.find('=');
			if (eq == std::string::npos) {
				LOG_MSG("EXTBUS WARNING: slot%d ignoring malformed option '%s'", slot_num, tok.c_str());
				continue;
			}
			std::string key = ToLower(tok.substr(0, eq));
			std::string val = tok.substr(eq + 1);
			if (key == "base") {
				if (!ParsePortAddr(val, base)) {
					LOG_MSG("EXTBUS ERROR: slot%d invalid base address '%s'", slot_num, val.c_str());
					return;
				}
			} else if (key == "irq_a") {
				if (!ParseIrq(val, irq_a)) {
					LOG_MSG("EXTBUS ERROR: slot%d invalid irq_a '%s'", slot_num, val.c_str());
					return;
				}
			} else if (key == "irq_b") {
				if (!ParseIrq(val, irq_b)) {
					LOG_MSG("EXTBUS ERROR: slot%d invalid irq_b '%s'", slot_num, val.c_str());
					return;
				}
			} else if (key == "name") {
				if (!val.empty()) custom_name = val;
			} else {
				LOG_MSG("EXTBUS WARNING: slot%d unknown option '%s'", slot_num, tok.c_str());
			}
		}

		std::string eff_name = custom_name;
		if (eff_name.empty()) {
			char nbuf[32];
			std::snprintf(nbuf, sizeof(nbuf), "8255@%03X", (unsigned)base);
			eff_name = nbuf;
		}
		if (mgr->HasConflict(base, 4, eff_name)) {
			LOG_MSG("EXTBUS ERROR: slot%d skipped due to conflict", slot_num);
			return;
		}

		Intel8255* ppi = new Intel8255(base, irq_a, irq_b, custom_name);
		if (!mgr->RegisterDevice(ppi)) {
			delete ppi;
		}
		return;
	}

	LOG_MSG("EXTBUS ERROR: slot%d unknown device type '%s'", slot_num, type_tok.c_str());
}

void EXTBUS_Init(Section* sec) {
	Section_prop* prop = static_cast<Section_prop*>(sec);
	if (!prop->Get_bool("enabled")) {
		LOG_MSG("EXTBUS: Disabled by configuration");
		return;
	}

	std::string bind_ip = prop->Get_string("bind");
	Bit16u tcp_port = (Bit16u)prop->Get_int("tcp_port");

	const char* env_port = std::getenv("EXTBUS_PORT");
	if (env_port && env_port[0]) {
		long p = std::strtol(env_port, NULL, 10);
		if (p > 0 && p <= 65535) tcp_port = (Bit16u)p;
	}

	extbus_mgr = new ExtBusManager(sec, bind_ip, tcp_port);

	const char* slot_keys[] = {
		"slot1", "slot2", "slot3", "slot4", "slot5", "slot6", "slot7", "slot8"
	};
	for (int i = 0; i < 8; ++i) {
		ConfigureSlot(extbus_mgr, i + 1, prop->Get_string(slot_keys[i]));
	}

	TIMER_AddTickHandler(&EXTBUS_TickHandler);
	sec->AddDestroyFunction(&EXTBUS_ShutDown);
}
