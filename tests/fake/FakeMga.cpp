#include "FakeMga.hpp"

#include <algorithm>
#include <cctype>
#include <thread>

namespace fake {

namespace {

constexpr uint8_t     kCr  = 0x0D;
constexpr uint8_t     kLf  = 0x0A;
constexpr std::size_t kBuf = 0x10000;

int parseHex(const std::string& s)
{
    if (s.empty()) return -1;
    std::size_t start = 0;
    if (s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        start = 2;
        if (s.size() == 2) return -1;
    }
    for (std::size_t i = start; i < s.size(); ++i)
        if (!std::isxdigit(static_cast<unsigned char>(s[i]))) return -1;
    return static_cast<int>(std::stoul(s.substr(start), nullptr, 16));
}

} // namespace

void FakeMga::preload(const std::string& bytes)
{
    std::lock_guard<std::mutex> lk(mtx_);
    out(bytes);
}

void FakeMga::out(const std::string& s) { out_.insert(out_.end(), s.begin(), s.end()); }

std::size_t FakeMga::read(uint8_t* buf, std::size_t len, std::chrono::milliseconds timeout)
{
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (respond) runQueue();
        std::size_t n = std::min(len, out_.size());
        for (std::size_t i = 0; i < n; ++i) {
            buf[i] = out_.front();
            out_.pop_front();
        }
        if (n > 0) {
            if (queue_.empty()) hostSawOutput_ = true;
            return n;
        }
    }
    std::this_thread::sleep_for(std::min(timeout, std::chrono::milliseconds(1)));
    return 0;
}

// main.c の cdc_task の受信の処理を写した
void FakeMga::write(const uint8_t* data, std::size_t len)
{
    std::lock_guard<std::mutex> lk(mtx_);
    for (std::size_t i = 0; i < len; ++i) {
        if (binary_) {
            if (pendingLineEnd_ != 0) {
                char expected = pendingLineEnd_;
                pendingLineEnd_ = 0;
                if (data[i] == static_cast<uint8_t>(expected)) continue;
            }
            std::size_t n = std::min(len - i, binLeft_);
            std::copy_n(data + i, n, buffer_.begin() + static_cast<std::ptrdiff_t>(binAddress_));
            binAddress_ += n;
            binLeft_ -= n;
            i += n - 1;
            if (binLeft_ == 0) {
                binary_ = false;
                queue_.push_back(binCommand_);
            }
            continue;
        }
        auto c = static_cast<uint8_t>(std::toupper(data[i]));
        if (c == kCr || c == kLf) {
            if (line_.empty()) {
                crlfFlag_ = true;
            } else {
                std::string line = line_;
                line_.clear();
                parseLine(line, data, len, i);
            }
        } else {
            line_.push_back(static_cast<char>(c));
        }
    }
}

