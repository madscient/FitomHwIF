#pragma once

/**
 * RE4Controller.hpp
 * FT2232D の MCU Host Bus Emulation モードで RE4 を動かすコントローラ
 *
 * ─── 配線 (RE4 のマザーボード RRBM1001 Rev.0.4) と MCU モードでのピンの役目 ─────
 *   BD0-BD3 (A8-A11)  : バスの A0-A3
 *   BD4-BD7 (A12-A15) : BSEL0-BSEL3 (モジュールの番号。エキスパンダーがデコードする)
 *   AD0-AD7 (AD0-AD7) : バスの D0-D7
 *   BC3     (WR#)     : /WR
 *   BC2     (RD#)     : /RD
 *   BC0     (CS#)     : JP1 を閉じると /BSEL (エキスパンダーを使わず、モジュール 1 枚のとき)
 *   BC1     (ALE)     : テスト用のジャンパだけ
 *   AC0     (I/O0)    : /IC (Low でリセット)
 *   AC2     (IORDY)   : GND に落とす (Rev.0.4 の図では未接続。後から配線する)。Low だと WR# が
 *                       6 クロック (標準 500ns) に延びる。High のままの 1 クロック (標準 83ns) は
 *                       YM2151 の 100ns にも YM2608・Y8950 の 380ns にも足りない
 *
 * チップへの書き込みは、拡張アドレスの書き込み (93h) 1 回で済む。上位バイトにモジュールの番号と
 * A0-A3 を載せ、データは WR# が Low の間 AD0-AD7 に出る。アドレスの下位バイトは ALE の間に
 * AD0-AD7 (= チップの D0-D7) に出るが、/WR が High なのでチップは取り込まない。
 * エキスパンダーを使わないときは BSEL0-3 を誰も見ないので、スロット 0 だけを使う。
 *
 * コマンドはチャネル A に送る。FT2232D の MPSSE (コマンドを解釈する部分) はチャネル A にしか無い
 * (データシート表 3.5.5 の注 4、AN_108 の 2.1 節)。MCU モードは両方のチャネルのピンを使う (同 注 5)
 * ので、チャネル B は開かない。
 */

#include "HWControllerBase.hpp"

#include <array>
#include <chrono>
#include <thread>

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

static constexpr int     RE4_VID          = 0x0403;
static constexpr int     RE4_PID          = 0x6010;
static constexpr uint8_t RE4_SLOT_COUNT   = 16;

// AN_108 の 3.6.2・4.5・5.1 節
static constexpr uint8_t RE4_CMD_SET_HIGH       = 0x82u;  // 値, 向き。上位バイトは ACBUS7-0
static constexpr uint8_t RE4_CMD_WRITE_EXTENDED = 0x93u;  // アドレス上位, アドレス下位, データ
static constexpr uint8_t RE4_CMD_SEND_IMMEDIATE = 0x87u;
static constexpr uint8_t RE4_BAD_COMMAND_REPLY  = 0xFAu;  // 不正なコマンドへの応答の 1 バイト目

static constexpr uint8_t RE4_IO0_IC  = 0x01u;  // ACBUS0 = I/O0 = /IC

// /IC の幅の下限。チップの要求は YM2608 が φM の 192 サイクル (8MHz で 24µs)、YM2413・Y8950 が
// 80 サイクル (3.58MHz で約 22µs)。リセットは初期化のときしか走らないので、低いクロックや
// 資料を見ていないチップにも足りるよう大きく取る
static constexpr unsigned int RE4_IC_MIN_PULSE_US = 1000u;

// ─────────────────────────────────────────────────────────────────────────────

class RE4Controller final : public HWControllerBase {
public:

    RE4Controller() : ctx_(nullptr), isOpen_(false) {
        ctx_ = ftdi_new();
        if (!ctx_)
            throw HWError("RE4Controller: ftdi_new() failed: out of memory");
    }

    ~RE4Controller() override {
        close();
        if (ctx_) { ftdi_free(ctx_); ctx_ = nullptr; }
    }

    RE4Controller(RE4Controller&& o) noexcept
        : ctx_(o.ctx_), isOpen_(o.isOpen_)
    { o.ctx_ = nullptr; o.isOpen_ = false; }

    /** @brief VID/PID で開く (同種のデバイスが 1 台のとき) */
    void open(int vid = RE4_VID, int pid = RE4_PID) {
        if (isOpen_) return;
        openDevice([&] { return ftdi_usb_open_desc_index(ctx_, vid, pid, nullptr, nullptr, 0); });
    }

    /** @brief EEPROM のデスクリプションで開く */
    void openByDescription(const std::string& description,
                           int vid = RE4_VID, int pid = RE4_PID) {
        if (isOpen_) return;
        openDevice([&] { return ftdi_usb_open_desc(ctx_, vid, pid, description.c_str(), nullptr); });
    }

    /** @brief シリアル番号で開く */
    void openBySerial(const std::string& serial,
                      int vid = RE4_VID, int pid = RE4_PID) {
        if (isOpen_) return;
        openDevice([&] { return ftdi_usb_open_desc(ctx_, vid, pid, nullptr, serial.c_str()); });
    }

