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
#include "fitom/IHWPlugin.h"

#include <nlohmann/json.hpp>

#include <memory>
#include <mutex>
#include <atomic>
#include <thread>
#include <deque>
#include <chrono>
#include <string>
#include <cstring>

using json = nlohmann::json;

// ─────────────────────────────────────────────────────────────────────────────
// 内部デバイスコンテキスト
//
// IHWPlugin.h の HWHandle は HWDeviceOpaque* として定義されているため、
// HWDeviceOpaque を継承した実装構造体を用意する。
// ─────────────────────────────────────────────────────────────────────────────

// ─── 遅延キュー用エントリ ────────────────────────────────────────────────────
// HWPlugin_SetDelaySamples で設定された遅延量だけ write() を遅らせるため、
// タイムスタンプ付きの書き込みコマンドをキューに積み、
// 専用スレッドで指定サンプル数後に USB 転送を実行する。

struct WriteCmd {
    uint16_t addr;
    uint8_t  data;
    uint64_t fire_sample; ///< この累積サンプル数に達したら送出する
};

struct HWDeviceOpaque {
    std::unique_ptr<hw::HWControllerBase> ctrl;
    std::mutex                            mtx;              ///< Write/WriteBlock の排他
    uint8_t                               slot;             ///< 固定スロット番号
    int                                   clock;            ///< マスタークロック Hz
    int                                   pan;              ///< パノラマ (0=Stereo 1=L 2=R)
    uint32_t                              sample_rate;      ///< サンプルレート Hz (遅延計算用)
    std::atomic<uint32_t>                 delay_samples{0}; ///< SetDelaySamples で設定

    // ── 遅延送出スレッド ──────────────────────────────────────────────────
    // delay_samples > 0 のとき有効。
    // wall-clock から累積サンプル位置を推算し、
    // fire_sample <= sample_pos のコマンドを順次 USB 転送する。
    std::atomic<uint64_t>                 sample_pos{0};
    std::mutex                            queue_mtx;
    std::deque<WriteCmd>                  write_queue;
    std::thread                           flush_thread;
    std::atomic<bool>                     flush_running{false};

    HWDeviceOpaque(std::unique_ptr<hw::HWControllerBase> c,
                   uint8_t s, int clk, int p, uint32_t sr)
        : ctrl(std::move(c)), slot(s), clock(clk), pan(p), sample_rate(sr) {}

    ~HWDeviceOpaque() {
        stopFlushThread();
    }

    void startFlushThread() {
        flush_running = true;
        flush_thread = std::thread([this] {
            using Clock    = std::chrono::steady_clock;
            using Microsec = std::chrono::microseconds;
            const auto t0  = Clock::now();
            const uint32_t sr = sample_rate > 0 ? sample_rate : 44100u;

            while (flush_running) {
                // wall-clock から累積サンプル位置を推算して更新
                const auto elapsed_us =
                    std::chrono::duration_cast<Microsec>(Clock::now() - t0).count();
                sample_pos.store(
                    static_cast<uint64_t>(elapsed_us) * sr / 1'000'000ULL);
                flushQueue();
                std::this_thread::sleep_for(Microsec(100));
            }
            // 終了前に残留コマンドを全送出
            sample_pos.store(UINT64_MAX);
            flushQueue();
        });
    }

    void stopFlushThread() {
        if (flush_running) {
            flush_running = false;
            if (flush_thread.joinable()) flush_thread.join();
        }
    }

    // fire_sample <= sample_pos のコマンドを送出する
    void flushQueue() {
        std::lock_guard<std::mutex> ql(queue_mtx);
        while (!write_queue.empty() &&
               write_queue.front().fire_sample <= sample_pos.load()) {
            const WriteCmd& cmd = write_queue.front();
            const uint8_t a_high   = static_cast<uint8_t>(cmd.addr >> 8);
            const uint8_t reg_addr = static_cast<uint8_t>(cmd.addr & 0xFF);
            try {
                std::lock_guard<std::mutex> dl(mtx);
                ctrl->write(slot, reg_addr, cmd.data, a_high);
            } catch (...) {}
            write_queue.pop_front();
        }
    }

