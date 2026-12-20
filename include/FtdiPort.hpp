#pragma once

/**
 * FtdiPort.hpp
 * RE1・RE4 が FTDI のチップを開いて読み書きする口 (hw::FtdiPort)。
 * Windows は FTDI の D2XX (ftd2xx.dll)、ほかは libftdi1 を使う。
 *
 * Windows で libftdi を使わないのは、libftdi が通る libusb が、FTDI の標準のドライバ (FTDIBUS) の
 * 付いた装置を開けないため (libusb の Windows の裏側が扱うのは WinUSB・libusbK・libusb0 だけ)。
 * ftd2xx.dll はリンクせず、初めて開くときに読み込む。FTDI のドライバの無いマシンでも fitom_hw.dll を
 * 読み込めるようにするため。関数の型は SDK の ftd2xx.h から decltype で取る。
 */

#include "HWControllerBase.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
// Boost.Asio と同じ翻訳単位に入るので、windows.h より先に winsock2.h を取り込む
#  include <winsock2.h>
#  include <windows.h>
#  include <ftd2xx.h>
#else
#  include <ftdi.h>
#endif

namespace hw {

// set_bitmode のモード。libftdi の BITMODE_* と D2XX の FT_BITMODE_* は同じ値
static constexpr uint8_t FTDI_MODE_RESET         = 0x00u;
static constexpr uint8_t FTDI_MODE_ASYNC_BITBANG = 0x01u;
static constexpr uint8_t FTDI_MODE_MCU_HOST      = 0x08u;

enum class FtdiChannel {
    Single,  ///< 1 チャネルのチップ (FT245R など)
    A,       ///< 2 チャネルのチップのチャネル A (FT2232D)
};

/** @brief 開く装置の選び方。優先は description > serial > index */
struct FtdiSelector {
    std::string description;  ///< EEPROM のデスクリプション (完全一致)
    std::string serial;       ///< EEPROM のシリアル番号 (完全一致)
    unsigned    index = 0;    ///< 同じ VID/PID の中での順番 (0 始まり)
};

/** @brief D2XX の装置の一覧の 1 行 (選び方の試験から見る) */
struct FtdiListEntry {
    bool        opened   = false;  ///< ほかで開かれている。D2XX は名前もシリアル番号も返さない
    uint32_t    id       = 0;      ///< (VID << 16) | PID
    uint32_t    location = 0;      ///< D2XX の Location ID
    std::string serial;
    std::string description;
};

// 2 チャネルのチップは、D2XX の一覧にチャネルごとに並ぶ。シリアル番号にはチャネルの文字 (A, B) が
// 足される (ftd2xx.h の、シリアル番号の長さの注記)。デスクリプションに " A" が足されるのは D2XX の
// 慣習で、資料では確かめていない。どちらかが合えばチャネル A とみる
inline bool ftdiIsChannelA(const FtdiListEntry& e) {
    const auto endsWith = [](const std::string& s, const char* tail) {
        const std::size_t n = std::strlen(tail);
        return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
    };
    return endsWith(e.serial, "A") || endsWith(e.description, " A");
}

/**
 * @brief D2XX の一覧から開く行を選ぶ。見つからなければ空
 * @note ほかで開かれている行は名前を持たないので、どの選び方でも選ばない
 */
inline std::optional<std::size_t> ftdiSelect(const std::vector<FtdiListEntry>& list,
                                             int vid, int pid, FtdiChannel ch,
                                             const FtdiSelector& sel) {
    const uint32_t id = (static_cast<uint32_t>(vid) << 16) | static_cast<uint32_t>(pid & 0xFFFF);
    const bool chA = ch == FtdiChannel::A;
    unsigned remaining = sel.index;
    for (std::size_t i = 0; i < list.size(); ++i) {
        const FtdiListEntry& e = list[i];
        if (e.opened || e.id != id) continue;
        if (!sel.description.empty()) {
            if (e.description == (chA ? sel.description + " A" : sel.description)) return i;
        } else if (!sel.serial.empty()) {
            if (e.serial == (chA ? sel.serial + "A" : sel.serial)) return i;
        } else {
            if (chA && !ftdiIsChannelA(e)) continue;
            if (remaining == 0) return i;
            --remaining;
        }
    }
    return std::nullopt;
}

#if defined(_WIN32)

namespace detail {

struct D2xxApi {
    decltype(&::FT_CreateDeviceInfoList) CreateDeviceInfoList;
    decltype(&::FT_GetDeviceInfoList)    GetDeviceInfoList;
    decltype(&::FT_OpenEx)               OpenEx;
    decltype(&::FT_Close)                Close;
    decltype(&::FT_Write)                Write;
    decltype(&::FT_Read)                 Read;
    decltype(&::FT_GetQueueStatus)       GetQueueStatus;
    decltype(&::FT_SetBaudRate)          SetBaudRate;
    decltype(&::FT_SetBitMode)           SetBitMode;
    decltype(&::FT_Purge)                Purge;
    decltype(&::FT_ResetDevice)          ResetDevice;
    decltype(&::FT_SetFlowControl)       SetFlowControl;
    decltype(&::FT_SetTimeouts)          SetTimeouts;
};

/** @brief ftd2xx.dll を読み込む。読めないか関数が欠けていれば nullptr (結果は覚えておく) */
inline const D2xxApi* d2xxApi() {
    static const D2xxApi* const api = []() -> const D2xxApi* {
        const HMODULE m = ::LoadLibraryW(L"ftd2xx.dll");
        if (!m) return nullptr;
        static D2xxApi a{};
        bool ok = true;
        const auto bind = [&](auto& fn, const char* name) {
            fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(
                reinterpret_cast<void*>(::GetProcAddress(m, name)));
            ok = ok && fn != nullptr;
        };
        bind(a.CreateDeviceInfoList, "FT_CreateDeviceInfoList");
        bind(a.GetDeviceInfoList,    "FT_GetDeviceInfoList");
        bind(a.OpenEx,               "FT_OpenEx");
        bind(a.Close,                "FT_Close");
        bind(a.Write,                "FT_Write");
        bind(a.Read,                 "FT_Read");
        bind(a.GetQueueStatus,       "FT_GetQueueStatus");
        bind(a.SetBaudRate,          "FT_SetBaudRate");
        bind(a.SetBitMode,           "FT_SetBitMode");
        bind(a.Purge,                "FT_Purge");
        bind(a.ResetDevice,          "FT_ResetDevice");
        bind(a.SetFlowControl,       "FT_SetFlowControl");
        bind(a.SetTimeouts,          "FT_SetTimeouts");
        return ok ? &a : nullptr;
    }();
    return api;
}

inline const D2xxApi& d2xxApiOrThrow(const std::string& owner) {
    const D2xxApi* api = d2xxApi();
    if (!api)
        throw HWError(owner + ": ftd2xx.dll could not be loaded (install the FTDI D2XX driver)");
    return *api;
}

// 文字列の欄は、長さいっぱいだと NUL で終わらない (ftd2xx.h の注記)
template <std::size_t N>
inline std::string d2xxString(const char (&field)[N]) {
    std::size_t n = 0;
    while (n < N && field[n] != '\0') ++n;
    return std::string(field, n);
}

inline std::vector<FtdiListEntry> d2xxList(const D2xxApi& api, const std::string& owner) {
    DWORD count = 0;
    if (api.CreateDeviceInfoList(&count) != FT_OK)
        throw HWError(owner + ": FT_CreateDeviceInfoList failed");
    std::vector<FtdiListEntry> out;
    if (count == 0) return out;
    std::vector<FT_DEVICE_LIST_INFO_NODE> nodes(count);
    if (api.GetDeviceInfoList(nodes.data(), &count) != FT_OK)
        throw HWError(owner + ": FT_GetDeviceInfoList failed");
    nodes.resize(count);
    for (const auto& n : nodes) {
        FtdiListEntry e;
        e.opened      = (n.Flags & FT_FLAGS_OPENED) != 0;
        e.id          = static_cast<uint32_t>(n.ID);
        e.location    = static_cast<uint32_t>(n.LocId);
        e.serial      = d2xxString(n.SerialNumber);
        e.description = d2xxString(n.Description);
        out.push_back(std::move(e));
    }
    return out;
}

} // namespace detail

#endif // _WIN32

// ─────────────────────────────────────────────────────────────────────────────

class FtdiPort {
public:

