#pragma once

/**
 * RE1Controller.hpp
 * FT245R の非同期ビットバングで RE1 (RE1MB00GS と、つないだ RE1-EXT400) を動かすコントローラ
 *
 * ─── 配線 (マザーボード RE1-MB00(GS) Rev.1.3) ─────────────────────────────────
 *   DB0-DB3 : 3 つの 74HC574 (IC2・IC7・IC3) の 5D-8D に共通の 4 bit
 *   DB4     : IC3 の CLK。IC3 の 1Q-8Q が D0-D7
 *   DB5     : IC7 の CLK。IC7 の 1Q-4Q が A0-A3、5Q-8Q が /EXSEL0-3
 *   DB6     : IC2 の CLK。IC2 の 5Q が /WR、7Q が /IC、8Q が /BSEL (6Q はどこにもつながらない)
 *   DB7     : LED1 (Low で点く)。書き込みの間だけ点ける
 *   FT245R の RD#・WR は配線されていないので、FIFO のモードではバスに何も出ない。/RD は +5V に固定
 *
 * IC7 と IC3 は 1D-4D に自分の 5Q-8Q を戻してあり、CLK の立ち上がりごとに 4 bit ずつ送り込む。
 * 2 回目の CLK の後、1 回目に送ったニブルが 1Q-4Q (A0-A3 / D0-D3)、2 回目が 5Q-8Q
 * (/EXSEL0-3 / D4-D7) にある。2 回の間は前の値と混ざったものが出るが、/WR が High なのでチップは
 * 取り込まない。
 *
 * /EXSEL0-3 はモジュールの番号を 2 進で出す (High が 1)。名前に上線があるが、RE1-EXT400 は
 * 74HC541 で受けて 74HC139 で 2 bit ずつデコードし、各スロットの /BSEL を作る (EXT400 Rev.1.2 の
 * 回路図)。マザーボードの /BSEL は EXT400 では使われない。エキスパンダーを使わないときは
 * マザーボードの CN1 のモジュールが /BSEL を受け、/EXSEL0-3 は誰も見ないので、スロット 0 だけを使う。
 * エキスパンダーを使うときも /BSEL は下げるので、CN1 にモジュールを挿しているとどの書き込みも受け取る。
 *
 * ラッチはクロックの立ち上がりで取り込むので、1 本のラッチを詰めるのに「データを置いて CLK を Low」
 * 「データはそのままで CLK を High」の 2 バイトを使う。ビットバングでは 8 本が同じバイトで変わるので、
 * データと CLK の立ち上がりを同じバイトに載せると、どちらが先に変わるかの競争になる。
 */

#include "HWControllerBase.hpp"

#include <array>
#include <vector>

// ftdi.h が取り込む libusb.h が windows.h を取り込む。ftdi.h は struct timeval を使うが、
// WIN32_LEAN_AND_MEAN の windows.h はそれを定義しないので winsock2.h を先に取り込む
#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <winsock2.h>
#endif

#include <ftdi.h>

namespace hw {

// ─── 定数 ────────────────────────────────────────────────────────────────────

static constexpr int     RE1_VID        = 0x0403;
static constexpr int     RE1_PID        = 0x6001;
static constexpr uint8_t RE1_SLOT_COUNT = 16;

static constexpr uint8_t RE1_DB_CLK_DATA = 0x10u;  // DB4 → IC3
static constexpr uint8_t RE1_DB_CLK_ADDR = 0x20u;  // DB5 → IC7
static constexpr uint8_t RE1_DB_CLK_CTRL = 0x40u;  // DB6 → IC2
static constexpr uint8_t RE1_DB_LED_OFF  = 0x80u;  // DB7

// IC2 に送るニブル。bit1 は 6Q (どこにもつながらない) に入る
static constexpr uint8_t RE1_CTRL_WR   = 0x1u;
static constexpr uint8_t RE1_CTRL_IC   = 0x4u;
static constexpr uint8_t RE1_CTRL_BSEL = 0x8u;
static constexpr uint8_t RE1_CTRL_IDLE = 0xFu;

// 1 バイトがピンに出る間隔。AN232R-01 (Version 2.03) の 2 章: 非同期ビットバングのクロックは
// 設定したボーレートの 16 倍。libftdi はビットバングのとき指定の値を 4 倍してからボーレートを決める
// (libftdi 1.5 の ftdi_set_baudrate) ので、15625 を渡すと 62500 baud、1,000,000 バイト/秒になる。
// 1µs あれば、/WR の幅 (2 バイト) は資料を見たチップの最小 380ns を満たす
static constexpr int      RE1_BITBANG_BAUD = 15625;
static constexpr uint64_t RE1_BYTE_NS      = 1000u;

// /IC の幅の下限。RE4_IC_MIN_PULSE_US と同じ根拠 (YM2608 の 24µs ほか) で、リセットは初期化の
// ときしか走らないので大きく取る
static constexpr unsigned int RE1_IC_MIN_PULSE_US = 1000u;

// ─────────────────────────────────────────────────────────────────────────────

class RE1Controller final : public HWControllerBase {
public:

