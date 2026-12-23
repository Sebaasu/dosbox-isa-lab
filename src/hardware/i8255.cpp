/*
 * Intel 8255A Programmable Peripheral Interface (PPI) virtual ISA device
 */

#include "i8255.h"
#include "pic.h"

#include <cstdio>
#include <sstream>
#include <map>

static std::map<Bitu, Intel8255*> i8255_port_map;

static Bitu I8255_ReadTrampoline(Bitu port, Bitu /*iolen*/) {
	std::map<Bitu, Intel8255*>::iterator it = i8255_port_map.find(port);
	if (it == i8255_port_map.end()) return 0xFF;
	return it->second->ReadPort(port - it->second->GetBasePort());
}

static void I8255_WriteTrampoline(Bitu port, Bitu val, Bitu /*iolen*/) {
	std::map<Bitu, Intel8255*>::iterator it = i8255_port_map.find(port);
	if (it == i8255_port_map.end()) return;
	it->second->WritePort(port - it->second->GetBasePort(), (Bit8u)(val & 0xFF));
}

Intel8255::Intel8255(Bitu base, int irq_group_a, int irq_group_b, const std::string& custom_name)
	: base_port(base), irq_a(irq_group_a), irq_b(irq_group_b),
	  pa_in_pins(0), pb_in_pins(0), pc_in_pins(0),
	  intr_a(false), intr_b(false) {

	if (!custom_name.empty()) {
		name = custom_name;
	} else {
		char buf[32];
		std::snprintf(buf, sizeof(buf), "8255@%03X", (unsigned)base_port);
		name = buf;
	}

	/* Power-on reset: Mode 0, all ports configured as inputs (0x9B) */
	ctrl = 0x9B;
	mode_a = 0;
	mode_b = 0;
	pa_in = true;
	pb_in = true;
	pc_hi_in = true;
	pc_lo_in = true;
	ResetInternalState();

	for (Bitu i = 0; i < 4; ++i) {
		i8255_port_map[base_port + i] = this;
	}
	read_handler.Install(base_port, &I8255_ReadTrampoline, IO_MB, 4);
	write_handler.Install(base_port, &I8255_WriteTrampoline, IO_MB, 4);
}

Intel8255::~Intel8255() {
	if (intr_a && irq_a >= 0) PIC_DeActivateIRQ((Bitu)irq_a);
	if (intr_b && irq_b >= 0) PIC_DeActivateIRQ((Bitu)irq_b);
	for (Bitu i = 0; i < 4; ++i) {
		i8255_port_map.erase(base_port + i);
	}
}

void Intel8255::ResetInternalState() {
	pa_out = 0;
	pb_out = 0;
	pc_out = 0;
	pa_latch_in = 0;
	pb_latch_in = 0;

	obf_a = true;
	ibf_a = false;
	inte_a = false;
	inte_1 = false;
	inte_2 = false;

	obf_b = true;
	ibf_b = false;
	inte_b = false;

	if (intr_a && irq_a >= 0) PIC_DeActivateIRQ((Bitu)irq_a);
	if (intr_b && irq_b >= 0) PIC_DeActivateIRQ((Bitu)irq_b);
	intr_a = false;
	intr_b = false;
}

void Intel8255::UpdateInterrupts(bool emit_event) {
	bool new_intr_a = false;
	if (mode_a == 1) {
		if (pa_in) new_intr_a = (ibf_a && inte_a);
		else       new_intr_a = (obf_a && inte_a);
	} else if (mode_a == 2) {
		new_intr_a = (obf_a && inte_1) || (ibf_a && inte_2);
	}

	bool new_intr_b = false;
	if (mode_b == 1) {
		if (pb_in) new_intr_b = (ibf_b && inte_b);
		else       new_intr_b = (obf_b && inte_b);
	}

	bool changed_a = (new_intr_a != intr_a);
	bool changed_b = (new_intr_b != intr_b);

	intr_a = new_intr_a;
	intr_b = new_intr_b;

	if (changed_a && irq_a >= 0) {
		if (intr_a) PIC_ActivateIRQ((Bitu)irq_a);
		else        PIC_DeActivateIRQ((Bitu)irq_a);
	}
	if (changed_b && irq_b >= 0) {
		if (intr_b) PIC_ActivateIRQ((Bitu)irq_b);
		else        PIC_DeActivateIRQ((Bitu)irq_b);
	}

	if (emit_event) {
		if (changed_a) EmitHandshakeEvent("A");
		if (changed_b) EmitHandshakeEvent("B");
	}
}

