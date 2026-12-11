#pragma once

/**
 * MSXGCAController.hpp
 * MSXPLAYer Game Cartridge Adapter（MGA）に挿した音源カートリッジを鳴らすコントローラ
 *
 * FITOM の書き込みを MGA のスクリプト（4 バイトの命令列）に直して貯め、BRCV で MGA の
 * バッファへ送り、BSCR で実行させる。待ちはチップの待ちの表の値でスクリプトの Wait を挟んで作る。
 * 送受信は内部のスレッドが行い、write() は貯めるだけで戻る。
 */

#include "ChipWaits.hpp"
#include "HWControllerBase.hpp"
#include "MSXGCACatalog.hpp"
#include "MSXGCAScript.hpp"
#include "MSXGCASerial.hpp"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace hw {

// FITOM のスロットひとつ。カートリッジのチップひとつに当たる
struct MSXGCASlotConfig {
    uint8_t       slotNo        = 0;
    int           cartridgeSlot = 1;  // MGA のスロット（1 か 2）
    CartridgeDef  cartridge;
    std::size_t   chipIndex     = 0;  // cartridge.chips の添字
    ChipWaitTable waits;              // 既定は待たない

    const CartridgeChip& chip() const { return cartridge.chips.at(chipIndex); }
};

class MSXGCAController : public HWControllerBase {
public:
    struct Options {
        std::chrono::milliseconds responseTimeout{3000};
        std::chrono::milliseconds resyncQuiet{300};
    };

    // MGA のバッファ（64KB）のうち、スクリプトを置く領域。BSCR は開始位置が 0 から離れるほど
    // 実行範囲が縮む（cmd_bufScript が 64KB - 開始位置 を長さとして渡す）ので、先頭寄りに置く
    static constexpr uint16_t    kRegionBase  = 0x0000;
    static constexpr uint16_t    kRegionSize  = 0x0800;
    static constexpr std::size_t kRegionCount = 8;

    // port が空なら VID:PID で MGA を探す（1 台だけ見つかったときに使う）。
    // port を指定しても、VID:PID が MGA でなければ開かずに HWError
    MSXGCAController(const std::string& port, std::vector<MSXGCASlotConfig> slots);
    MSXGCAController(const std::string& port, std::vector<MSXGCASlotConfig> slots, Options options);

    // 試験用。開いたポートを渡す
    MSXGCAController(std::unique_ptr<SerialPort> port, std::string portName,
                     std::vector<MSXGCASlotConfig> slots, Options options);

    ~MSXGCAController() override;

    void write(uint8_t slot, uint8_t addr, uint8_t data, uint8_t a_high = 0) override;
    // MGA の SRST でスロットをリセットし、カートリッジの init を送り直す。pulseUs は使わない
    void reset(unsigned int pulseUs = 10u) override;
    [[nodiscard]] bool isOpen() const noexcept override;

    // 貯めた書き込みを送り、MGA が実行し終えるまで待つ
    void flush();
    // 貯めた書き込みを送り切ってからスレッドを止め、SPOFF を送ってポートを閉じる。二度目以降は何もしない
    void shutdown();

    const std::string& portName() const { return portName_; }

private:
    struct Batch {
        MgaScript script;
        int       mgaSlot = 0;  // 0: メモリを触らない（どのスロットで実行してもよい）
    };
    struct Item {
        enum class Kind { Script, Line } kind = Kind::Script;
        Batch       batch;
        std::string line;
    };
    struct Expect {
        enum class Kind { Brcv, Bscr, Line } kind = Kind::Line;
        std::size_t region = 0;
        std::string what;
    };
    struct SlotState {
        MSXGCASlotConfig config;
        unsigned         owedUs = 0;  // 次にこのチップへ書く前に要る待ち
    };

    static std::unique_ptr<SerialPort> openMga(const std::string& port, std::string& resolved);

    void start();
    void validateSlots();

    // 同期の手続き（スレッドを動かす前と止めた後だけ使う）
    void sendLine(const std::string& line);
    std::optional<std::string> tryReadLine(std::chrono::milliseconds timeout);
    std::string readLine(std::chrono::milliseconds timeout);
    std::vector<std::string> command(const std::string& line);
    void resync();
    void fillPendingBody();
    void checkCartridges();
    void sendInitWrites();

    // スクリプトを組む（mtx_ を持って呼ぶ）
    Batch& batchFor(int mgaSlot, std::size_t room);
    void   elapse(unsigned us);
    void   emitWait(MgaScript& s, SlotState& st);
    void   emitBusWrite(int mgaSlot, BusSpace space, uint16_t address, uint8_t data, unsigned waitUs);

    // 送受信のスレッド
    void ioLoop();
    bool sendFront(std::unique_lock<std::mutex>& lk);
    void handleLine(const std::string& line);
    void fail(const std::string& what);
    void throwIfFailed() const;

    std::unique_ptr<SerialPort> port_;
    std::string                 portName_;
    Options                     options_;
    std::vector<SlotState>      slots_;

    mutable std::mutex      mtx_;
    std::condition_variable cv_;       // ioLoop を起こす
    std::condition_variable idleCv_;   // flush を起こす
    std::deque<Item>        pending_;
    std::deque<Expect>      outstanding_;
    std::vector<bool>       regionBusy_ = std::vector<bool>(kRegionCount, false);
    std::string             error_;
    bool                    stopping_ = false;
    bool                    running_  = false;
    bool                    closed_   = false;
    std::thread             thread_;

    std::vector<uint8_t> rx_;  // 届いたが行になっていないバイト
};

} // namespace hw