    RE1Controller() : ctx_(nullptr), isOpen_(false) {
        ctx_ = ftdi_new();
        if (!ctx_)
            throw HWError("RE1Controller: ftdi_new() failed: out of memory");
    }

    ~RE1Controller() override {
        close();
        if (ctx_) { ftdi_free(ctx_); ctx_ = nullptr; }
    }

    RE1Controller(RE1Controller&& o) noexcept
        : ctx_(o.ctx_), isOpen_(o.isOpen_), bytesSent_(o.bytesSent_)
    { o.ctx_ = nullptr; o.isOpen_ = false; }

    /** @brief VID/PID で開く (同種のデバイスが 1 台のとき) */
    void open(int vid = RE1_VID, int pid = RE1_PID) {
        if (isOpen_) return;
        openDevice([&] { return ftdi_usb_open_desc_index(ctx_, vid, pid, nullptr, nullptr, 0); });
    }

    /** @brief EEPROM のデスクリプションで開く (前方一致) */
    void openByDescription(const std::string& description,
                           int vid = RE1_VID, int pid = RE1_PID) {
        if (isOpen_) return;
        openDevice([&] { return ftdi_usb_open_desc(ctx_, vid, pid, description.c_str(), nullptr); });
    }

    /** @brief シリアル番号で開く */
    void openBySerial(const std::string& serial,
                      int vid = RE1_VID, int pid = RE1_PID) {
        if (isOpen_) return;
        openDevice([&] { return ftdi_usb_open_desc(ctx_, vid, pid, nullptr, serial.c_str()); });
    }

    /** @brief 同じ VID/PID の中での順番 (0 始まり) で開く */
    void openByIndex(unsigned int index,
                     int vid = RE1_VID, int pid = RE1_PID) {
        if (isOpen_) return;
        openDevice([&] { return ftdi_usb_open_desc_index(ctx_, vid, pid, nullptr, nullptr, index); });
    }

    /** @brief USB のバス番号とデバイスアドレスで開く */
    void openByBusAddr(uint8_t bus, uint8_t addr) {
        if (isOpen_) return;
        openDevice([&] { return ftdi_usb_open_bus_addr(ctx_, bus, addr); });
    }

    // ビットバングのまま閉じる。ピンは最後の値 (クロックは High、制御は /WR・/IC・/BSEL とも High) を保つ
    void close() noexcept {
        if (!isOpen_) return;
        if (ctx_) ftdi_usb_close(ctx_);
        isOpen_ = false;
    }

    [[nodiscard]] bool isOpen() const noexcept override { return isOpen_; }

    /** @note a_high は使わない */
    void write(uint8_t slot, uint8_t addr, uint8_t data,
               uint8_t /*a_high*/ = 0) override {
        assertOpen();
        if (slot >= RE1_SLOT_COUNT)
            throw HWError("RE1Controller: slot out of range");
        if (addr > ADDR_MASK)
            throw HWError("RE1Controller: addr out of range");
        const auto seq = writeSequence(slot, addr, data);
        send(seq.data(), seq.size(), "write");
    }

    void reset(unsigned int pulseUs = 10u) override {
        assertOpen();
        const auto seq = resetSequence(pulseUs);
        send(seq.data(), seq.size(), "reset");
    }

    // チップの側の時刻は、送ったバイト数 × 1 バイトの間隔で数える。ホストの時計は使えない
    // (書いたバイトは FT245R の中に溜まり、溜まっている間は前の書き込みが遅れてピンに出る)。
    // USB の転送の切れ目では間が空くだけなので、数えた時間は下限になる
    [[nodiscard]] uint64_t streamTimeUs() const override { return bytesToUs(bytesSent_); }

    void padUs(unsigned us) override {
        assertOpen();
        const std::vector<uint8_t> pad(static_cast<std::size_t>(padCountFor(us)), padByte());
        send(pad.data(), pad.size(), "pad");
    }

    // ─── 送るバイト列 (試験から見る) ──────────────────────────────────────────

