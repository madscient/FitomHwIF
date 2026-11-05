// 出所：madscient/Y8960upd_gca の b4efaf2 の src/serial/serial_win32.cpp（MIT、同じ作者）

#include "MSXGCASerial.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <setupapi.h>

#include <algorithm>
#include <cctype>
#include <cwctype>

namespace hw {

namespace {

// GUID_DEVINTERFACE_COMPORT。ntddser.h は windows.h が定義済みのマクロを定義し直して警告が出るので、
// 値だけを写した（Windows SDK 10.0.28000.0 の ntddser.h）
constexpr GUID kComPortInterface = {0x86E0D1E0, 0x8089, 0x11D0, {0x9C, 0xE4, 0x08, 0x00, 0x3E, 0x30, 0x1F, 0x73}};

std::string lastErrorText(const std::string& what)
{
    return what + " failed (Win32 error " + std::to_string(GetLastError()) + ")";
}

std::wstring widen(const std::string& s)
{
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string narrow(const std::wstring& w)
{
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

class Win32SerialPort final : public SerialPort {
public:
    explicit Win32SerialPort(const std::string& name)
    {
        // COM10 以上は \\.\ を付けないと開けない
        std::wstring path = L"\\\\.\\" + widen(name);
        handle_ = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) throw HWError(lastErrorText("open " + name));

        DCB dcb{};
        dcb.DCBlength = sizeof(dcb);
        if (!GetCommState(handle_, &dcb)) fail("GetCommState");
        dcb.BaudRate = CBR_115200;
        dcb.ByteSize = 8;
        dcb.Parity = NOPARITY;
        dcb.StopBits = ONESTOPBIT;
        dcb.fBinary = TRUE;
        dcb.fParity = FALSE;
        dcb.fOutxCtsFlow = FALSE;
        dcb.fOutxDsrFlow = FALSE;
        dcb.fDtrControl = DTR_CONTROL_ENABLE;
        dcb.fRtsControl = RTS_CONTROL_ENABLE;
        dcb.fDsrSensitivity = FALSE;
        dcb.fOutX = FALSE;
        dcb.fInX = FALSE;
        dcb.fErrorChar = FALSE;
        dcb.fNull = FALSE;
        dcb.fAbortOnError = FALSE;
        if (!SetCommState(handle_, &dcb)) fail("SetCommState");
        PurgeComm(handle_, PURGE_RXCLEAR | PURGE_TXCLEAR);
    }

    ~Win32SerialPort() override
    {
        if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
    }

    Win32SerialPort(const Win32SerialPort&) = delete;
    Win32SerialPort& operator=(const Win32SerialPort&) = delete;

    void write(const uint8_t* data, std::size_t len) override
    {
        setTimeouts(0);
        std::size_t done = 0;
        while (done < len) {
            DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(len - done, 0x10000));
            DWORD n = 0;
            if (!WriteFile(handle_, data + done, chunk, &n, nullptr)) fail("WriteFile");
            if (n == 0) throw HWError("WriteFile timed out");
            done += n;
        }
    }

    std::size_t read(uint8_t* buf, std::size_t len, std::chrono::milliseconds timeout) override
    {
        if (len == 0) return 0;
        setTimeouts(static_cast<DWORD>(std::max<long long>(1, timeout.count())));
        DWORD n = 0;
        DWORD want = static_cast<DWORD>(std::min<std::size_t>(len, 0x10000));
        if (!ReadFile(handle_, buf, want, &n, nullptr)) fail("ReadFile");
        return n;
    }

private:
    [[noreturn]] void fail(const char* what) { throw HWError(lastErrorText(what)); }

    // ReadIntervalTimeout と ReadTotalTimeoutMultiplier を MAXDWORD にすると、ReadFile は
    // 1 バイトでも届けばすぐ戻り、何も届かなければ ReadTotalTimeoutConstant で戻る
    void setTimeouts(DWORD readMs)
    {
        if (readMs == 0) readMs = currentReadMs_ == 0 ? 1 : currentReadMs_;
        if (readMs == currentReadMs_) return;
        COMMTIMEOUTS t{};
        t.ReadIntervalTimeout = MAXDWORD;
        t.ReadTotalTimeoutMultiplier = MAXDWORD;
        t.ReadTotalTimeoutConstant = readMs;
        t.WriteTotalTimeoutMultiplier = 0;
        t.WriteTotalTimeoutConstant = 5000;
        if (!SetCommTimeouts(handle_, &t)) fail("SetCommTimeouts");
        currentReadMs_ = readMs;
    }

    HANDLE handle_ = INVALID_HANDLE_VALUE;
    DWORD currentReadMs_ = 0;
};

bool containsMgaId(const std::wstring& multiSz)
{
    wchar_t want[32];
    swprintf(want, 32, L"VID_%04X&PID_%04X", kMgaVendorId, kMgaProductId);
    for (const wchar_t* p = multiSz.c_str(); *p != L'\0'; p += wcslen(p) + 1) {
        std::wstring id(p);
        std::transform(id.begin(), id.end(), id.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towupper(c)); });
        if (id.find(want) != std::wstring::npos) return true;
    }
    return false;
}

} // namespace

std::unique_ptr<SerialPort> openSerialPort(const std::string& name)
{
    return std::make_unique<Win32SerialPort>(name);
}

std::vector<SerialPortInfo> findMgaPorts()
{
    std::vector<SerialPortInfo> found;
    HDEVINFO set = SetupDiGetClassDevsW(&kComPortInterface, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) throw HWError(lastErrorText("SetupDiGetClassDevs"));

    SP_DEVINFO_DATA info{};
    info.cbSize = sizeof(info);
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &info); ++i) {
        DWORD size = 0;
        SetupDiGetDeviceRegistryPropertyW(set, &info, SPDRP_HARDWAREID, nullptr, nullptr, 0, &size);
        if (size == 0) continue;
        std::wstring ids(size / sizeof(wchar_t) + 2, L'\0');
        if (!SetupDiGetDeviceRegistryPropertyW(set, &info, SPDRP_HARDWAREID, nullptr,
                                               reinterpret_cast<BYTE*>(ids.data()), size, nullptr)) {
            continue;
        }
        if (!containsMgaId(ids)) continue;

        HKEY key = SetupDiOpenDevRegKey(set, &info, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
        if (key == INVALID_HANDLE_VALUE) continue;
        wchar_t name[64] = {};
        DWORD nameSize = sizeof(name) - sizeof(wchar_t);
        DWORD type = 0;
        LONG rc = RegQueryValueExW(key, L"PortName", nullptr, &type, reinterpret_cast<BYTE*>(name), &nameSize);
        RegCloseKey(key);
        if (rc != ERROR_SUCCESS || type != REG_SZ) continue;

        found.push_back({narrow(name), narrow(std::wstring(ids.c_str()))});
    }
    SetupDiDestroyDeviceInfoList(set);
    return found;
}

bool sameSerialPort(const std::string& given, const std::string& found)
{
    std::string g = given.rfind("\\\\.\\", 0) == 0 ? given.substr(4) : given;
    return std::equal(g.begin(), g.end(), found.begin(), found.end(), [](char a, char b) {
        return std::toupper(static_cast<unsigned char>(a)) == std::toupper(static_cast<unsigned char>(b));
    });
}

} // namespace hw
