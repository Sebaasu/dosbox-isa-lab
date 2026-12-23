/*
 * Virtual ISA Expansion Bus (ExtBus) over local TCP (JSON Lines)
 * Provides a clean slot abstraction to attach classic Intel peripherals
 * (8255 PPI, 8251 USART, etc.) to DOSBox's I/O bus and expose their pins
 * and frames to external tools (Python, Proteus bridges, logic analyzers).
 */

#ifndef DOSBOX_EXTBUS_H
#define DOSBOX_EXTBUS_H

#include "dosbox.h"
#include "setup.h"
#include <string>
#include <vector>

/* Minimal dependency-free JSON helpers for flat JSON Lines commands */
namespace ExtBusJson {
	bool ExtractString(const std::string& line, const char* key, std::string& out);
	bool ExtractInt(const std::string& line, const char* key, long& out);
	bool ExtractBool(const std::string& line, const char* key, bool& out);
}

/* Abstract base class for any virtual ISA peripheral plugged into ExtBus */
class ExtBusDevice {
public:
	virtual ~ExtBusDevice() {}
	virtual const std::string& GetName() const = 0;
	virtual const char* GetType() const = 0;
	virtual Bitu GetBasePort() const = 0;
	virtual Bitu GetPortCount() const = 0;
	virtual std::string BuildStateJson(unsigned long long t_us) const = 0;
	virtual void HandleCommand(const std::string& cmd, const std::string& json_line) = 0;
	virtual void OnTick() {}
};

/* Global ExtBus API */
unsigned long long EXTBUS_TimeUs();
bool EXTBUS_RegisterDevice(ExtBusDevice* dev);
void EXTBUS_Broadcast(const std::string& json_line);
void EXTBUS_PollNow();

/* Called from DOSBOX_Init */
void EXTBUS_Init(Section* sec);

#endif /* DOSBOX_EXTBUS_H */
