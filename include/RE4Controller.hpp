#pragma once

/**
 * RE4Controller.hpp
 * FT2232H MCU Host Bus Emulation (HBE) モードによるハードウェアコントローラ
 *
 * ─── ピン接続 ───────────────────────────────────────────────────────────────
 *   Channel B (BITMODE_MCU) — アドレス/スロット制御バス
 *     BD0-BD3 : A0-A3
 *     BD4-BD7 : スロットID (アクティブ Low)
 *
 *   Channel A (BITMODE_BITBANG) — データバス + GPIO
 *     AD0-AD7 : D0-D7
 *     AC0     : /RESET (アクティブ Low)
 */

#include "HWControllerBase.hpp"

#include <cstring>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#else
#  include <time.h>
#endif

#include <ftdi.h>

namespace hw {

// ─── 定数 ────────────────────────────────────────────────────────────────────

static constexpr int     RE4_VID           = 0x0403;
static constexpr int     RE4_PID           = 0x6010;
static constexpr uint8_t RE4_HBE_WRITE     = 0x80u;
static constexpr uint8_t RE4_AC0_RESET     = 0x01u;
static constexpr uint8_t RE4_SLOT0         = 0x10u;
static constexpr uint8_t RE4_SLOT1         = 0x20u;
static constexpr uint8_t RE4_SLOT2         = 0x40u;
static constexpr uint8_t RE4_SLOT3         = 0x80u;
static constexpr uint8_t RE4_SLOT_ALL      = RE4_SLOT0 | RE4_SLOT1
                                              | RE4_SLOT2 | RE4_SLOT3;

// ─────────────────────────────────────────────────────────────────────────────

class RE4Controller final : public HWControllerBase {
public:

    RE4Controller() : ctxA_(nullptr), ctxB_(nullptr), isOpen_(false) {
        ctxA_ = ftdi_new();
        ctxB_ = ftdi_new();
        if (!ctxA_ || !ctxB_) {
            ftdi_free(ctxA_); ctxA_ = nullptr;
            ftdi_free(ctxB_); ctxB_ = nullptr;
            throw HWError("RE4Controller: ftdi_new() failed: out of memory");
        }
    }

    ~RE4Controller() override {
        close();
        if (ctxA_) { ftdi_free(ctxA_); ctxA_ = nullptr; }
        if (ctxB_) { ftdi_free(ctxB_); ctxB_ = nullptr; }
    }

    RE4Controller(RE4Controller&& o) noexcept
        : ctxA_(o.ctxA_), ctxB_(o.ctxB_), isOpen_(o.isOpen_)
    { o.ctxA_ = nullptr; o.ctxB_ = nullptr; o.isOpen_ = false; }

    /**
     * @brief VID/PIDで開く (同種デバイスが1台のみの場合)
     */
    void open(int vid = RE4_VID, int pid = RE4_PID) {
        if (isOpen_) return;
        openChannels(vid, pid, nullptr, nullptr, 0, 0, false);
    }

    /**
     * @brief デスクリプション文字列で開く (推奨: EEPROMに書き込んだ製品名で識別)
     *
     * FT2232H の Channel A/B は同一デスクリプションを持つ。
     * ftdi_usb_open_desc は前方一致でマッチするため部分文字列指定も可能。
     *
     * @param description  EEPROMに書き込まれたデスクリプション文字列
     */
    void openByDescription(const std::string& description,
                           int vid = RE4_VID, int pid = RE4_PID) {
        if (isOpen_) return;
        openChannels(vid, pid, nullptr, description.c_str(), 0, 0, false);
    }

    /**
     * @brief シリアル番号で開く
     */
    void openBySerial(const std::string& serial,
                      int vid = RE4_VID, int pid = RE4_PID) {
        if (isOpen_) return;
        openChannels(vid, pid, serial.c_str(), nullptr, 0, 0, false);
    }

    /**
     * @brief 接続順インデックスで開く (シリアル番号未設定の場合)
     *
     * @param index  同VID/PIDの中での順番 (0始まり)
     */
    void openByIndex(unsigned int index,
                     int vid = RE4_VID, int pid = RE4_PID) {
        if (isOpen_) return;
        openChannels(vid, pid, nullptr, nullptr, index, 0, false);
    }

    /**
     * @brief USBバス番号+デバイスアドレスで開く (物理ポート固定運用)
     *
     * @param bus   USBバス番号  (ftdiEnumerate() で確認)
     * @param addr  USBデバイスアドレス
     */
    void openByBusAddr(uint8_t bus, uint8_t addr) {
        if (isOpen_) return;
        openChannels(0, 0, nullptr, nullptr, 0, 0, true, bus, addr);
    }

