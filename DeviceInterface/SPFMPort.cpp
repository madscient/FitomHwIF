#include "SPFMPort.h"
#include <boost/format.hpp>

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

void CSPFMPort::reset()
{
    if (parent != nullptr) {
        parent->reset();
    }
}

std::string CSPFMPort::GetDesc()
{
    if (parent != nullptr) {
        return (boost::format("%1%: Slot%2%") % parent->GetDesc() % slot).str();
    }
    return std::string();
}

std::string CSPFMPort::GetInterfaceDesc()
{
    if (parent != nullptr) {
        return parent->GetDesc();
    }
    return std::string();
}