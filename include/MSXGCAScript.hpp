#pragma once

#include "MSXGCACatalog.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace hw {

// MGA のスクリプトモードの命令列。1 命令は [命令][アドレス上位][アドレス下位][データ] の 4 バイト
// （MSXPLAYer_GameAdapter の com_command.md「スクリプト形式」）
class MgaScript {
public:
    enum Op : uint8_t {
        OpNop      = 0x00,
        OpReadMem  = 0x01,
        OpWriteMem = 0x02,
        OpReadIo   = 0x03,
        OpWriteIo  = 0x04,
        OpWait     = 0x05,
        OpCompare  = 0x06,
        OpAnd      = 0x07,
        OpOr       = 0x08,
        OpXor      = 0x09,
        OpJump     = 0x0A,
        OpPush     = 0x0B,
        OpAbort    = 0xFE,
        OpEnd      = 0xFF,
    };

    static constexpr std::size_t kInstructionSize = 4;

    void write(BusSpace space, uint16_t address, uint8_t data);
    void read(BusSpace space, uint16_t address);
    // 直前の値と mask の AND が 0 なら次の命令を飛ばす
    void andMask(uint8_t mask);
    // count 命令だけ前に戻る（1〜128）
    void jumpBack(int count);
    // ファームは仕様書の「ms」ではなく µs として待つ（main.c の executeCommands）
    void waitUs(uint16_t us);
    // (読んだ値 & mask) が 0 になるまで読み直す。読み直しの回数の上限はファームの LSCR で決まり、
    // 超えるとスクリプトは FAIL で終わる
    void pollUntilClear(const BusyPoll& poll);
    void end();

    bool empty() const { return code_.empty(); }
    std::size_t size() const { return code_.size(); }
    const std::vector<uint8_t>& bytes() const { return code_; }
    // メモリを読み書きする命令を含むか（BSCR のスロットの指定が効く）
    bool usesMemory() const { return usesMemory_; }

private:
    void emit(uint8_t op, uint16_t address, uint8_t data);

    std::vector<uint8_t> code_;
    bool usesMemory_ = false;
};

} // namespace hw