    void close() noexcept {
        if (!isOpen_) return;
        if (ctxA_) ftdi_usb_close(ctxA_);
        if (ctxB_) ftdi_usb_close(ctxB_);
        isOpen_ = false;
    }

    [[nodiscard]] bool isOpen() const noexcept override { return isOpen_; }

    /** @note a_high は使用しない */
    void write(uint8_t slot, uint8_t addr, uint8_t data,
               uint8_t /*a_high*/ = 0) override {
        assertOpen();
        if (slot > 3)
            throw HWError("RE4Controller: slot out of range");
        if (addr > ADDR_MASK)
            throw HWError("RE4Controller: addr out of range");
        const uint8_t addrSlot = buildAddrSlot(slot, addr);
        const uint8_t cmd[2]   = { RE4_HBE_WRITE, addrSlot };
        sendTo(ctxB_, cmd, 2, "RE4Controller: Channel B write");
        writeGpioA(data);
    }

    void reset(unsigned int pulseUs = 10u) override {
        assertOpen();
        writeGpioA(0x00);           // /RESET アサート
        waitUs(pulseUs);
        writeGpioA(RE4_AC0_RESET); // /RESET ネゲート
    }

private:

    // open系の共通処理
    void openChannels(int vid, int pid,
                      const char* serial, const char* description,
                      unsigned int index,
                      unsigned int /*reserved*/,
                      bool byBusAddr,
                      uint8_t bus = 0, uint8_t addr = 0) {
        auto openOne = [&](ftdi_context* ctx, ftdi_interface iface,
                           const char* label) {
            ftdi_set_interface(ctx, iface);
            int ret;
            if (byBusAddr) {
                ret = ftdi_usb_open_bus_addr(ctx, bus, addr);
            } else if (serial || description) {
                ret = ftdi_usb_open_desc(ctx, vid, pid, description, serial);
            } else {
                ret = ftdi_usb_open_desc_index(ctx, vid, pid,
                          nullptr, nullptr, index);
            }
            if (ret < 0)
                throw HWError("RE4Controller: " + std::string(label)
                              + " open failed: " + errStr(ctx));
        };

        openOne(ctxA_, INTERFACE_A, "Channel A");
        if (ftdi_set_bitmode(ctxA_, 0xFF, BITMODE_BITBANG) < 0)
            throw HWError("RE4Controller: Channel A set_bitmode failed: " + errStr(ctxA_));
        writeGpioA(RE4_AC0_RESET);

        openOne(ctxB_, INTERFACE_B, "Channel B");
        if (ftdi_set_bitmode(ctxB_, 0xFF, BITMODE_MCU) < 0)
            throw HWError("RE4Controller: Channel B set_bitmode(MCU) failed: " + errStr(ctxB_));

        isOpen_ = true;
    }

    static uint8_t buildAddrSlot(uint8_t slot, uint8_t addr) noexcept {
        static const uint8_t kBit[4] = {
            RE4_SLOT0, RE4_SLOT1, RE4_SLOT2, RE4_SLOT3
        };
        return static_cast<uint8_t>(
            (RE4_SLOT_ALL & ~kBit[slot]) | (addr & ADDR_MASK));
    }

    void writeGpioA(uint8_t val) {
        sendTo(ctxA_, &val, 1, "RE4Controller: Channel A GPIO");
    }

    void sendTo(ftdi_context* ctx, const uint8_t* buf, int len, const char* label) {
        uint8_t tmp[16];
        if (len > static_cast<int>(sizeof(tmp)))
            throw HWError(std::string(label) + ": buffer too large");
        std::memcpy(tmp, buf, static_cast<std::size_t>(len));
        int ret = ftdi_write_data(ctx, tmp, len);
        if (ret < 0)    throw HWError(std::string(label) + " failed: " + errStr(ctx));
        if (ret != len) throw HWError(std::string(label) + ": incomplete write");
    }

    static void waitUs(unsigned int us) noexcept {
#if defined(_WIN32)
        DWORD ms = (us + 999u) / 1000u;
        if (ms == 0) ms = 1;
        Sleep(ms);
#else
        struct timespec ts;
        ts.tv_sec  = static_cast<time_t>(us / 1'000'000u);
        ts.tv_nsec = static_cast<long>((us % 1'000'000u) * 1'000u);
        nanosleep(&ts, nullptr);
#endif
    }

    static std::string errStr(ftdi_context* ctx) {
        const char* s = ftdi_get_error_string(ctx);
        return s ? s : "(unknown)";
    }

    void assertOpen() const {
        if (!isOpen_) throw HWError("RE4Controller: device is not open");
    }

    ftdi_context* ctxA_;
    ftdi_context* ctxB_;
    bool          isOpen_;
};

} // namespace hw
