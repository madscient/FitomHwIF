/**
 * HWPluginImpl.cpp
 * FitomHwIF: IHWPlugin を実装し、物理 HW (RE1 / RE4 / SPFM 系) を束ねる hwif プラグイン。
 *
 * ─── アーキテクチャ ──────────────────────────────────────────────────────────
 *
 *  [DLL ロード時]  ← 構成はここで確定。FITOM とのリンク中は不変。
 *    PluginRegistry::instance() が fitom_hw_profile.json を読み込み、
 *    InterfaceInstance 群 (RE1Controller / RE4Controller / SPFM*) を生成する。
 *    各インターフェースは slot 定義を持つ。
 *
 *  [HWPlugin_Enumerate]
 *    全インターフェース・全スロットを JSON 配列で返す。
 *    結果は call_once でキャッシュ済み。
 *
 *  [HWPlugin_Open]
 *    params_json の (type, serial/port, slot) でスロットを特定し、
 *    HWDeviceOpaque (InterfaceInstance + SlotInfo への参照) を返す。
 *    エンジン本体は PluginRegistry が管理するため Open/Close の繰り返しは安全。
 *
 *  [HWPlugin_Write / HWPlugin_WriteBlock]
 *    スレッドセーフ。InterfaceInstance の mutex で USB バス排他。
 *
 * ─── プロファイル JSON (fitom_hw_profile.json) ────────────────────────────
 *
 *  {
 *    "interfaces": [
 *      {
 *        "type":   "RE1",
 *        "serial": "ABCD1234",
 *        "sample_rate": 44100,
 *        "slots": [
 *          { "slot": 0, "chip": "OPN",  "clock": 3993600, "pan": 0 },
 *          { "slot": 1, "chip": "OPNA", "clock": 7987200, "pan": 0 }
 *        ]
 *      },
 *      {
 *        "type": "SPFM_TOWER",
 *        "port": "COM4",
 *        "sample_rate": 44100,
 *        "slots": [
 *          { "slot": 0, "chip": "OPM",  "clock": 3579545, "pan": 0 },
 *          { "slot": 1, "chip": "OPNA", "clock": 7987200, "pan": 0 }
 *        ]
 *      }
 *    ]
 *  }
 *
 * ─── プロファイルパス解決 ─────────────────────────────────────────────────
 *  1. 環境変数 FITOM_HW_PROFILE で指定したパス
 *  2. fitom_hw.dll と同じディレクトリの fitom_hw_profile.json
 *  3. カレントディレクトリの fitom_hw_profile.json
 */

// Windows: boost/asio.hpp (winsock2.h) を windows.h より先にインクルード
#include "SPFMController.hpp"
#include "RE1Controller.hpp"
#include "RE4Controller.hpp"
#include "FTDIDeviceInfo.hpp"
#include "fitom/IHWPlugin.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using json = nlohmann::json;
namespace fs = std::filesystem;

// ─── DLL 自身のパス取得 ──────────────────────────────────────────────────────
// FitomEmuIF と同じパターンでプラットフォーム別に実装する

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
static std::string dll_dir() {
    char buf[MAX_PATH] = {};
    HMODULE self = nullptr;
    GetModuleHandleExA(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCSTR>(&dll_dir), &self);
    GetModuleFileNameA(self, buf, MAX_PATH);
    std::string p(buf);
    auto slash = p.find_last_of("\\/");
    return (slash != std::string::npos) ? p.substr(0, slash + 1) : "";
}
#else
#  include <dlfcn.h>
static std::string dll_dir() {
    Dl_info info{};
    if (dladdr(reinterpret_cast<void*>(&dll_dir), &info) && info.dli_fname) {
        std::string p(info.dli_fname);
        auto slash = p.find_last_of('/');
        return (slash != std::string::npos) ? p.substr(0, slash + 1) : "";
    }
    return "";
}
#endif

// ─────────────────────────────────────────────────────────────────────────────
// SlotInfo: インターフェース内の 1 スロット分の設定
// ─────────────────────────────────────────────────────────────────────────────