    /** @param owner 例外のメッセージの頭に付ける名前 */
    explicit FtdiPort(std::string owner) : owner_(std::move(owner)) {
#if !defined(_WIN32)
        ctx_ = ftdi_new();
        if (!ctx_) throw HWError(owner_ + ": ftdi_new() failed: out of memory");
#endif
    }

    ~FtdiPort() {
        close();
#if !defined(_WIN32)
        if (ctx_) ftdi_free(ctx_);
#endif
    }

    FtdiPort(const FtdiPort&) = delete;
    FtdiPort& operator=(const FtdiPort&) = delete;

    FtdiPort(FtdiPort&& o) noexcept
        : owner_(std::move(o.owner_)), isOpen_(o.isOpen_)
#if defined(_WIN32)
        , handle_(o.handle_)
#else
        , ctx_(o.ctx_)
#endif
    {
        o.isOpen_ = false;
#if defined(_WIN32)
        o.handle_ = nullptr;
#else
        o.ctx_ = nullptr;
#endif
    }

    [[nodiscard]] bool isOpen() const noexcept { return isOpen_; }

    void open(int vid, int pid, FtdiChannel ch, const FtdiSelector& sel) {
        if (isOpen_) return;
#if defined(_WIN32)
        const auto& api = detail::d2xxApiOrThrow(owner_);
        const auto list = detail::d2xxList(api, owner_);
        const auto hit = ftdiSelect(list, vid, pid, ch, sel);
        if (!hit)
            throw HWError(owner_ + ": open failed: " + notFoundMessage(list, vid, pid, sel));
        const FtdiListEntry& e = list[*hit];
        FT_HANDLE h = nullptr;
        FT_STATUS st;
        if (e.location != 0) {
            st = api.OpenEx(reinterpret_cast<PVOID>(static_cast<uintptr_t>(e.location)),
                            FT_OPEN_BY_LOCATION, &h);
        } else if (!e.serial.empty()) {
            st = api.OpenEx(const_cast<char*>(e.serial.c_str()), FT_OPEN_BY_SERIAL_NUMBER, &h);
        } else {
            throw HWError(owner_ + ": open failed: the device has neither a location nor a serial number");
        }
        check(st, "open");
        handle_ = h;
        isOpen_ = true;
        check(api.SetTimeouts(handle_, kReadTimeoutMs, kWriteTimeoutMs), "set_timeouts");
#else
        if (ch == FtdiChannel::A && ftdi_set_interface(ctx_, INTERFACE_A) < 0) fail("set_interface");
        int r;
        if (!sel.description.empty())
            r = ftdi_usb_open_desc(ctx_, vid, pid, sel.description.c_str(), nullptr);
        else if (!sel.serial.empty())
            r = ftdi_usb_open_desc(ctx_, vid, pid, nullptr, sel.serial.c_str());
        else
            r = ftdi_usb_open_desc_index(ctx_, vid, pid, nullptr, nullptr, sel.index);
        if (r < 0) fail("open");
        isOpen_ = true;
#endif
    }

