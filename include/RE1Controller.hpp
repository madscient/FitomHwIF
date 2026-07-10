#pragma once

/**
 * RE1Controller.hpp
 * RE1MB00GS / RE1EXT400 ハードウェアコントローラ
 *
 * ─── バスプロトコル ─────────────────────────────────────────────────────────
 *   FT245R の D0-D7 を経由する 2 フェーズ転送:
 *
 *   [フェーズ 1] コントロールバイト  →  74HC574 (IC2/IC3) がラッチ
 *     bit7-4 : /EXSEL3-0 (アクティブ Low、選択スロットのみ 0)
 *     bit3-0 : A3-A0
 *
 *   [フェーズ 2] データバイト  →  D7-D0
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

static constexpr int     RE1_VID    = 0x0403;
static constexpr int     RE1_PID    = 0x6001;
static constexpr uint8_t RE1_EXSEL0 = 0x10u;
static constexpr uint8_t RE1_EXSEL1 = 0x20u;
static constexpr uint8_t RE1_EXSEL2 = 0x40u;
static constexpr uint8_t RE1_EXSEL3 = 0x80u;
static constexpr uint8_t RE1_EXSEL_ALL = RE1_EXSEL0 | RE1_EXSEL1 | RE1_EXSEL2 | RE1_EXSEL3;
static constexpr uint8_t RE1_IC_RESET  = 0x00u; // ← 要確認・要変更

// ─────────────────────────────────────────────────────────────────────────────

class RE1Controller final : public HWControllerBase {
public:

    RE1Controller() : ctx_(nullptr), isOpen_(false) {
        ctx_ = ftdi_new();
        if (!ctx_) throw HWError("ftdi_new() failed: out of memory");
    }

    ~RE1Controller() override {
        close();
        if (ctx_) { ftdi_free(ctx_); ctx_ = nullptr; }
    }

    RE1Controller(RE1Controller&& o) noexcept
        : ctx_(o.ctx_), isOpen_(o.isOpen_)
    { o.ctx_ = nullptr; o.isOpen_ = false; }

    /**
     * @brief VID/PIDで開く (同種デバイスが1台のみの場合)
     */
    void open(int vid = RE1_VID, int pid = RE1_PID) {
        if (isOpen_) return;
        if (ftdi_usb_open(ctx_, vid, pid) < 0)
            throw HWError("RE1Controller: ftdi_usb_open() failed: " + errStr());
        initAfterOpen();
    }

    /**
     * @brief デスクリプション文字列で開く (推奨: EEPROMに書き込んだ製品名で識別)
     *
     * ftdi_usb_open_desc は description に前方一致でマッチする。
     *
     * @param description  EEPROMに書き込まれたデスクリプション文字列
     * @param vid          Vendor ID
     * @param pid          Product ID
     */
    void openByDescription(const std::string& description,
                           int vid = RE1_VID, int pid = RE1_PID) {
        if (isOpen_) return;
        // serial=nullptr はワイルドカード
        if (ftdi_usb_open_desc(ctx_, vid, pid, description.c_str(), nullptr) < 0)
            throw HWError("RE1Controller: description=\"" + description + "\" not found: " + errStr());
        initAfterOpen();
    }

    /**
     * @brief シリアル番号で開く
     */
    void openBySerial(const std::string& serial,
                      int vid = RE1_VID, int pid = RE1_PID) {
        if (isOpen_) return;
        // description=nullptr はワイルドカード
        if (ftdi_usb_open_desc(ctx_, vid, pid, nullptr, serial.c_str()) < 0)
            throw HWError("RE1Controller: serial=\"" + serial + "\" not found: " + errStr());
        initAfterOpen();
    }

    /**
     * @brief 接続順インデックスで開く (シリアル番号未設定の場合)
     *
     * @param index  同VID/PIDの中での順番 (0始まり、USB接続順)
     * @param vid    Vendor ID
     * @param pid    Product ID
     */
    void openByIndex(unsigned int index,
                     int vid = RE1_VID, int pid = RE1_PID) {
        if (isOpen_) return;
        if (ftdi_usb_open_desc_index(ctx_, vid, pid,
                nullptr, nullptr, index) < 0)
            throw HWError("RE1Controller: index=" + std::to_string(index)
                          + " not found: " + errStr());
        initAfterOpen();
    }

    /**
     * @brief USBバス番号+デバイスアドレスで開く (物理ポート固定運用)
     *
     * @param bus   USBバス番号  (ftdiEnumerate() で確認)
     * @param addr  USBデバイスアドレス
     */
    void openByBusAddr(uint8_t bus, uint8_t addr) {
        if (isOpen_) return;
        if (ftdi_usb_open_bus_addr(ctx_, bus, addr) < 0)
            throw HWError("RE1Controller: bus=" + std::to_string(bus)
                          + " addr=" + std::to_string(addr)
                          + " not found: " + errStr());
        initAfterOpen();
    }

    void close() noexcept {
        if (isOpen_ && ctx_) { ftdi_usb_close(ctx_); isOpen_ = false; }
    }

    [[nodiscard]] bool isOpen() const noexcept override { return isOpen_; }

    /** @note a_high は使用しない */
    void write(uint8_t slot, uint8_t addr, uint8_t data,
               uint8_t /*a_high*/ = 0) override {
        assertOpen();
        if (slot > 3)
            throw HWError("RE1Controller: slot out of range");
        if (addr > ADDR_MASK)
            throw HWError("RE1Controller: addr out of range");
        uint8_t pkt[2] = { buildCtrl(slot, addr), data };
        sendBytes(pkt, 2);
    }

    void reset(unsigned int pulseUs = 10u) override {
        assertOpen();
        uint8_t a = buildCtrl(0xFF, 0x00) & static_cast<uint8_t>(~RE1_IC_RESET);
        sendBytes(&a, 1);
        waitUs(pulseUs);
        uint8_t n = a | RE1_IC_RESET;
        sendBytes(&n, 1);
    }

private:

    void initAfterOpen() {
        if (ftdi_set_bitmode(ctx_, 0x00, BITMODE_RESET) < 0)
            throw HWError("RE1Controller: ftdi_set_bitmode failed: " + errStr());
        ftdi_tciflush(ctx_);
        ftdi_tcoflush(ctx_);
        isOpen_ = true;
    }

    static uint8_t buildCtrl(uint8_t slot, uint8_t addr) noexcept {
        uint8_t ctrl = RE1_EXSEL_ALL | (addr & ADDR_MASK);
        if (slot <= 3) {
            static const uint8_t kBit[4] = {
                RE1_EXSEL0, RE1_EXSEL1, RE1_EXSEL2, RE1_EXSEL3
            };
            ctrl &= static_cast<uint8_t>(~kBit[slot]);
        }
        return ctrl;
    }

    void sendBytes(const uint8_t* buf, int len) {
        uint8_t tmp[64];
        if (len > static_cast<int>(sizeof(tmp)))
            throw HWError("RE1Controller: buffer too large");
        std::memcpy(tmp, buf, static_cast<std::size_t>(len));
        int ret = ftdi_write_data(ctx_, tmp, len);
        if (ret < 0)    throw HWError("RE1Controller: ftdi_write_data failed: " + errStr());
        if (ret != len) throw HWError("RE1Controller: incomplete write");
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

    std::string errStr() const {
        const char* s = ftdi_get_error_string(ctx_);
        return s ? s : "(unknown)";
    }

    void assertOpen() const {
        if (!isOpen_) throw HWError("RE1Controller: device is not open");
    }

    ftdi_context* ctx_;
    bool          isOpen_;
};

} // namespace hw