    // 遅延を考慮した write。delay_samples==0 なら即時送出。
    HWResult writeDelayed(uint16_t addr, uint8_t data) {
        const uint32_t delay = delay_samples.load();
        if (delay == 0) {
            const uint8_t a_high   = static_cast<uint8_t>(addr >> 8);
            const uint8_t reg_addr = static_cast<uint8_t>(addr & 0xFF);
            try {
                std::lock_guard<std::mutex> lk(mtx);
                ctrl->write(slot, reg_addr, data, a_high);
            } catch (...) { return HW_ERR_IO; }
        } else {
            WriteCmd cmd{addr, data, sample_pos.load() + delay};
            std::lock_guard<std::mutex> ql(queue_mtx);
            write_queue.push_back(cmd);
        }
        return HW_OK;
    }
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

// ─────────────────────────────────────────────────────────────────────────────
// HWPlugin_Enumerate
// ─────────────────────────────────────────────────────────────────────────────

// SPFM スキャンはポートへの接続試行を伴うため時間がかかる。
// call_once でキャッシュし、2回目以降はスキャンをスキップする。
// 再スキャンが必要な場合は DLL を再ロードすること。

static std::string buildEnumerateJson() {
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

    return arr.dump();
}

static std::once_flag g_enum_once;
static std::string    g_enum_cache;

extern "C" FITOM_HWP_API const char* FITOM_HWP_CALL HWPlugin_Enumerate() {
    std::call_once(g_enum_once, [] { g_enum_cache = buildEnumerateJson(); });
    char* buf = new char[g_enum_cache.size() + 1];
    std::memcpy(buf, g_enum_cache.c_str(), g_enum_cache.size() + 1);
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

    const std::string type        = p["type"].get<std::string>();
    const std::string serial      = p.value("serial",       "");
    const std::string port        = p.value("port",         "");
    const int         index       = p.value("index",         0);
    const uint8_t     slot        = static_cast<uint8_t>(p.value("slot",  0));
    const int         clock       = p.value("clock",         0);
    const int         pan         = p.value("pan",           0);
    const uint32_t    sample_rate = p.value("sample_rate", 44100u);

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

    *out_handle = new HWDeviceOpaque(std::move(ctrl), slot, clock, pan, sample_rate);
    (*out_handle)->startFlushThread();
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
    return handle->writeDelayed(addr, data);
}

extern "C" FITOM_HWP_API HWResult FITOM_HWP_CALL
HWPlugin_WriteBlock(HWHandle handle, uint8_t startAddr,
                    const uint8_t* data, size_t len) {
    if (!handle || !data) return HW_ERR_INVALID_ARG;
    for (size_t i = 0; i < len; ++i) {
        const uint16_t addr = static_cast<uint16_t>((startAddr + i) & 0xFF);
        HWResult r = handle->writeDelayed(addr, data[i]);
        if (r != HW_OK) return r;
    }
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

// ─────────────────────────────────────────────────────────────────────────────
// レイテンシ同期
// ─────────────────────────────────────────────────────────────────────────────

// 物理チップは即時デバイスなのでレイテンシは 0
extern "C" FITOM_HWP_API uint32_t FITOM_HWP_CALL
HWPlugin_GetLatencySamples(HWHandle handle) {
    (void)handle;
    return 0;
}

// FITOM コアから基準遅延量を受け取り、以降の write() をキューイングして遅らせる。
// delay_samples == 0 の場合はキューイングなし（単デバイス構成 / 即時送出）。
extern "C" FITOM_HWP_API void FITOM_HWP_CALL
HWPlugin_SetDelaySamples(HWHandle handle, uint32_t delay_samples) {
    if (!handle) return;
    handle->delay_samples.store(delay_samples);
}