    void close() noexcept {
        if (!isOpen_) return;
#if defined(_WIN32)
        if (const auto* api = detail::d2xxApi()) api->Close(handle_);
        handle_ = nullptr;
#else
        if (ctx_) ftdi_usb_close(ctx_);
#endif
        isOpen_ = false;
    }

    void resetDevice() {
#if defined(_WIN32)
        check(api().ResetDevice(handle_), "reset_device");
#else
        if (ftdi_usb_reset(ctx_) < 0) fail("usb_reset");
#endif
    }

    /** @brief 送受信のバッファを捨てる */
    void purge() {
#if defined(_WIN32)
        check(api().Purge(handle_, FT_PURGE_RX | FT_PURGE_TX), "purge");
#else
        if (ftdi_tcioflush(ctx_) < 0) fail("tcioflush");
#endif
    }

    void setFlowRtsCts() {
#if defined(_WIN32)
        check(api().SetFlowControl(handle_, FT_FLOW_RTS_CTS, 0, 0), "set_flow_control");
#else
        if (ftdi_setflowctrl(ctx_, SIO_RTS_CTS_HS) < 0) fail("setflowctrl");
#endif
    }

    void setBitMode(uint8_t mask, uint8_t mode) {
#if defined(_WIN32)
        check(api().SetBitMode(handle_, mask, mode), "set_bitmode");
#else
        if (ftdi_set_bitmode(ctx_, mask, mode) < 0) fail("set_bitmode");
#endif
    }

    /**
     * @brief ビットバングの間に、チップのボーレートの分周を baud で決める
     * @note 非同期ビットバングでピンにバイトが出る速さは、AN232R-01 の 2 章ではこのボーレートの 16 倍。
     *       FT245R で測った値は 4 倍ほど (RE1_BYTE_NS)
     */
    void setBitbangBaud(int baud) {
#if defined(_WIN32)
        check(api().SetBaudRate(handle_, static_cast<ULONG>(baud)), "set_baudrate");
#else
        // libftdi はビットバングの間、渡した値を 4 倍してから分周を決める (libftdi 1.5 の
        // ftdi_set_baudrate)。D2XX と同じ分周にするため 4 で割って渡す
        if (ftdi_set_baudrate(ctx_, baud / 4) < 0) fail("set_baudrate");
#endif
    }