Bit8u Intel8255::ComputePortCRead() const {
	Bit8u hi = pc_hi_in ? (pc_in_pins & 0xF0) : (pc_out & 0xF0);
	Bit8u lo = pc_lo_in ? (pc_in_pins & 0x0F) : (pc_out & 0x0F);
	Bit8u val = (Bit8u)(hi | lo);

	/* Overlay Mode 1 / Mode 2 status bits per Intel 8255A datasheet */
	if (mode_a == 1) {
		if (pa_in) {
			/* PC5 = IBF_A, PC4 = INTE_A, PC3 = INTR_A; PC6..7 remain normal I/O */
			val = (Bit8u)((val & ~0x38)
				| (ibf_a  ? 0x20 : 0)
				| (inte_a ? 0x10 : 0)
				| (intr_a ? 0x08 : 0));
		} else {
			/* PC7 = OBF_A#, PC6 = INTE_A, PC3 = INTR_A; PC4..5 remain normal I/O */
			val = (Bit8u)((val & ~0xC8)
				| (obf_a  ? 0x80 : 0)
				| (inte_a ? 0x40 : 0)
				| (intr_a ? 0x08 : 0));
		}
	} else if (mode_a == 2) {
		/* PC7 = OBF_A#, PC6 = INTE_1, PC5 = IBF_A, PC4 = INTE_2, PC3 = INTR_A */
		val = (Bit8u)((val & ~0xF8)
			| (obf_a  ? 0x80 : 0)
			| (inte_1 ? 0x40 : 0)
			| (ibf_a  ? 0x20 : 0)
			| (inte_2 ? 0x10 : 0)
			| (intr_a ? 0x08 : 0));
	}

	if (mode_b == 1) {
		if (pb_in) {
			/* PC2 = INTE_B, PC1 = IBF_B, PC0 = INTR_B */
			val = (Bit8u)((val & ~0x07)
				| (inte_b ? 0x04 : 0)
				| (ibf_b  ? 0x02 : 0)
				| (intr_b ? 0x01 : 0));
		} else {
			/* PC2 = INTE_B, PC1 = OBF_B#, PC0 = INTR_B */
			val = (Bit8u)((val & ~0x07)
				| (inte_b ? 0x04 : 0)
				| (obf_b  ? 0x02 : 0)
				| (intr_b ? 0x01 : 0));
		}
	}

	return val;
}

Bit8u Intel8255::ReadPort(Bitu offset) {
	/* Drain any pending external TCP inputs before CPU samples the pins */
	EXTBUS_PollNow();

	switch (offset) {
	case 0: /* Port A */
		if (mode_a == 0) {
			return pa_in ? pa_in_pins : pa_out;
		} else if (mode_a == 1) {
			if (pa_in) {
				Bit8u data = pa_latch_in;
				ibf_a = false;
				UpdateInterrupts(false);
				EmitHandshakeEvent("A");
				return data;
			}
			return pa_out;
		} else { /* Mode 2 bidirectional */
			Bit8u data = pa_latch_in;
			ibf_a = false;
			UpdateInterrupts(false);
			EmitHandshakeEvent("A");
			return data;
		}

	case 1: /* Port B */
		if (mode_b == 0) {
			return pb_in ? pb_in_pins : pb_out;
		} else {
			if (pb_in) {
				Bit8u data = pb_latch_in;
				ibf_b = false;
				UpdateInterrupts(false);
				EmitHandshakeEvent("B");
				return data;
			}
			return pb_out;
		}

	case 2: /* Port C / Status Word */
		return ComputePortCRead();

	case 3: /* Control register is write-only on genuine Intel 8255A */
	default:
		return 0xFF;
	}
}

