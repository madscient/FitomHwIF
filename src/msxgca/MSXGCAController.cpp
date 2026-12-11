#include "MSXGCAController.hpp"

#include <algorithm>
#include <cstdio>
#include <set>

namespace hw {

namespace {

using namespace std::chrono_literals;

std::string hex(unsigned v)
{
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%X", v);
    return buf;
}

// 応答の終端。ファームの綴りのまま（main.c の core1_entry）
enum class Term { None, Ok, Fail, BadParameter, UnknownError, UnknownCommand };

Term terminatorOf(const std::string& line)
{
    if (line == "OK") return Term::Ok;
    if (line == "FAIL") return Term::Fail;
    if (line == "Bad Parameter") return Term::BadParameter;
    if (line == "Unknow Error") return Term::UnknownError;
    if (line.rfind("Unknown command:", 0) == 0) return Term::UnknownCommand;
    return Term::None;
}

// 1 回の書き込みで足す命令の上限：ビジーの読み直し 3 ＋ 待ち 1 ＋ 書き込み 1 ＋ 待ち 1 ＋ 書き込み 1
constexpr std::size_t kMaxBytesPerWrite = 7 * MgaScript::kInstructionSize;

// fillPendingBody が埋める残りは、このコントローラが送る束の本体 (kRegionSize まで) に限る。
// BRCV の行の CR が USB のパケットの境目に来ると、ファームは続く LF を 1 バイト読み飛ばすので、1 塊ぶん余らせる
constexpr std::size_t kFillChunk = 64;
constexpr std::size_t kFillMax   = MSXGCAController::kRegionSize + kFillChunk;
constexpr auto        kFillPoll  = 20ms;

} // namespace

// ─────────────────────────────────────────────────────────────────────────────
// 開く・閉じる
// ─────────────────────────────────────────────────────────────────────────────

MSXGCAController::MSXGCAController(const std::string& port, std::vector<MSXGCASlotConfig> slots)
    : MSXGCAController(port, std::move(slots), Options{})
{
}

MSXGCAController::MSXGCAController(const std::string& port, std::vector<MSXGCASlotConfig> slots, Options options)
    : options_(options)
{
    for (auto& s : slots) slots_.push_back({std::move(s), 0});
    validateSlots();
    port_ = openMga(port, portName_);
    start();
}

MSXGCAController::MSXGCAController(std::unique_ptr<SerialPort> port, std::string portName,
                                   std::vector<MSXGCASlotConfig> slots, Options options)
    : port_(std::move(port)), portName_(std::move(portName)), options_(options)
{
    for (auto& s : slots) slots_.push_back({std::move(s), 0});
    validateSlots();
    start();
}

MSXGCAController::~MSXGCAController()
{
    try { shutdown(); } catch (...) {}
}

std::unique_ptr<SerialPort> MSXGCAController::openMga(const std::string& port, std::string& resolved)
{
    // MGA 以外のポートには何も送らない。名前で指定されても、VID:PID が MGA のものに限って開く
    const auto found = findMgaPorts();
    if (port.empty()) {
        if (found.empty()) throw HWError("MSXGCA: no MGA found");
        if (found.size() > 1) {
            std::string names;
            for (const auto& f : found) names += " " + f.name;
            throw HWError("MSXGCA: more than one MGA found; specify \"port\":" + names);
        }
        resolved = found.front().name;
    } else {
        auto it = std::find_if(found.begin(), found.end(),
                               [&](const SerialPortInfo& f) { return sameSerialPort(port, f.name); });
        if (it == found.end()) throw HWError("MSXGCA: " + port + " is not an MGA");
        resolved = it->name;
    }
    return openSerialPort(resolved);
}

void MSXGCAController::validateSlots()
{
    if (slots_.empty()) throw HWError("MSXGCA: no slots");
    std::set<uint8_t> seen;
    for (const auto& s : slots_) {
        if (!seen.insert(s.config.slotNo).second)
            throw HWError("MSXGCA: duplicate slot " + std::to_string(s.config.slotNo));
        if (s.config.cartridgeSlot != 1 && s.config.cartridgeSlot != 2)
            throw HWError("MSXGCA: cartridge_slot must be 1 or 2");
        if (s.config.chipIndex >= s.config.cartridge.chips.size())
            throw HWError("MSXGCA: chip index out of range");
    }
    // 同じ MGA のスロットに違うカートリッジは挿せない
    for (const auto& a : slots_)
        for (const auto& b : slots_)
            if (a.config.cartridgeSlot == b.config.cartridgeSlot &&
                a.config.cartridge.name != b.config.cartridge.name)
                throw HWError("MSXGCA: cartridge_slot " + std::to_string(a.config.cartridgeSlot) +
                              " has both " + a.config.cartridge.name + " and " + b.config.cartridge.name);
}

void MSXGCAController::start()
{
    resync();
    checkCartridges();
    (void)command("SPON");
    unsigned waitMs = 0;
    for (const auto& s : slots_) waitMs = std::max(waitMs, s.config.cartridge.powerOnWaitMs);
    // Y8960 は電源を入れてから立ち上がるまで SRST が効かない (SPON の直後の SRST では OPL2 が電源投入の状態のまま残った)。
    // SRST の後にも立ち上がりの間があるので、init の前にもう一度待つ
    if (waitMs > 0) std::this_thread::sleep_for(std::chrono::milliseconds(waitMs));
    // SPON だけではチップがリセットされない (FS-CA1 の Y8950 は電源投入の状態のまま残った)。
    // init の書き込みはリセットで消えるので、SRST はその前に送る
    (void)command("SRST");
    if (waitMs > 0) std::this_thread::sleep_for(std::chrono::milliseconds(waitMs));

    running_ = true;
    thread_ = std::thread([this] { ioLoop(); });
    try {
        sendInitWrites();
        flush();
    } catch (...) {
        try { shutdown(); } catch (...) {}
        throw;
    }
}

void MSXGCAController::shutdown()
{
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (closed_) return;
        closed_ = true;
        stopping_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    {
        std::lock_guard<std::mutex> lk(mtx_);
        running_ = false;
    }
    if (port_) {
        try { (void)command("SPOFF"); } catch (...) {}
        port_.reset();
    }
}

bool MSXGCAController::isOpen() const noexcept
{
    std::lock_guard<std::mutex> lk(mtx_);
    return port_ && !closed_ && error_.empty();
}

// ─────────────────────────────────────────────────────────────────────────────
// 同期の手続き
// ─────────────────────────────────────────────────────────────────────────────

void MSXGCAController::sendLine(const std::string& line)
{
    std::string s = line + "\r\n";
    port_->write(reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

std::optional<std::string> MSXGCAController::tryReadLine(std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for (;;) {
        auto lf = std::find(rx_.begin(), rx_.end(), static_cast<uint8_t>('\n'));
        if (lf != rx_.end()) {
            std::string line(rx_.begin(), lf);
            rx_.erase(rx_.begin(), lf + 1);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            return line;
        }
        auto now = std::chrono::steady_clock::now();
        if (now >= deadline) return std::nullopt;
        uint8_t buf[512];
        auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
        std::size_t n = port_->read(buf, sizeof(buf), std::max(left, 1ms));
        rx_.insert(rx_.end(), buf, buf + n);
    }
}

std::string MSXGCAController::readLine(std::chrono::milliseconds timeout)
{
    if (auto line = tryReadLine(timeout)) return *line;
    throw HWError("MSXGCA: timed out waiting for a response");
}

std::vector<std::string> MSXGCAController::command(const std::string& line)
{
    sendLine(line);
    std::vector<std::string> lines;
    for (;;) {
        std::string l = readLine(options_.responseTimeout);
        Term t = terminatorOf(l);
        if (t == Term::Ok) return lines;
        if (t != Term::None) throw HWError("MSXGCA: " + line + " -> " + l);
        lines.push_back(std::move(l));
    }
}

// 前回の実行の残りが届くことがある。残りの末尾の OK を HVER の応答と取り違えないよう、
// 読み捨てが 0 になるまで繰り返す（mgadump の Mga::resync() と同じ形）。
// HVER に答えなければ、前回の実行が BRCV の本体の途中で書けなくなり、MGA が本体の残りを待って
// 届いたもの (HVER も) を本体として食べているとみて、一度だけ埋めてから送り直す
void MSXGCAController::resync()
{
    auto drain = [this]() {
        std::size_t n = rx_.size();
        rx_.clear();
        const auto giveUp = std::chrono::steady_clock::now() + 30s;
        uint8_t buf[4096];
        for (;;) {
            std::size_t got = port_->read(buf, sizeof(buf), options_.resyncQuiet);
            if (got == 0) return n;
            n += got;
            if (std::chrono::steady_clock::now() > giveUp)
                throw HWError("MSXGCA: device keeps sending; cannot resync");
        }
    };
    (void)drain();
    bool filled = false;
    for (int i = 0; i < 3; ++i) {
        sendLine("HVER");
        bool answered = false;
        while (auto line = tryReadLine(options_.responseTimeout)) {
            if (terminatorOf(*line) != Term::None) {
                answered = true;
                break;
            }
        }
        if (!answered) {
            if (filled)
                throw HWError("MSXGCA: MGA does not answer HVER, even after " + std::to_string(kFillMax) +
                              " bytes of LF; unplug and replug the MGA");
            fillPendingBody();
            filled = true;
            (void)drain();
            continue;
        }
        if (drain() == 0) return;
    }
    throw HWError("MSXGCA: cannot resync with MGA");
}

// 本体を待つ間の LF は本体として数えられ (バッファに書かれるだけ)、待ち終えた後の LF は空行として捨てられる。
// どちらでもコマンドにならないので、返事 (BRCV の OK) が来るまで流してよい
void MSXGCAController::fillPendingBody()
{
    const std::vector<uint8_t> lf(kFillChunk, static_cast<uint8_t>('\n'));
    uint8_t buf[256];
    for (std::size_t sent = 0; sent < kFillMax; sent += lf.size()) {
        port_->write(lf.data(), lf.size());
        const std::size_t n = port_->read(buf, sizeof(buf), kFillPoll);
        if (n > 0) {
            rx_.insert(rx_.end(), buf, buf + n);
            return;
        }
    }
}

// SCHK の応答は SLOT3〜SLOT0 の順の "0010" の形で、挿してあるスロットが 1。
// slot_detect が false のカートリッジ (MSE 単体) は、パススルーの SW1-2 の短絡を上書きしないよう
// 自分では短絡しないので MGA が検出しない。そのスロットは見ず、どのスロットも見ないなら SCHK も送らない
void MSXGCAController::checkCartridges()
{
    const bool needed = std::any_of(slots_.begin(), slots_.end(),
                                    [](const auto& s) { return s.config.cartridge.slotDetect; });
    if (!needed) return;
    auto lines = command("SCHK");
    if (lines.empty() || lines.front().size() != 4)
        throw HWError("MSXGCA: unexpected SCHK response");
    const std::string& s = lines.front();
    for (const auto& st : slots_) {
        if (!st.config.cartridge.slotDetect) continue;
        const int n = st.config.cartridgeSlot;
        if (s[3 - n] != '1')
            throw HWError("MSXGCA: no cartridge in slot " + std::to_string(n) +
                          " (" + st.config.cartridge.name + ")");
    }
}

void MSXGCAController::sendInitWrites()
{
    std::lock_guard<std::mutex> lk(mtx_);
    std::set<int> done;
    for (const auto& st : slots_) {
        const int n = st.config.cartridgeSlot;
        if (!done.insert(n).second) continue;
        for (const auto& w : st.config.cartridge.init)
            emitBusWrite(n, w.space, w.address, w.data, 0);
    }
    cv_.notify_all();
}

// ─────────────────────────────────────────────────────────────────────────────
// 書き込み
// ─────────────────────────────────────────────────────────────────────────────

void MSXGCAController::throwIfFailed() const
{
    if (!error_.empty()) throw HWError(error_);
    if (closed_) throw HWError("MSXGCA: closed");
}

MSXGCAController::Batch& MSXGCAController::batchFor(int mgaSlot, std::size_t room)
{
    if (!pending_.empty() && pending_.back().kind == Item::Kind::Script) {
        Batch& b = pending_.back().batch;
        const bool slotOk = mgaSlot == 0 || b.mgaSlot == 0 || b.mgaSlot == mgaSlot;
        // End の 1 命令ぶんを残す
        const bool fits = b.script.size() + room + MgaScript::kInstructionSize <= kRegionSize;
        if (slotOk && fits) {
            if (b.mgaSlot == 0) b.mgaSlot = mgaSlot;
            return b;
        }
    }
    Item item;
    item.kind = Item::Kind::Script;
    item.batch.mgaSlot = mgaSlot;
    pending_.push_back(std::move(item));
    return pending_.back().batch;
}

void MSXGCAController::elapse(unsigned us)
{
    for (auto& st : slots_) st.owedUs = st.owedUs > us ? st.owedUs - us : 0;
}

void MSXGCAController::emitWait(MgaScript& s, SlotState& st)
{
    while (st.owedUs > 0) {
        const unsigned w = std::min(st.owedUs, 0xFFFFu);
        s.waitUs(static_cast<uint16_t>(w));
        elapse(w);
    }
}

void MSXGCAController::emitBusWrite(int mgaSlot, BusSpace space, uint16_t address, uint8_t data, unsigned waitUs)
{
    Batch& b = batchFor(space == BusSpace::Mem ? mgaSlot : 0, 2 * MgaScript::kInstructionSize);
    b.script.write(space, address, data);
    if (waitUs > 0) {
        b.script.waitUs(static_cast<uint16_t>(std::min(waitUs, 0xFFFFu)));
        elapse(waitUs);
    }
}

void MSXGCAController::write(uint8_t slot, uint8_t addr, uint8_t data, uint8_t a_high)
{
    std::lock_guard<std::mutex> lk(mtx_);
    throwIfFailed();

    auto it = std::find_if(slots_.begin(), slots_.end(),
                           [&](const SlotState& s) { return s.config.slotNo == slot; });
    if (it == slots_.end()) throw HWError("MSXGCA: unknown slot " + std::to_string(slot));
    SlotState& st = *it;
    const CartridgeChip& chip = st.config.chip();
    if (a_high >= chip.ports.size())
        throw HWError("MSXGCA: " + chip.chip + " has no port " + std::to_string(a_high));
    const ChipPort& p = chip.ports[a_high];

    const int mgaSlot = (p.space == BusSpace::Mem || (p.busy && p.busy->space == BusSpace::Mem))
                            ? st.config.cartridgeSlot : 0;
    Batch& b = batchFor(mgaSlot, kMaxBytesPerWrite);
    MgaScript& s = b.script;

    const WriteWait w = st.config.waits.lookup(a_high, addr);
    if (p.busy) s.pollUntilClear(*p.busy);
    emitWait(s, st);
    if (p.kind == ChipPort::Kind::Latch) {
        s.write(p.space, p.address, addr);
        st.owedUs = w.afterAddressUs;
        emitWait(s, st);
        s.write(p.space, p.data, data);
    } else {
        if (addr >= p.size)
            throw HWError("MSXGCA: register " + hex(addr) + "h is outside the window of " + chip.chip);
        s.write(p.space, static_cast<uint16_t>(p.address + addr), data);
    }
    st.owedUs = w.afterDataUs;
    cv_.notify_all();
}

void MSXGCAController::flush()
{
    std::unique_lock<std::mutex> lk(mtx_);
    idleCv_.wait(lk, [this] {
        return !error_.empty() || !running_ || (pending_.empty() && outstanding_.empty());
    });
    if (!error_.empty()) throw HWError(error_);
}

void MSXGCAController::reset(unsigned int)
{
    flush();
    {
        std::lock_guard<std::mutex> lk(mtx_);
        throwIfFailed();
        Item item;
        item.kind = Item::Kind::Line;
        item.line = "SRST";
        pending_.push_back(std::move(item));
        for (auto& st : slots_) st.owedUs = 0;
    }
    cv_.notify_all();
    flush();
    unsigned waitMs = 0;
    for (const auto& s : slots_) waitMs = std::max(waitMs, s.config.cartridge.powerOnWaitMs);
    if (waitMs > 0) std::this_thread::sleep_for(std::chrono::milliseconds(waitMs));
    sendInitWrites();
    flush();
}

// ─────────────────────────────────────────────────────────────────────────────
// 送受信のスレッド
// ─────────────────────────────────────────────────────────────────────────────

void MSXGCAController::fail(const std::string& what)
{
    if (error_.empty()) error_ = "MSXGCA: " + what;
    pending_.clear();
    idleCv_.notify_all();
}

// BRCV の本体はファームのコア 0 が受信した時点でバッファに書く。実行待ちか実行中の
// スクリプトがある領域へは送らない。領域を空けるのは、その BSCR の終端を受け取ったときだけ
bool MSXGCAController::sendFront(std::unique_lock<std::mutex>& lk)
{
    Item& front = pending_.front();
    std::vector<uint8_t> packet;

    if (front.kind == Item::Kind::Line) {
        Expect e;
        e.kind = Expect::Kind::Line;
        e.what = front.line;
        const std::string s = front.line + "\r\n";
        packet.assign(s.begin(), s.end());
        outstanding_.push_back(std::move(e));
    } else {
        auto freeIt = std::find(regionBusy_.begin(), regionBusy_.end(), false);
        if (freeIt == regionBusy_.end()) return false;
        const std::size_t r = static_cast<std::size_t>(freeIt - regionBusy_.begin());
        const uint16_t base = static_cast<uint16_t>(kRegionBase + r * kRegionSize);

        Batch b = std::move(front.batch);
        b.script.end();
        const auto& code = b.script.bytes();
        const int slot = b.mgaSlot == 0 ? 1 : b.mgaSlot;

        const std::string head = "BRCV," + hex(base) + "," + hex(static_cast<unsigned>(code.size())) + "\r\n";
        const std::string tail = "BSCR," + hex(base) + "," + hex(static_cast<unsigned>(slot)) + "\r\n";
        packet.assign(head.begin(), head.end());
        packet.insert(packet.end(), code.begin(), code.end());
        packet.insert(packet.end(), tail.begin(), tail.end());

        regionBusy_[r] = true;
        Expect brcv;
        brcv.kind = Expect::Kind::Brcv;
        brcv.region = r;
        brcv.what = head.substr(0, head.size() - 2);
        Expect bscr;
        bscr.kind = Expect::Kind::Bscr;
        bscr.region = r;
        bscr.what = tail.substr(0, tail.size() - 2);
        outstanding_.push_back(std::move(brcv));
        outstanding_.push_back(std::move(bscr));
    }
    pending_.pop_front();

    lk.unlock();
    try {
        port_->write(packet.data(), packet.size());
    } catch (const std::exception& e) {
        lk.lock();
        fail(e.what());
        return false;
    }
    lk.lock();
    return true;
}

void MSXGCAController::handleLine(const std::string& line)
{
    if (line.rfind("Buffer full!", 0) == 0) {
        fail("command queue overflow: " + line);
        return;
    }
    const Term t = terminatorOf(line);
    if (t == Term::None) return;
    if (outstanding_.empty()) {
        fail("unexpected response: " + line);
        return;
    }
    Expect e = std::move(outstanding_.front());
    outstanding_.pop_front();
    if (e.kind == Expect::Kind::Bscr) regionBusy_[e.region] = false;
    if (t != Term::Ok) fail(e.what + " -> " + line);
}

void MSXGCAController::ioLoop()
{
    std::unique_lock<std::mutex> lk(mtx_);
    auto lastProgress = std::chrono::steady_clock::now();

    for (;;) {
        while (error_.empty() && !pending_.empty() && sendFront(lk)) {}

        if (outstanding_.empty() && pending_.empty()) {
            // どのスクリプトも終わって終端が返った。どのチップの待ちより長い時間が過ぎている
            for (auto& st : slots_) st.owedUs = 0;
            idleCv_.notify_all();
            if (stopping_ || !error_.empty()) break;
            cv_.wait_for(lk, 50ms);
            lastProgress = std::chrono::steady_clock::now();
            continue;
        }
        if (!error_.empty()) break;

        lk.unlock();
        uint8_t buf[1024];
        std::size_t n = 0;
        std::string readError;
        try {
            n = port_->read(buf, sizeof(buf), 2ms);
        } catch (const std::exception& e) {
            readError = e.what();
        }
        lk.lock();
        if (!readError.empty()) {
            fail(readError);
            break;
        }

        const auto now = std::chrono::steady_clock::now();
        if (n > 0) {
            lastProgress = now;
            rx_.insert(rx_.end(), buf, buf + n);
            for (;;) {
                auto lf = std::find(rx_.begin(), rx_.end(), static_cast<uint8_t>('\n'));
                if (lf == rx_.end()) break;
                std::string line(rx_.begin(), lf);
                rx_.erase(rx_.begin(), lf + 1);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                handleLine(line);
            }
            if (outstanding_.empty()) idleCv_.notify_all();
        } else if (!outstanding_.empty() && now - lastProgress > options_.responseTimeout) {
            fail("MGA did not respond to " + outstanding_.front().what);
            break;
        }
    }
    running_ = false;
    idleCv_.notify_all();
}

} // namespace hw