struct SlotInfo {
    uint8_t     slot_no  = 0;       ///< 物理スロット番号 (0–3)
    std::string chip;               ///< チップ種別文字列 (例: "OPM", "OPNA", "OPL2")
    int         clock    = 0;       ///< マスタークロック Hz
    int         panpot   = 0;       ///< 0=Stereo, 1=L, 2=R
    bool        in_use   = false;   ///< HWPlugin_Open でロック中
};

// ─────────────────────────────────────────────────────────────────────────────
// 遅延キュー用エントリ
// ─────────────────────────────────────────────────────────────────────────────

struct WriteCmd {
    uint8_t  slot_no;
    uint16_t addr;
    uint8_t  data;
    uint64_t fire_sample;
};

// ─────────────────────────────────────────────────────────────────────────────
// InterfaceInstance: 物理インターフェース 1 つ (コントローラ + スロット群)
// ─────────────────────────────────────────────────────────────────────────────

struct InterfaceInstance {
    std::string if_type;    ///< "RE1" / "RE4" / "SPFM_TOWER" / "SPFM_LIGHT"
    std::string serial;     ///< RE1/RE4 用
    std::string port;       ///< SPFM 用
    int         index = 0;  ///< 同種インターフェースの通し番号

    std::unique_ptr<hw::HWControllerBase> ctrl;
    std::mutex                            mtx;          ///< Write の排他

    std::vector<SlotInfo> slots;

    // ── 遅延送出 ─────────────────────────────────────────────────────────
    uint32_t              sample_rate = 44100;
    std::atomic<uint32_t> delay_samples{0};
    std::atomic<uint64_t> sample_pos{0};

    std::mutex            queue_mtx;
    std::deque<WriteCmd>  write_queue;
    std::thread           flush_thread;
    std::atomic<bool>     flush_running{false};

    InterfaceInstance() = default;
    InterfaceInstance(const InterfaceInstance&) = delete;

    ~InterfaceInstance() { stopFlushThread(); }

