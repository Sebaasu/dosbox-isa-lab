/*
 * Intel 8255A Programmable Peripheral Interface (PPI) virtual ISA device
 * Supports Mode 0, BSR (Bit Set/Reset), Mode 1 (Strobed I/O + PIC IRQ),
 * and Mode 2 (Bidirectional Bus on Port A).
 */

#ifndef DOSBOX_I8255_H
#define DOSBOX_I8255_H

#include "extbus.h"
#include "inout.h"
#include <string>

class Intel8255 : public ExtBusDevice {
private:
	Bitu base_port;
	int irq_a;
	int irq_b;
	std::string name;

	IO_ReadHandleObject read_handler;
	IO_WriteHandleObject write_handler;

	/* Control word and decoded mode fields */
	Bit8u ctrl;
	Bit8u mode_a;    /* 0, 1, or 2 */
	Bit8u mode_b;    /* 0 or 1 */
	bool pa_in;
	bool pb_in;
	bool pc_hi_in;
	bool pc_lo_in;

	/* Output latches (CPU -> pins) and external input pins (outside -> CPU) */
	Bit8u pa_out;
	Bit8u pb_out;
	Bit8u pc_out;
	Bit8u pa_in_pins;
	Bit8u pb_in_pins;
	Bit8u pc_in_pins;

	/* Mode 1 / Mode 2 input strobe latches and handshake signals */
	Bit8u pa_latch_in;
	Bit8u pb_latch_in;

	bool obf_a;      /* Active low: true = idle/empty (1), false = data ready (0) */
	bool ibf_a;      /* Active high: true = input buffer full (1) */
	bool intr_a;     /* Active high: Group A interrupt line */
	bool inte_a;     /* Mode 1 Group A interrupt enable */
	bool inte_1;     /* Mode 2 Group A output interrupt enable (PC6) */
	bool inte_2;     /* Mode 2 Group A input interrupt enable (PC4) */

	bool obf_b;      /* Active low: true = idle/empty (1), false = data ready (0) */
	bool ibf_b;      /* Active high: true = input buffer full (1) */
	bool intr_b;     /* Active high: Group B interrupt line */
	bool inte_b;     /* Mode 1 Group B interrupt enable (PC2) */

	void ResetInternalState();
	void UpdateInterrupts(bool emit_event);
	Bit8u ComputePortCRead() const;

	void EmitPortOut(const char* port_label, Bit8u val) const;
	void EmitCtrlEvent(Bit8u val, bool bsr) const;
	void EmitHandshakeEvent(const char* port_label) const;

public:
	Intel8255(Bitu base, int irq_group_a = -1, int irq_group_b = -1, const std::string& custom_name = "");
	virtual ~Intel8255();

	/* I/O Bus handlers */
	Bit8u ReadPort(Bitu offset);
	void WritePort(Bitu offset, Bit8u val);

	/* ExtBusDevice interface */
	virtual const std::string& GetName() const { return name; }
	virtual const char* GetType() const { return "8255"; }
	virtual Bitu GetBasePort() const { return base_port; }
	virtual Bitu GetPortCount() const { return 4; }
	virtual std::string BuildStateJson(unsigned long long t_us) const;
	virtual void HandleCommand(const std::string& cmd, const std::string& json_line);
};

#endif /* DOSBOX_I8255_H */