void Intel8255::WritePort(Bitu offset, Bit8u val) {
	switch (offset) {
	case 0: /* Port A */
		pa_out = val;
		if (mode_a == 0) {
			if (!pa_in) EmitPortOut("A", pa_out);
		} else if (mode_a == 1) {
			if (!pa_in) {
				obf_a = false;
				UpdateInterrupts(false);
				EmitPortOut("A", pa_out);
				EmitHandshakeEvent("A");
			}
		} else { /* Mode 2 */
			obf_a = false;
			UpdateInterrupts(false);
			EmitPortOut("A", pa_out);
			EmitHandshakeEvent("A");
		}
		break;

	case 1: /* Port B */
		pb_out = val;
		if (mode_b == 0) {
			if (!pb_in) EmitPortOut("B", pb_out);
		} else {
			if (!pb_in) {
				obf_b = false;
				UpdateInterrupts(false);
				EmitPortOut("B", pb_out);
				EmitHandshakeEvent("B");
			}
		}
		break;

	case 2: /* Port C */
		if (!pc_hi_in) pc_out = (Bit8u)((pc_out & 0x0F) | (val & 0xF0));
		if (!pc_lo_in) pc_out = (Bit8u)((pc_out & 0xF0) | (val & 0x0F));
		EmitPortOut("C", ComputePortCRead());
		break;

	case 3: /* Control Word or BSR */
		if ((val & 0x80) == 0) {
			/* BSR (Bit Set / Reset) on Port C */
			Bit8u bit = (val >> 1) & 0x07;
			bool set = (val & 0x01) != 0;
			if (set) pc_out |= (Bit8u)(1u << bit);
			else     pc_out &= (Bit8u)~(1u << bit);

			/* Update INTE flip-flops mapped to PC bits in Mode 1 / Mode 2 */
			if (mode_a == 1) {
				if (pa_in && bit == 4)  inte_a = set;
				if (!pa_in && bit == 6) inte_a = set;
			} else if (mode_a == 2) {
				if (bit == 6) inte_1 = set;
				if (bit == 4) inte_2 = set;
			}
			if (mode_b == 1 && bit == 2) {
				inte_b = set;
			}

			EmitCtrlEvent(val, true);
			EmitPortOut("C", ComputePortCRead());
			UpdateInterrupts(true);
		} else {
			/* Mode Set */
			ctrl = val;
			Bit8u ma = (val >> 5) & 0x03;
			mode_a   = (ma >= 2) ? 2 : ma;
			pa_in    = (val & 0x10) != 0;
			pc_hi_in = (val & 0x08) != 0;
			mode_b   = (val & 0x04) ? 1 : 0;
			pb_in    = (val & 0x02) != 0;
			pc_lo_in = (val & 0x01) != 0;

			ResetInternalState();
			EmitCtrlEvent(val, false);
		}
		break;
	}
}

/* ---------------- JSON Serialization & External Commands ---------------- */

std::string Intel8255::BuildStateJson(unsigned long long t_us) const {
	const char* dir_a = (mode_a == 2) ? "BIDIR" : (pa_in ? "IN" : "OUT");
	const char* dir_b = pb_in ? "IN" : "OUT";
	const char* dir_ch = pc_hi_in ? "IN" : "OUT";
	const char* dir_cl = pc_lo_in ? "IN" : "OUT";

	Bit8u pa_vis = (mode_a == 0) ? (pa_in ? pa_in_pins : pa_out)
	                             : (pa_in ? pa_latch_in : pa_out);
	Bit8u pb_vis = (mode_b == 0) ? (pb_in ? pb_in_pins : pb_out)
	                             : (pb_in ? pb_latch_in : pb_out);
	Bit8u pc_vis = ComputePortCRead();

	std::ostringstream oss;
	oss << "{\"t_us\":" << t_us
	    << ",\"dev\":\"" << name << "\""
	    << ",\"event\":\"state\""
	    << ",\"pa\":" << (unsigned)pa_vis
	    << ",\"pb\":" << (unsigned)pb_vis
	    << ",\"pc\":" << (unsigned)pc_vis
	    << ",\"ctrl\":" << (unsigned)ctrl
	    << ",\"mode_a\":" << (unsigned)mode_a
	    << ",\"mode_b\":" << (unsigned)mode_b
	    << ",\"dir_a\":\"" << dir_a << "\""
	    << ",\"dir_b\":\"" << dir_b << "\""
	    << ",\"dir_ch\":\"" << dir_ch << "\""
	    << ",\"dir_cl\":\"" << dir_cl << "\""
	    << ",\"obf_a\":" << (obf_a ? 1 : 0)
	    << ",\"ibf_a\":" << (ibf_a ? 1 : 0)
	    << ",\"intr_a\":" << (intr_a ? 1 : 0)
	    << ",\"obf_b\":" << (obf_b ? 1 : 0)
	    << ",\"ibf_b\":" << (ibf_b ? 1 : 0)
	    << ",\"intr_b\":" << (intr_b ? 1 : 0)
	    << ",\"irq_a\":" << irq_a
	    << ",\"irq_b\":" << irq_b
	    << "}";
	return oss.str();
}