void FakeMga::parseLine(const std::string& line, const uint8_t* data, std::size_t len, std::size_t& i)
{
    std::vector<std::string> tokens;
    std::size_t pos = 0;
    while (pos <= line.size() && tokens.size() < 5) {
        std::size_t comma = line.find(',', pos);
        std::string tok = line.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
        // strtok は空のトークンを飛ばす
        if (!tok.empty()) tokens.push_back(tok);
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    if (tokens.empty()) return;
    Queued q;
    q.cmd  = tokens[0];
    q.line = line;
    q.args.assign(4, -1);
    for (std::size_t k = 1; k < tokens.size() && k <= 4; ++k) q.args[k - 1] = parseHex(tokens[k]);

    if (q.cmd == "BRCV") {
        std::size_t start  = q.args[0] == -1 ? 0 : static_cast<std::size_t>(q.args[0]);
        std::size_t length = q.args[1] == -1 ? kBuf : static_cast<std::size_t>(q.args[1]);
        if (length >= kBuf) length = kBuf;
        const bool fail = start >= kBuf || start + length >= kBuf;
        if (!fail) {
            binary_     = true;
            binAddress_ = start;
            binLeft_    = length;
            binCommand_ = q;
            uint8_t opposite = data[i] == kCr ? kLf : kCr;
            if (i + 1 < len && data[i + 1] == opposite) {
                ++i;
                crlfFlag_ = true;
            } else if (crlfFlag_) {
                pendingLineEnd_ = static_cast<char>(opposite);
            }
            return;
        }
        q.args[3] = -2;  // 範囲の外。実行すると FAIL を返す
    }
    queue_.push_back(std::move(q));
}

void FakeMga::runQueue()
{
    // コア 1 をホストより遅く見せる。1 回に実行するのは commandsPerRead 件まで
    for (int k = 0; k < commandsPerRead && !queue_.empty(); ++k) {
        Queued q = std::move(queue_.front());
        queue_.pop_front();
        commands.push_back(q.line);
        commandTimes.push_back(std::chrono::steady_clock::now());
        execute(q);
    }
}

void FakeMga::execute(const Queued& q)
{
    const std::string& cmd = q.cmd;
    if (cmd == "HVER") {
        out("HARDWARE NAME : MSXPLAYer Game Cartridge Adapter\nHARDWARE VER : REV_B2\nFIRMWARE VER : 202609271002\nOK\n");
    } else if (cmd == "SCHK") {
        out(schk + "\nOK\n");
    } else if (cmd == "SPON") {
        powered = true;
        out("OK\n");
    } else if (cmd == "SPOFF") {
        powered = false;
        out("OK\n");
    } else if (cmd == "SRST") {
        ++resets;
        out("OK\n");
    } else if (cmd == "BRCV") {
        out(q.args[3] == -2 ? "FAIL\n" : "OK\n");
    } else if (cmd == "BSCR") {
        const std::size_t start = q.args[0] == -1 ? 0 : static_cast<std::size_t>(q.args[0]);
        const int slot = q.args[1] == -1 ? 1 : q.args[1];
        if (slot != 1 && slot != 2) {
            out("FAIL\n");
            return;
        }
        ++scriptsRun;
        if (hostSawOutput_) {
            clockUs_ += 1000;
            hostSawOutput_ = false;
        }
        out(runScript(start, slot) ? "OK\n" : "FAIL\n");
    } else {
        out("Unknown command: [" + cmd + "]\n");
    }
}

// main.c の executeCommands を写した。実行範囲は [start, 64KB - start)
bool FakeMga::runScript(std::size_t start, int slot)
{
    const std::size_t end = kBuf - start;
    std::size_t i = start;
    uint8_t last = 0;
    int loops = 0;
    auto bus_op = [&](BusOp::Kind kind, bool mem, uint16_t addr, uint8_t value) -> bool {
        if (!powered) return false;
        BusOp op;
        op.kind    = kind;
        op.mem     = mem;
        op.slot    = mem ? slot : 0;
        op.address = addr;
        op.data    = value;
        op.timeUs  = clockUs_;
        bus.push_back(op);
        return true;
    };
    auto conditional = [&](bool skip) -> bool {
        ++loops;
        if (skip) {
            loops = 0;
            i += 4;
        }
        return loops != loopMax;
    };

    while (i < end) {
        const uint8_t  op   = buffer_[i];
        const uint16_t addr = static_cast<uint16_t>(buffer_[i + 1] << 8 | buffer_[i + 2]);
        const uint8_t  data = buffer_[i + 3];
        switch (op) {
        case 0x00: break;
        case 0x01:
        case 0x03: {
            const bool mem = op == 0x01;
            uint8_t v = readHook ? readHook(mem, addr) : 0xFF;
            if (!bus_op(BusOp::Kind::Read, mem, addr, v)) return false;
            last = v;
            break;
        }
        case 0x02:
        case 0x04:
            if (!bus_op(BusOp::Kind::Write, op == 0x02, addr, data)) return false;
            last = data;
            break;
        case 0x05: clockUs_ += addr; break;
        case 0x06: if (!conditional(last == data)) return false; break;
        case 0x07: if (!conditional((last & data) == 0)) return false; break;
        case 0x08: if (!conditional((last | data) == 0)) return false; break;
        case 0x09: if (!conditional((last ^ data) == 0)) return false; break;
        case 0x0A:
            if (data < 0x80) {
                i += data * 4u;
            } else {
                const int back = (static_cast<int>(data) - 256) * 4;
                if (static_cast<int>(i) + back < 0) return false;
                i = static_cast<std::size_t>(static_cast<int>(i) + back);
            }
            i -= 4;
            break;
        case 0x0B: buffer_[addr] = last; break;
        case 0xFE: return false;
        case 0xFF: return true;
        default:   return false;
        }
        i += 4;
    }
    return true;
}

} // namespace fake
