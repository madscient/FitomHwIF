#include "SPFMPort.h"

void CSPFMPort::write(uint16_t addr, uint16_t data)
{
    if (parent != nullptr) {
        parent->write(slot, (addr >> 7) & 0xfe, addr & 0xff);
        parent->write(slot, (addr >> 7) | 0x01, data & 0xff);
    }
}

void CSPFMPort::writeRaw(uint16_t addr, uint16_t data)
{
    if (parent != nullptr) {
        parent->write(slot, addr & 0xff, data & 0xff);
    }
}

