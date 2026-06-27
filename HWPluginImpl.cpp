/**
 * HWPluginImpl.cpp
 * FITOM_X IHWPlugin 実装
 *
 * ビルド: fitom_hw SHARED ターゲット、FITOM_HW_PLUGIN_EXPORTS 定義済みでコンパイル。
 *
 * スレッドセーフ:
 *   HWPlugin_Write / HWPlugin_WriteBlock は MIDI 処理スレッドから
 *   並行して呼ばれるため、デバイスごとに mutex で USB バスを排他する。
 */

// Windows: boost/asio.hpp (winsock2.h) を windows.h より先にインクルード
#include "SPFMController.hpp"
#include "RE1Controller.hpp"
#include "RE4Controller.hpp"
#include "FTDIDeviceInfo.hpp"
#include "IHWPlugin.h"

#include <nlohmann/json.hpp>

#include <memory>
#include <mutex>
#include <string>
#include <cstring>

using json = nlohmann::json;

// ─────────────────────────────────────────────────────────────────────────────
// 内部デバイスコンテキスト
//
// IHWPlugin.h の HWHandle は HWDeviceOpaque* として定義されているため、
// HWDeviceOpaque を継承した実装構造体を用意する。
// ─────────────────────────────────────────────────────────────────────────────

struct HWDeviceOpaque {
    std::unique_ptr<hw::HWControllerBase> ctrl;
    std::mutex                            mtx;   ///< Write/WriteBlock の排他
    uint8_t                               slot;  ///< 固定スロット番号
    int                                   clock; ///< マスタークロック Hz
    int                                   pan;   ///< パノラマ (0=Stereo 1=L 2=R 3=Mono)

    HWDeviceOpaque(std::unique_ptr<hw::HWControllerBase> c,
                   uint8_t s, int clk, int p)
        : ctrl(std::move(c)), slot(s), clock(clk), pan(p) {}
};

// ─────────────────────────────────────────────────────────────────────────────
// HWPlugin_GetName
// ─────────────────────────────────────────────────────────────────────────────

extern "C" FITOM_HWP_API const char* FITOM_HWP_CALL HWPlugin_GetName() {
    return "FitomIFTest";
}

// ─────────────────────────────────────────────────────────────────────────────
// HWPlugin_Enumerate
// ─────────────────────────────────────────────────────────────────────────────

extern "C" FITOM_HWP_API const char* FITOM_HWP_CALL HWPlugin_Enumerate() {
    json arr = json::array();

    // ── FTDI デバイス (RE1 / RE4) ──────────────────────────────────────────
    try {
        for (auto& d : hw::ftdiEnumerate()) {
            json entry;
            if      (d.pid == 0x6001) entry["type"] = "RE1";
            else if (d.pid == 0x6010) entry["type"] = "RE4";
            else continue;
            entry["serial"] = d.serial;
            entry["index"]  = 0;
            arr.push_back(std::move(entry));
        }
    } catch (...) {}

    // ── SPFM 系: COMポート候補をスキャン ────────────────────────────────────
#if defined(_WIN32)
    static const char* kPorts[] = {
        "COM1","COM2","COM3","COM4","COM5","COM6","COM7","COM8",
        "COM9","COM10","COM11","COM12", nullptr
    };
#else
    static const char* kPorts[] = {
        "/dev/ttyUSB0","/dev/ttyUSB1","/dev/ttyUSB2","/dev/ttyUSB3",
        "/dev/ttyACM0","/dev/ttyACM1", nullptr
    };
#endif

    int lightIdx = 0, towerIdx = 0;
    for (int i = 0; kPorts[i]; ++i) {
        try {
            hw::SPFMLight light(kPorts[i]);
            json e; e["type"]="SPFM_LIGHT"; e["port"]=kPorts[i]; e["index"]=lightIdx++;
            arr.push_back(std::move(e));
            continue;
        } catch (...) {}
        try {
            hw::SPFMTower tower(kPorts[i]);
            json e; e["type"]="SPFM_TOWER"; e["port"]=kPorts[i]; e["index"]=towerIdx++;
            arr.push_back(std::move(e));
        } catch (...) {}
    }

    std::string s = arr.dump();
    char* buf = new char[s.size() + 1];
    std::memcpy(buf, s.c_str(), s.size() + 1);
    return buf;
}

extern "C" FITOM_HWP_API void FITOM_HWP_CALL HWPlugin_FreeString(const char* str) {
    delete[] str;
}

// ─────────────────────────────────────────────────────────────────────────────
// HWPlugin_Open
// ─────────────────────────────────────────────────────────────────────────────