    void startFlushThread() {
        flush_running = true;
        flush_thread = std::thread([this] {
            using Clock    = std::chrono::steady_clock;
            using Microsec = std::chrono::microseconds;
            const auto t0 = Clock::now();
            const uint32_t sr = sample_rate > 0 ? sample_rate : 44100u;

            while (flush_running) {
                const auto elapsed_us =
                    std::chrono::duration_cast<Microsec>(Clock::now() - t0).count();
                sample_pos.store(
                    static_cast<uint64_t>(elapsed_us) * sr / 1'000'000ULL);
                flushQueue();
                std::this_thread::sleep_for(Microsec(100));
            }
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

    void flushQueue() {
        std::lock_guard<std::mutex> ql(queue_mtx);
        while (!write_queue.empty() &&
               write_queue.front().fire_sample <= sample_pos.load()) {
            const WriteCmd& cmd = write_queue.front();
            const uint8_t a_high   = static_cast<uint8_t>(cmd.addr >> 8);
            const uint8_t reg_addr = static_cast<uint8_t>(cmd.addr & 0xFF);
            try {
                std::lock_guard<std::mutex> dl(mtx);
                ctrl->write(cmd.slot_no, reg_addr, cmd.data, a_high);
            } catch (...) {}
            write_queue.pop_front();
        }
    }

    HWResult writeDelayed(uint8_t slot_no, uint16_t addr, uint8_t data) {
        const uint32_t delay = delay_samples.load();
        if (delay == 0) {
            const uint8_t a_high   = static_cast<uint8_t>(addr >> 8);
            const uint8_t reg_addr = static_cast<uint8_t>(addr & 0xFF);
            try {
                std::lock_guard<std::mutex> lk(mtx);
                ctrl->write(slot_no, reg_addr, data, a_high);
            } catch (...) { return HW_ERR_IO; }
        } else {
            WriteCmd cmd{slot_no, addr, data, sample_pos.load() + delay};
            std::lock_guard<std::mutex> ql(queue_mtx);
            write_queue.push_back(cmd);
        }
        return HW_OK;
    }
};

// ─────────────────────────────────────────────────────────────────────────────
// PluginRegistry: DLL ロード時に一度だけ構築、以後不変
// ─────────────────────────────────────────────────────────────────────────────

struct PluginRegistry {
    std::vector<std::unique_ptr<InterfaceInstance>> interfaces;
    bool        initialized = false;
    std::string init_error;

    static PluginRegistry& instance() {
        static PluginRegistry reg;
        return reg;
    }

    static std::optional<fs::path> find_profile() {
        if (const char* env = std::getenv("FITOM_HW_PROFILE")) {
            fs::path p(env);
            if (fs::exists(p)) return p;
        }
        {
            fs::path p = fs::path(dll_dir()) / "fitom_hw_profile.json";
            if (fs::exists(p)) return p;
        }
        {
            fs::path p = fs::current_path() / "fitom_hw_profile.json";
            if (fs::exists(p)) return p;
        }
        return std::nullopt;
    }

private:
    PluginRegistry() { load(); }

    void load() {
        auto profile_path = find_profile();
        if (!profile_path) {
            initialized = true; // プロファイルなし = 空構成
            return;
        }
        try {
            std::ifstream ifs(*profile_path);
            if (!ifs)
                throw std::runtime_error("cannot open: " + profile_path->string());

            json root = json::parse(ifs, nullptr, true, true); // コメント許可

            std::unordered_map<std::string, int> type_index_counter;
            for (auto& if_json : root.at("interfaces"))
                load_interface(if_json, type_index_counter);

            initialized = true;
        } catch (const std::exception& e) {
            init_error  = e.what();
            initialized = false;
        }
    }

    void load_interface(const json& if_json,
                        std::unordered_map<std::string, int>& type_index_counter)
    {
        std::string if_type = if_json.at("type").get<std::string>();

        auto inst = std::make_unique<InterfaceInstance>();
        inst->if_type     = if_type;
        inst->serial      = if_json.value("serial", "");
        inst->port        = if_json.value("port",   "");
        inst->sample_rate = if_json.value("sample_rate", 44100u);

        // 同種インターフェースの通し番号 (プロファイルに index 記載がある場合はそちら優先)
        if (if_json.contains("index"))
            inst->index = if_json["index"].get<int>();
        else
            inst->index = type_index_counter[if_type]++;

        // コントローラを生成してオープン
        if (if_type == "RE1") {
            auto ctrl = std::make_unique<hw::RE1Controller>();
            inst->serial.empty()
                ? ctrl->openByIndex(static_cast<unsigned>(inst->index))
                : ctrl->openBySerial(inst->serial);
            inst->ctrl = std::move(ctrl);

        } else if (if_type == "RE4") {
            auto ctrl = std::make_unique<hw::RE4Controller>();
            inst->serial.empty()
                ? ctrl->openByIndex(static_cast<unsigned>(inst->index))
                : ctrl->openBySerial(inst->serial);
            inst->ctrl = std::move(ctrl);

        } else if (if_type == "SPFM_TOWER") {
            if (inst->port.empty())
                throw std::runtime_error("SPFM_TOWER: port is required");
            inst->ctrl = std::make_unique<hw::SPFMTower>(inst->port);

        } else if (if_type == "SPFM_LIGHT") {
            if (inst->port.empty())
                throw std::runtime_error("SPFM_LIGHT: port is required");
            inst->ctrl = std::make_unique<hw::SPFMLight>(inst->port);

        } else {
            throw std::runtime_error("unknown interface type: " + if_type);
        }

        // スロット定義を読み込む
        for (auto& slot_json : if_json.at("slots")) {
            SlotInfo s;
            s.slot_no = static_cast<uint8_t>(slot_json.at("slot").get<int>());
            s.chip    = slot_json.at("chip").get<std::string>();
            s.clock   = slot_json.value("clock", 0);
            s.panpot  = slot_json.value("pan",   0);
            inst->slots.push_back(std::move(s));
        }

        inst->startFlushThread();
        interfaces.push_back(std::move(inst));
    }
};

// ─────────────────────────────────────────────────────────────────────────────
// HWDeviceOpaque
// ─────────────────────────────────────────────────────────────────────────────

struct HWDeviceOpaque {
    InterfaceInstance* iface    = nullptr;
    SlotInfo*          slot     = nullptr;
    int                pan_override = -1; ///< -1 = プロファイル値を使う
};

static int effective_panpot(const HWDeviceOpaque* dev) {
    return (dev->pan_override >= 0) ? dev->pan_override : dev->slot->panpot;
}

// ─────────────────────────────────────────────────────────────────────────────
// Enumerate キャッシュ
// ─────────────────────────────────────────────────────────────────────────────

static std::once_flag g_enum_once;
static std::string    g_enum_cache;

static void build_enumerate_json() {
    json arr = json::array();
    auto& reg = PluginRegistry::instance();
    if (!reg.initialized) {
        g_enum_cache = arr.dump();
        return;
    }
    for (auto& iface : reg.interfaces) {
        for (auto& slot : iface->slots) {
            json e;
            e["type"]  = iface->if_type;
            e["index"] = iface->index;
            // RE1/RE4 はシリアル番号、SPFM 系はポートで識別
            if (!iface->serial.empty()) e["serial"] = iface->serial;
            if (!iface->port.empty())   e["port"]   = iface->port;
            e["slot"]  = slot.slot_no;
            e["chip"]  = slot.chip;
            e["clock"] = slot.clock;
            e["pan"]   = slot.panpot;
            arr.push_back(std::move(e));
        }
    }
    g_enum_cache = arr.dump();
}

// ─────────────────────────────────────────────────────────────────────────────
// IHWPlugin エクスポート
// ─────────────────────────────────────────────────────────────────────────────

extern "C" {

FITOM_HWP_API const char* FITOM_HWP_CALL HWPlugin_GetName() {
    return "FitomHwIF";
}

// ── デバイス列挙 ─────────────────────────────────────────────────────────────

FITOM_HWP_API const char* FITOM_HWP_CALL HWPlugin_Enumerate() {
    std::call_once(g_enum_once, build_enumerate_json);
    char* buf = new char[g_enum_cache.size() + 1];
    std::memcpy(buf, g_enum_cache.c_str(), g_enum_cache.size() + 1);
    return buf;
}

FITOM_HWP_API void FITOM_HWP_CALL HWPlugin_FreeString(const char* str) {
    delete[] str;
}

// ── デバイスオープン ─────────────────────────────────────────────────────────
//
// params_json フォーマット:
//   {
//     "type":   "RE1",          // 必須
//     "serial": "ABCD1234",     // RE1/RE4: シリアル番号 (省略時 index で識別)
//     "port":   "COM4",         // SPFM 系: ポート名 (必須)
//     "index":  0,              // 同種インターフェースの通し番号 (省略時 0)
//     "slot":   0,              // スロット番号 (必須)
//     "pan":    0               // パノラマ上書き (省略時はプロファイル値)
//   }

FITOM_HWP_API HWResult FITOM_HWP_CALL HWPlugin_Open(
    const char* params_json, HWHandle* out_handle)
{
    if (!params_json || !out_handle) return HW_ERR_INVALID_ARG;
    *out_handle = nullptr;

    auto& reg = PluginRegistry::instance();
    if (!reg.initialized) return HW_ERR_OPEN_FAILED;

    json p;
    try { p = json::parse(params_json); }
    catch (...) { return HW_ERR_INVALID_ARG; }

    if (!p.contains("type") || !p["type"].is_string()) return HW_ERR_INVALID_ARG;
    if (!p.contains("slot"))                            return HW_ERR_INVALID_ARG;

    const std::string want_type   = p["type"].get<std::string>();
    const std::string want_serial = p.value("serial", "");
    const std::string want_port   = p.value("port",   "");
    const int         want_index  = p.value("index",  0);
    const uint8_t     want_slot   = static_cast<uint8_t>(p["slot"].get<int>());
    const int         pan_override = p.contains("pan") ? p["pan"].get<int>() : -1;

    for (auto& iface : reg.interfaces) {
        if (iface->if_type != want_type) continue;

        // serial / port / index でインターフェースを照合
        bool match = false;
        if (!want_serial.empty())
            match = (iface->serial == want_serial);
        else if (!want_port.empty())
            match = (iface->port == want_port);
        else
            match = (iface->index == want_index);

        if (!match) continue;

        // スロット番号で照合
        for (auto& slot : iface->slots) {
            if (slot.slot_no != want_slot) continue;
            if (slot.in_use) return HW_ERR_OPEN_FAILED;

            slot.in_use = true;
            auto* dev = new HWDeviceOpaque();
            dev->iface        = iface.get();
            dev->slot         = &slot;
            dev->pan_override = pan_override;
            *out_handle = dev;
            return HW_OK;
        }
        return HW_ERR_NOT_FOUND; // インターフェースはあるがスロットなし
    }
    return HW_ERR_NOT_FOUND;
}

FITOM_HWP_API void FITOM_HWP_CALL HWPlugin_Close(HWHandle handle) {
    if (!handle) return;
    handle->slot->in_use = false;
    delete handle;
}

// ── I/O ──────────────────────────────────────────────────────────────────────

FITOM_HWP_API HWResult FITOM_HWP_CALL HWPlugin_Write(
    HWHandle handle, uint16_t addr, uint8_t data)
{
    if (!handle) return HW_ERR_INVALID_ARG;
    return handle->iface->writeDelayed(handle->slot->slot_no, addr, data);
}

FITOM_HWP_API HWResult FITOM_HWP_CALL HWPlugin_WriteBlock(
    HWHandle handle, uint8_t startAddr, const uint8_t* data, size_t len)
{
    if (!handle || !data) return HW_ERR_INVALID_ARG;
    for (size_t i = 0; i < len; ++i) {
        const uint16_t addr = static_cast<uint16_t>((startAddr + i) & 0xFF);
        HWResult r = handle->iface->writeDelayed(handle->slot->slot_no, addr, data[i]);
        if (r != HW_OK) return r;
    }
    return HW_OK;
}

FITOM_HWP_API HWResult FITOM_HWP_CALL HWPlugin_Reset(
    HWHandle handle, unsigned int pulse_us)
{
    if (!handle) return HW_ERR_INVALID_ARG;
    try {
        handle->iface->ctrl->reset(pulse_us);
    } catch (...) { return HW_ERR_IO; }
    return HW_OK;
}

// ── メタ情報 ─────────────────────────────────────────────────────────────────

FITOM_HWP_API int FITOM_HWP_CALL HWPlugin_GetClock(HWHandle handle) {
    return handle ? handle->slot->clock : 0;
}

FITOM_HWP_API int FITOM_HWP_CALL HWPlugin_GetPanpot(HWHandle handle) {
    return handle ? effective_panpot(handle) : 0;
}

FITOM_HWP_API bool FITOM_HWP_CALL HWPlugin_IsOpen(HWHandle handle) {
    return handle && handle->iface->ctrl && handle->iface->ctrl->isOpen();
}

// ── レイテンシ同期 ────────────────────────────────────────────────────────────

FITOM_HWP_API uint32_t FITOM_HWP_CALL HWPlugin_GetLatencySamples(HWHandle handle) {
    (void)handle;
    return 0; // 物理チップは即時デバイス
}

FITOM_HWP_API void FITOM_HWP_CALL HWPlugin_SetDelaySamples(
    HWHandle handle, uint32_t delay_samples)
{
    if (!handle) return;
    handle->iface->delay_samples.store(delay_samples);
}

} // extern "C"