    // 1 回のバスの書き込み: A と /EXSEL、D を詰めてから、/BSEL を下げ、/WR を下げて上げ、/BSEL を上げる
    static std::array<uint8_t, 16> writeSequence(uint8_t slot, uint8_t addr, uint8_t data) noexcept {
        std::array<uint8_t, 16> s{};
        std::size_t n = 0;
        auto load = [&](uint8_t clk, uint8_t nibble) {
            s[n++] = static_cast<uint8_t>(nibble & 0x0Fu);
            s[n++] = static_cast<uint8_t>((nibble & 0x0Fu) | clk);
        };
        load(RE1_DB_CLK_ADDR, addr);
        load(RE1_DB_CLK_ADDR, slot);
        load(RE1_DB_CLK_DATA, data);
        load(RE1_DB_CLK_DATA, static_cast<uint8_t>(data >> 4));
        load(RE1_DB_CLK_CTRL, RE1_CTRL_IDLE & ~RE1_CTRL_BSEL);
        load(RE1_DB_CLK_CTRL, RE1_CTRL_IDLE & ~RE1_CTRL_BSEL & ~RE1_CTRL_WR);
        load(RE1_DB_CLK_CTRL, RE1_CTRL_IDLE & ~RE1_CTRL_BSEL);
        load(RE1_DB_CLK_CTRL, RE1_CTRL_IDLE);
        s[n - 1] |= RE1_DB_LED_OFF;
        return s;
    }

    // /IC を下げ、詰め物で幅を取ってから上げる。/WR と /BSEL は High のまま
    static std::vector<uint8_t> resetSequence(unsigned int pulseUs) {
        std::vector<uint8_t> s;
        auto load = [&](uint8_t nibble) {
            s.push_back(nibble);
            s.push_back(static_cast<uint8_t>(nibble | RE1_DB_CLK_CTRL));
        };
        load(RE1_CTRL_IDLE & ~RE1_CTRL_IC);
        s.insert(s.end(), static_cast<std::size_t>(padCountFor(icPulseUs(pulseUs))), 0x00u);
        load(RE1_CTRL_IDLE);
        s.back() |= RE1_DB_LED_OFF;
        return s;
    }

    // 開いた直後に、IC2 を書き込みの無い状態にする (電源を入れた直後の 74HC574 の出力は定まらない)
    static std::array<uint8_t, 2> idleSequence() noexcept {
        return { static_cast<uint8_t>(RE1_CTRL_IDLE | RE1_DB_LED_OFF),
                 static_cast<uint8_t>(RE1_CTRL_IDLE | RE1_DB_CLK_CTRL | RE1_DB_LED_OFF) };
    }

    // クロックをどれも Low にするだけで、どのラッチも取り込まない
    static constexpr uint8_t padByte() noexcept { return RE1_DB_LED_OFF; }

    static constexpr uint64_t bytesToUs(uint64_t bytes) noexcept {
        return bytes * RE1_BYTE_NS / 1000u;
    }

    static constexpr uint64_t padCountFor(unsigned us) noexcept {
        return (static_cast<uint64_t>(us) * 1000u + RE1_BYTE_NS - 1) / RE1_BYTE_NS;
    }

    static constexpr unsigned int icPulseUs(unsigned int requested) noexcept {
        return requested < RE1_IC_MIN_PULSE_US ? RE1_IC_MIN_PULSE_US : requested;
    }

private:

    template <class OpenFn>
    void openDevice(OpenFn openFn) {
        if (openFn() < 0)
            fail("open");
        try {
            configure();
        } catch (...) {
            ftdi_usb_close(ctx_);
            throw;
        }
        isOpen_ = true;
    }

    // ボーレートはビットバングに入った後で決める。libftdi が 4 倍するのはビットバングの間だけ
    void configure() {
        if (ftdi_set_bitmode(ctx_, 0x00, BITMODE_RESET) < 0)   fail("set_bitmode(RESET)");
        if (ftdi_tcioflush(ctx_) < 0)                          fail("tcioflush");
        if (ftdi_set_bitmode(ctx_, 0xFF, BITMODE_BITBANG) < 0) fail("set_bitmode(BITBANG)");
        if (ftdi_set_baudrate(ctx_, RE1_BITBANG_BAUD) < 0)     fail("set_baudrate");
        const auto idle = idleSequence();
        send(idle.data(), idle.size(), "init");
    }

    void send(const uint8_t* bytes, std::size_t len, const char* label) {
        const int ret = ftdi_write_data(ctx_, bytes, static_cast<int>(len));
        if (ret < 0)                         fail(label);
        if (ret != static_cast<int>(len))
            throw HWError(std::string("RE1Controller: ") + label + ": incomplete write");
        bytesSent_ += len;
    }

    [[noreturn]] void fail(const char* label) const {
        const char* s = ftdi_get_error_string(ctx_);
        throw HWError(std::string("RE1Controller: ") + label + " failed: " + (s ? s : "(unknown)"));
    }

    void assertOpen() const {
        if (!isOpen_) throw HWError("RE1Controller: device is not open");
    }

    ftdi_context* ctx_;
    bool          isOpen_;
    uint64_t      bytesSent_ = 0;
};

} // namespace hw