extern "C" FITOM_HWP_API HWResult FITOM_HWP_CALL
HWPlugin_Open(const char* params_json, HWHandle* out_handle) {
    if (!params_json || !out_handle) return HW_ERR_INVALID_ARG;
    *out_handle = nullptr;

    json p;
    try { p = json::parse(params_json); }
    catch (...) { return HW_ERR_INVALID_ARG; }

    if (!p.contains("type") || !p["type"].is_string())
        return HW_ERR_INVALID_ARG;

    const std::string type  = p["type"].get<std::string>();
    const std::string serial= p.value("serial", "");
    const std::string port  = p.value("port",   "");
    const int         index = p.value("index",  0);
    const uint8_t     slot  = static_cast<uint8_t>(p.value("slot",  0));
    const int         clock = p.value("clock",  0);
    const int         pan   = p.value("pan",    0);

    std::unique_ptr<hw::HWControllerBase> ctrl;
    try {
        if (type == "RE1") {
            auto re1 = std::make_unique<hw::RE1Controller>();
            serial.empty() ? re1->openByIndex(static_cast<unsigned>(index))
                           : re1->openBySerial(serial);
            ctrl = std::move(re1);

        } else if (type == "RE4") {
            auto re4 = std::make_unique<hw::RE4Controller>();
            serial.empty() ? re4->openByIndex(static_cast<unsigned>(index))
                           : re4->openBySerial(serial);
            ctrl = std::move(re4);

        } else if (type == "SPFM_TOWER") {
            if (port.empty()) return HW_ERR_INVALID_ARG;
            ctrl = std::make_unique<hw::SPFMTower>(port);

        } else if (type == "SPFM_LIGHT") {
            if (port.empty()) return HW_ERR_INVALID_ARG;
            ctrl = std::make_unique<hw::SPFMLight>(port);

        } else {
            return HW_ERR_INVALID_ARG;
        }
    } catch (const hw::HWError&) { return HW_ERR_OPEN_FAILED; }
    catch (...)                   { return HW_ERR_OPEN_FAILED; }

    *out_handle = new HWDeviceOpaque(std::move(ctrl), slot, clock, pan);
    return HW_OK;
}

extern "C" FITOM_HWP_API void FITOM_HWP_CALL HWPlugin_Close(HWHandle handle) {
    delete handle;
}

// ─────────────────────────────────────────────────────────────────────────────
// I/O
// ─────────────────────────────────────────────────────────────────────────────

extern "C" FITOM_HWP_API HWResult FITOM_HWP_CALL
HWPlugin_Write(HWHandle handle, uint16_t addr, uint8_t data) {
    if (!handle) return HW_ERR_INVALID_ARG;
    const uint8_t a_high   = static_cast<uint8_t>(addr >> 8);
    const uint8_t reg_addr = static_cast<uint8_t>(addr & 0xFF);
    try {
        std::lock_guard<std::mutex> lk(handle->mtx);
        handle->ctrl->write(handle->slot, reg_addr, data, a_high);
    } catch (...) { return HW_ERR_IO; }
    return HW_OK;
}

extern "C" FITOM_HWP_API HWResult FITOM_HWP_CALL
HWPlugin_WriteBlock(HWHandle handle, uint8_t startAddr,
                    const uint8_t* data, size_t len) {
    if (!handle || !data) return HW_ERR_INVALID_ARG;
    try {
        std::lock_guard<std::mutex> lk(handle->mtx);
        handle->ctrl->writeBlock(handle->slot, startAddr, data, len);
    } catch (...) { return HW_ERR_IO; }
    return HW_OK;
}

extern "C" FITOM_HWP_API HWResult FITOM_HWP_CALL
HWPlugin_Reset(HWHandle handle, unsigned int pulse_us) {
    if (!handle) return HW_ERR_INVALID_ARG;
    try { handle->ctrl->reset(pulse_us); }
    catch (...) { return HW_ERR_IO; }
    return HW_OK;
}

// ─────────────────────────────────────────────────────────────────────────────
// メタ情報
// ─────────────────────────────────────────────────────────────────────────────

extern "C" FITOM_HWP_API int FITOM_HWP_CALL HWPlugin_GetClock(HWHandle handle) {
    return handle ? handle->clock : 0;
}

extern "C" FITOM_HWP_API int FITOM_HWP_CALL HWPlugin_GetPanpot(HWHandle handle) {
    return handle ? handle->pan : 0;
}

extern "C" FITOM_HWP_API bool FITOM_HWP_CALL HWPlugin_IsOpen(HWHandle handle) {
    return handle && handle->ctrl && handle->ctrl->isOpen();
}