    /** @brief 同じ VID/PID の中での順番 (0 始まり) で開く */
    void openByIndex(unsigned int index,
                     int vid = RE4_VID, int pid = RE4_PID) {
        if (isOpen_) return;
        openDevice([&] { return ftdi_usb_open_desc_index(ctx_, vid, pid, nullptr, nullptr, index); });
    }

    /** @brief USB のバス番号とデバイスアドレスで開く */
    void openByBusAddr(uint8_t bus, uint8_t addr) {
        if (isOpen_) return;
        openDevice([&] { return ftdi_usb_open_bus_addr(ctx_, bus, addr); });
    }

    // MCU モードのまま閉じる。モードを戻すと BC3 (/WR) などがシリアルの役目に戻り、チップに余計な
    // 書き込みが入りうるため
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
        if (slot >= RE4_SLOT_COUNT)
            throw HWError("RE4Controller: slot out of range");
        if (addr > ADDR_MASK)
            throw HWError("RE4Controller: addr out of range");
        send(writeCommand(slot, addr, data), "write");
    }

    void reset(unsigned int pulseUs = 10u) override {
        assertOpen();
        send(icCommand(false), "reset");
        std::this_thread::sleep_for(std::chrono::microseconds(icPulseUs(pulseUs)));
        send(icCommand(true), "reset");
    }

    // ─── 送るバイト列 (試験から見る) ──────────────────────────────────────────

    static std::array<uint8_t, 4> writeCommand(uint8_t slot, uint8_t addr, uint8_t data) noexcept {
        return { RE4_CMD_WRITE_EXTENDED,
                 static_cast<uint8_t>((slot << 4) | (addr & ADDR_MASK)),
                 0x00u,
                 data };
    }

    // I/O0 だけを出力にする。IORDY (bit2) は GND に落としてあるので、出力にすると出力が GND と
    // ぶつかる。I/O1 は割り込みを待つ入力に使える線なので向きを変えない
    static std::array<uint8_t, 3> icCommand(bool high) noexcept {
        return { RE4_CMD_SET_HIGH,
                 static_cast<uint8_t>(high ? RE4_IO0_IC : 0x00u),
                 RE4_IO0_IC };
    }

    static unsigned int icPulseUs(unsigned int requested) noexcept {
        return requested < RE4_IC_MIN_PULSE_US ? RE4_IC_MIN_PULSE_US : requested;
    }

private:

    template <class OpenFn>
    void openDevice(OpenFn openFn) {
        if (ftdi_set_interface(ctx_, INTERFACE_A) < 0)
            fail("set_interface");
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

    // 手順は AN_108 の 1 章 (MCU モードに入る前にフロー制御を設定する) と 3.1 節 (不正なコマンドへの応答)
    void configure() {
        if (ftdi_usb_reset(ctx_) < 0)                          fail("usb_reset");
        if (ftdi_tcioflush(ctx_) < 0)                          fail("tcioflush");
        if (ftdi_setflowctrl(ctx_, SIO_RTS_CTS_HS) < 0)        fail("setflowctrl");
        if (ftdi_set_bitmode(ctx_, 0x00, BITMODE_RESET) < 0)   fail("set_bitmode(RESET)");
        if (ftdi_set_bitmode(ctx_, 0x00, BITMODE_MCU) < 0)     fail("set_bitmode(MCU)");
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        verifyCommandProcessor();
        send(icCommand(true), "init");
    }

    // set_bitmode が成功を返しても、チップがコマンドを解釈しているとは限らない。定義されていない
    // コマンドを送り、FAh とそのコマンドが返ることで確かめる
    void verifyCommandProcessor() {
        static constexpr uint8_t kBogus = 0xAAu;
        const std::array<uint8_t, 2> probe = { kBogus, RE4_CMD_SEND_IMMEDIATE };
        send(probe, "probe");

        uint8_t reply[2] = {};
        int got = 0;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
        while (got < 2 && std::chrono::steady_clock::now() < deadline) {
            const int r = ftdi_read_data(ctx_, reply + got, 2 - got);
            if (r < 0) fail("probe read");
            got += r;
            if (r == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (got < 2 || reply[0] != RE4_BAD_COMMAND_REPLY || reply[1] != kBogus)
            throw HWError("RE4Controller: MCU host bus emulation mode did not respond");
    }

    template <std::size_t N>
    void send(const std::array<uint8_t, N>& bytes, const char* label) {
        const int ret = ftdi_write_data(ctx_, bytes.data(), static_cast<int>(N));
        if (ret < 0)                       fail(label);
        if (ret != static_cast<int>(N))
            throw HWError(std::string("RE4Controller: ") + label + ": incomplete write");
    }

    [[noreturn]] void fail(const char* label) const {
        const char* s = ftdi_get_error_string(ctx_);
        throw HWError(std::string("RE4Controller: ") + label + " failed: " + (s ? s : "(unknown)"));
    }

    void assertOpen() const {
        if (!isOpen_) throw HWError("RE4Controller: device is not open");
    }

    ftdi_context* ctx_;
    bool          isOpen_;
};

} // namespace hw