    /** @brief len バイトを全部書く。書けなければ例外 */
    void write(const uint8_t* data, std::size_t len, const char* label) {
#if defined(_WIN32)
        DWORD written = 0;
        check(api().Write(handle_, const_cast<uint8_t*>(data), static_cast<DWORD>(len), &written), label);
        const bool complete = written == static_cast<DWORD>(len);
#else
        const int r = ftdi_write_data(ctx_, data, static_cast<int>(len));
        if (r < 0) fail(label);
        const bool complete = r == static_cast<int>(len);
#endif
        if (!complete)
            throw HWError(owner_ + ": " + label + ": incomplete write");
    }

    /** @brief 受信済みのバイトを len まで読む。無ければ 0 */
    std::size_t read(uint8_t* buf, std::size_t len, const char* label) {
#if defined(_WIN32)
        DWORD queued = 0;
        check(api().GetQueueStatus(handle_, &queued), label);
        if (queued == 0) return 0;
        const DWORD want = queued < len ? queued : static_cast<DWORD>(len);
        DWORD got = 0;
        check(api().Read(handle_, buf, want, &got), label);
        return got;
#else
        const int r = ftdi_read_data(ctx_, buf, static_cast<int>(len));
        if (r < 0) fail(label);
        return static_cast<std::size_t>(r);
#endif
    }

    /** @brief PC に届いて溜まっているバイトを捨てる。新しく届くのは待たない */
    void discardInput() {
#if defined(_WIN32)
        uint8_t junk[16384];
        DWORD queued = 0;
        check(api().GetQueueStatus(handle_, &queued), "discard_input");
        while (queued > 0) {
            const DWORD want = queued < sizeof(junk) ? queued : static_cast<DWORD>(sizeof(junk));
            DWORD got = 0;
            check(api().Read(handle_, junk, want, &got), "discard_input");
            if (got == 0) break;
            queued -= got;
        }
#else
        // libftdi は読みに行ったときだけ受信するので、PC の側に溜まる列が無い。ここで読みに行くと、
        // ビットバングの間は返ってくるバイトが尽きないので、読む量だけ待たされる
#endif
    }

private:

#if defined(_WIN32)
    static constexpr ULONG kReadTimeoutMs  = 500;
    static constexpr ULONG kWriteTimeoutMs = 5000;

    const detail::D2xxApi& api() const { return detail::d2xxApiOrThrow(owner_); }

    void check(FT_STATUS st, const char* label) const {
        if (st != FT_OK)
            throw HWError(owner_ + ": " + label + " failed: FT_STATUS " + std::to_string(st));
    }

    // ほかで開かれている装置は、一覧に名前が出ない。プロファイルの書き違いと見分けられるよう、
    // 同じ VID/PID で見えたものを並べる
    static std::string notFoundMessage(const std::vector<FtdiListEntry>& list,
                                       int vid, int pid, const FtdiSelector& sel) {
        std::string want = !sel.description.empty() ? "description \"" + sel.description + "\""
                         : !sel.serial.empty()      ? "serial \"" + sel.serial + "\""
                         : "index " + std::to_string(sel.index);
        const uint32_t id = (static_cast<uint32_t>(vid) << 16) | static_cast<uint32_t>(pid & 0xFFFF);
        std::string seen;
        std::size_t busy = 0;
        for (const auto& e : list) {
            if (e.opened) { ++busy; continue; }
            if (e.id != id) continue;
            if (!seen.empty()) seen += ", ";
            seen += "\"" + e.description + "\" [" + e.serial + "]";
        }
        std::string msg = "no FTDI device matched " + want + ". Seen with the same VID:PID: "
                        + (seen.empty() ? "(none)" : seen);
        if (busy > 0)
            msg += ". " + std::to_string(busy) + " FTDI device(s) are open in another program and show no name";
        return msg;
    }
#else
    [[noreturn]] void fail(const char* label) const {
        const char* s = ftdi_get_error_string(ctx_);
        throw HWError(owner_ + ": " + label + " failed: " + (s ? s : "(unknown)"));
    }
#endif

    std::string owner_;
    bool        isOpen_ = false;
#if defined(_WIN32)
    FT_HANDLE   handle_ = nullptr;
#else
    ftdi_context* ctx_ = nullptr;
#endif
};

} // namespace hw
