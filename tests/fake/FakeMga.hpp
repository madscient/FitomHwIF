#pragma once

// MGA（ファーム 260927、MSXPLAYer_GameAdapter の bb58f7b の FIRMWARE/main.c）の振る舞いを写した偽物。
// 出所：madscient/Y8960upd_gca の b4efaf2 の test/fake/fake_mga.*（MIT、同じ作者）を元にした。
// 写した元のファームは MIT License（Copyright (c) 2026 v9938）。LICENSE-MSXPLAYer_GameAdapter.txt
//
// ファームは受信をコア 0 で、コマンドの実行をコア 1 で行う。BRCV の本体はコア 0 が受け取った時点で
// バッファに書く。ここでは write() がコア 0 にあたり、コマンドは read() が呼ばれたときにまとめて
// 実行する。実行待ちのスクリプトがある領域へ BRCV を送ると、実行前に上書きされるのが見える。

#include "MSXGCASerial.hpp"

#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace fake {

struct BusOp {
    enum class Kind { Write, Read } kind = Kind::Write;
    bool     mem     = false;
    int      slot    = 0;  // メモリだけ。IO は 0
    uint16_t address = 0;
    uint8_t  data    = 0;
    uint64_t timeUs  = 0;  // スクリプトの Wait だけで進む時計
};

class FakeMga final : public hw::SerialPort {
public:
    void write(const uint8_t* data, std::size_t len) override;
    std::size_t read(uint8_t* buf, std::size_t len, std::chrono::milliseconds timeout) override;

    // 開いた直後に届く、前回の実行の残り
    void preload(const std::string& bytes);

    std::string schk = "0010";
    int  loopMax   = 1000;
    bool respond   = true;  // false にすると、コマンドを実行せず何も返さない
    int  commandsPerRead = 2;

    // スクリプトの読み出しの値。既定は FFh
    std::function<uint8_t(bool mem, uint16_t address)> readHook;

    // 以下は試験から読む。読む前に lock() を取る
    std::unique_lock<std::mutex> lock() { return std::unique_lock<std::mutex>(mtx_); }
    std::vector<std::string> commands;  // 実行した順
    std::vector<std::chrono::steady_clock::time_point> commandTimes;  // commands と同じ並び。実行した壁時計の時刻
    std::vector<BusOp>       bus;
    bool powered    = false;
    int  resets     = 0;
    int  scriptsRun = 0;

private:
    struct Queued {
        std::string      cmd;
        std::vector<int> args;
        std::string      line;
    };

    void parseLine(const std::string& line, const uint8_t* data, std::size_t len, std::size_t& i);
    void runQueue();
    void execute(const Queued& q);
    bool runScript(std::size_t start, int slot);
    void out(const std::string& s);

    std::mutex          mtx_;
    std::deque<uint8_t> out_;
    std::deque<Queued>  queue_;
    std::vector<uint8_t> buffer_ = std::vector<uint8_t>(0x10000, 0);
    uint64_t            clockUs_ = 0;
    // 送った応答をホストが受け取った。次のコマンドはホストの往復（1ms とみなす）の後に届いている
    bool                hostSawOutput_ = false;

    std::string line_;
    bool        crlfFlag_ = false;
    bool        binary_   = false;
    char        pendingLineEnd_ = 0;
    std::size_t binAddress_ = 0;
    std::size_t binLeft_    = 0;
    Queued      binCommand_;
};

} // namespace fake