void Intel8255::EmitPortOut(const char* port_label, Bit8u val) const {
	std::ostringstream oss;
	oss << "{\"t_us\":" << EXTBUS_TimeUs()
	    << ",\"dev\":\"" << name << "\""
	    << ",\"event\":\"port_out\""
	    << ",\"port\":\"" << port_label << "\""
	    << ",\"val\":" << (unsigned)val << "}";
	EXTBUS_Broadcast(oss.str());
}

void Intel8255::EmitCtrlEvent(Bit8u val, bool bsr) const {
	const char* dir_a = (mode_a == 2) ? "BIDIR" : (pa_in ? "IN" : "OUT");
	const char* dir_b = pb_in ? "IN" : "OUT";
	const char* dir_ch = pc_hi_in ? "IN" : "OUT";
	const char* dir_cl = pc_lo_in ? "IN" : "OUT";

	std::ostringstream oss;
	oss << "{\"t_us\":" << EXTBUS_TimeUs()
	    << ",\"dev\":\"" << name << "\""
	    << ",\"event\":\"ctrl\""
	    << ",\"val\":" << (unsigned)val
	    << ",\"bsr\":" << (bsr ? "true" : "false")
	    << ",\"mode_a\":" << (unsigned)mode_a
	    << ",\"mode_b\":" << (unsigned)mode_b
	    << ",\"dir_a\":\"" << dir_a << "\""
	    << ",\"dir_b\":\"" << dir_b << "\""
	    << ",\"dir_ch\":\"" << dir_ch << "\""
	    << ",\"dir_cl\":\"" << dir_cl << "\"}";
	EXTBUS_Broadcast(oss.str());
}

void Intel8255::EmitHandshakeEvent(const char* port_label) const {
	bool is_a = (port_label[0] == 'A');
	std::ostringstream oss;
	oss << "{\"t_us\":" << EXTBUS_TimeUs()
	    << ",\"dev\":\"" << name << "\""
	    << ",\"event\":\"handshake\""
	    << ",\"port\":\"" << port_label << "\""
	    << ",\"obf\":" << ((is_a ? obf_a : obf_b) ? 1 : 0)
	    << ",\"ibf\":" << ((is_a ? ibf_a : ibf_b) ? 1 : 0)
	    << ",\"intr\":" << ((is_a ? intr_a : intr_b) ? 1 : 0) << "}";
	EXTBUS_Broadcast(oss.str());
}

void Intel8255::HandleCommand(const std::string& cmd, const std::string& json_line) {
	std::string port;
	ExtBusJson::ExtractString(json_line, "port", port);
	long val = 0;
	bool has_val = ExtBusJson::ExtractInt(json_line, "val", val);

	if (cmd == "port_in" && has_val) {
		Bit8u b = (Bit8u)(val & 0xFF);
		if (port == "A")      pa_in_pins = b;
		else if (port == "B") pb_in_pins = b;
		else if (port == "C") pc_in_pins = b;
		return;
	}

	if (cmd == "stb") {
		/* External peripheral strobes data into Port A or B (Mode 1 Input or Mode 2) */
		if (port == "A" && ((mode_a == 1 && pa_in) || mode_a == 2)) {
			if (has_val) pa_in_pins = (Bit8u)(val & 0xFF);
			pa_latch_in = pa_in_pins;
			ibf_a = true;
			UpdateInterrupts(false);
			EmitHandshakeEvent("A");
		} else if (port == "B" && mode_b == 1 && pb_in) {
			if (has_val) pb_in_pins = (Bit8u)(val & 0xFF);
			pb_latch_in = pb_in_pins;
			ibf_b = true;
			UpdateInterrupts(false);
			EmitHandshakeEvent("B");
		}
		return;
	}

	if (cmd == "ack") {
		/* External peripheral acknowledges reading Port A or B (Mode 1 Output or Mode 2) */
		if (port == "A" && ((mode_a == 1 && !pa_in) || mode_a == 2)) {
			obf_a = true;
			UpdateInterrupts(false);
			EmitHandshakeEvent("A");
		} else if (port == "B" && mode_b == 1 && !pb_in) {
			obf_b = true;
			UpdateInterrupts(false);
			EmitHandshakeEvent("B");
		}
		return;
	}
}
