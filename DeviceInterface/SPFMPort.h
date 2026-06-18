#pragma once

#include "Port.h"
#include "SPFMUart.h"

class CSPFMPort : public CPort
{
protected:
	CSPFMUart* parent = nullptr;
	int slot;
public:
	CSPFMPort() {};
	~CSPFMPort(void) {};
	virtual void write(uint16_t addr, uint16_t data);
	virtual void writeRaw(uint16_t addr, uint16_t data);
	virtual void writeBurst(uint16_t addr, uint8_t* data, size_t length);
	virtual uint8_t read(uint16_t addr);
	virtual uint8_t status();
	virtual void reset();
	virtual void flush() {};
	virtual std::string GetDesc();
	virtual int GetClock();
	virtual int GetPanpot();
	virtual std::string GetInterfaceDesc() = 0;
	virtual uint32_t GetPhysicalId() { return physical_id; };
	virtual void SetPhysicalId(uint32_t id) { physical_id = id; };
};