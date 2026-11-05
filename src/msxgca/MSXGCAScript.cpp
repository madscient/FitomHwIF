#include "MSXGCAScript.hpp"

namespace hw {

void MgaScript::emit(uint8_t op, uint16_t address, uint8_t data)
{
    code_.push_back(op);
    code_.push_back(static_cast<uint8_t>(address >> 8));
    code_.push_back(static_cast<uint8_t>(address & 0xFF));
    code_.push_back(data);
}

void MgaScript::write(BusSpace space, uint16_t address, uint8_t data)
{
    if (space == BusSpace::Mem) usesMemory_ = true;
    emit(space == BusSpace::Mem ? OpWriteMem : OpWriteIo, address, data);
}

void MgaScript::read(BusSpace space, uint16_t address)
{
    if (space == BusSpace::Mem) usesMemory_ = true;
    emit(space == BusSpace::Mem ? OpReadMem : OpReadIo, address, 0);
}

void MgaScript::andMask(uint8_t mask) { emit(OpAnd, 0, mask); }

void MgaScript::jumpBack(int count)
{
    if (count < 1 || count > 128) throw HWError("MgaScript: jump out of range");
    emit(OpJump, 0, static_cast<uint8_t>(0x100 - count));
}

void MgaScript::waitUs(uint16_t us) { emit(OpWait, us, 0); }

void MgaScript::pollUntilClear(const BusyPoll& poll)
{
    // 読む → AND が 0 なら JMP を飛ばして抜ける → 0 でなければ JMP で読み直しへ戻る
    read(poll.space, poll.address);
    andMask(poll.mask);
    jumpBack(2);
}

void MgaScript::end() { emit(OpEnd, 0, 0); }

} // namespace hw
