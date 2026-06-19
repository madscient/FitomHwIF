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
	virtual uint8_t read(uint16_t addr) { return 0; };
	virtual uint8_t status() { return 0; };
	virtual void reset();
	virtual void flush() {};
	virtual std::string GetDesc();
	virtual int GetClock();
	virtual int GetPanpot();
	virtual std::string GetInterfaceDesc();
};