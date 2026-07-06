/**
 * HWPluginImpl.cpp
 * FitomHwIF: IHWPlugin を実装し、物理 HW (RE1 / RE4 / SPFM 系) を束ねる hwif プラグイン。
 *
 * ─── アーキテクチャ ──────────────────────────────────────────────────────────
 *
 *  [DLL ロード時]
 *    PluginRegistry の static インスタンスが作成されるが初期化は行わない。
 *    プロファイル未設定状態では Write/Reset/Open 等の操作系関数はすべて失敗を返す。
 *    GetName / Enumerate / FreeString / IsOpen / GetClock 等の照会系は安全に動作する。
 *
 *  [HWPlugin_Open が初めて呼ばれたとき]
 *    PluginRegistry::ensureInitialized() がプロファイルを読み込み、
 *    InterfaceInstance 群を生成してコントローラをオープンする。
 *    以後の Open 呼び出しでは再初期化しない。
 *
 *  [HWPlugin_Enumerate]
 *    初期化済みなら全インターフェース情報を JSON 配列で返す（仕様書フォーマット準拠）。
 *    未初期化なら空配列 [] を返す。
 *
 *  [HWPlugin_Open]
 *    params_json の (type, serial/port, index, slot) でスロットを特定し、
 *    HWDeviceOpaque を返す。sample_rate フィールドでコントローラの遅延計算レートを設定。
 *
 *  [HWPlugin_Write / HWPlugin_WriteBlock]
 *    スレッドセーフ。InterfaceInstance の mutex で USB バス排他。
 *    SetDelaySamples で delay > 0 の場合はキューイングして遅延送出する。
 *
 * ─── プロファイル JSON (fitom_hw_profile.json) ────────────────────────────
 *
 *  {
 *    "interfaces": [
 *      {
 *        "type":   "RE1",
 *        "serial": "ABCD1234",
 *        "slots": [
 *          { "slot": 0, "chip": "OPN",  "clock": 3993600, "pan": 0 },
 *          { "slot": 1, "chip": "OPNA", "clock": 7987200, "pan": 0 }
 *        ]
 *      },
 *      {
 *        "type": "SPFM_TOWER",
 *        "port": "COM4",
 *        "slots": [
 *          { "slot": 0, "chip": "OPM",  "clock": 3579545, "pan": 0 }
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
#include <unordered_map>
#include <vector>

using json = nlohmann::json;
namespace fs = std::filesystem;

// ─── DLL 自身のパス取得 ──────────────────────────────────────────────────────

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
    uint8_t     slot_no = 0;    ///< 物理スロット番号 (0–3)
    std::string chip;           ///< チップ種別文字列 ("OPM", "OPNA", "OPL2" 等)
    int         clock   = 0;    ///< マスタークロック Hz
    int         panpot  = 0;    ///< 0=Stereo, 1=L, 2=R
    bool        in_use  = false;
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
    std::string if_type;     ///< "RE1" / "RE4" / "SPFM_TOWER" / "SPFM_LIGHT"
    std::string serial;      ///< RE1/RE4 用
    std::string port;        ///< SPFM 用
    int         index = 0;   ///< 同種インターフェースの通し番号

    std::unique_ptr<hw::HWControllerBase> ctrl;
    std::mutex                            mtx; ///< write 排他

    std::vector<SlotInfo> slots;

    // ── 遅延送出 ─────────────────────────────────────────────────────────
    // sample_rate は HWPlugin_Open の params_json から設定される。
    // Open ごとに異なる sample_rate で開けるよう、最後に設定された値を使う。
    uint32_t              sample_rate{44100};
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

            while (flush_running) {
                const uint32_t sr = sample_rate > 0 ? sample_rate : 44100u;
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
// PluginRegistry: オンデマンド初期化、以後不変
//
// DLL ロード時はコンストラクタで初期化しない。
// HWPlugin_Open が初めて呼ばれた時点で ensureInitialized() を通じて
// プロファイルを読み込み InterfaceInstance 群を生成する。
// ─────────────────────────────────────────────────────────────────────────────

struct PluginRegistry {
    enum class State { Uninitialized, Initialized, Failed };

    std::vector<std::unique_ptr<InterfaceInstance>> interfaces;
    std::atomic<State> state{State::Uninitialized};
    std::mutex         init_mtx;   ///< 初回初期化の排他
    std::string        init_error;

    static PluginRegistry& instance() {
        static PluginRegistry reg; // コンストラクタで初期化しない
        return reg;
    }

    // 初期化済みかどうか (照会系関数から使用)
    bool isInitialized() const noexcept {
        return state.load() == State::Initialized;
    }

    // 操作系関数から呼ぶ。未初期化なら今すぐプロファイルを読み込む。
    // 戻り値: true = 初期化成功 (または既に初期化済み)
    bool ensureInitialized() {
        State s = state.load();
        if (s == State::Initialized) return true;
        if (s == State::Failed)      return false;

        std::lock_guard<std::mutex> lk(init_mtx);
        // ダブルチェック
        s = state.load();
        if (s == State::Initialized) return true;
        if (s == State::Failed)      return false;

        load();
        return state.load() == State::Initialized;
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
    PluginRegistry() = default; // DLL ロード時は何もしない

    void load() {
        auto profile_path = find_profile();
        if (!profile_path) {
            // プロファイルなし = 空構成で使用不可
            init_error = "fitom_hw_profile.json が見つかりません";
            state.store(State::Failed);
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

            state.store(State::Initialized);
        } catch (const std::exception& e) {
            init_error = e.what();
            state.store(State::Failed);
        }
    }

    void load_interface(const json& if_json,
                        std::unordered_map<std::string, int>& type_index_counter)
    {
        std::string if_type = if_json.at("type").get<std::string>();

        auto inst = std::make_unique<InterfaceInstance>();
        inst->if_type = if_type;
        inst->serial  = if_json.value("serial", "");
        inst->port    = if_json.value("port",   "");

        // 同種インターフェースの通し番号 (省略時は出現順で自動採番)
        inst->index = if_json.contains("index")
            ? if_json["index"].get<int>()
            : type_index_counter[if_type]++;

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
    InterfaceInstance* iface        = nullptr;
    SlotInfo*          slot         = nullptr;
    int                pan_override = -1; ///< -1 = プロファイル値を使う
};

static int effective_panpot(const HWDeviceOpaque* dev) {
    return (dev->pan_override >= 0) ? dev->pan_override : dev->slot->panpot;
}

// ─────────────────────────────────────────────────────────────────────────────
// IHWPlugin エクスポート
// ─────────────────────────────────────────────────────────────────────────────

extern "C" {

// ── プラグイン情報 ────────────────────────────────────────────────────────────
// 常に成功 (未初期化でも安全)

FITOM_HWP_API const char* FITOM_HWP_CALL HWPlugin_GetName() {
    return "FitomHwIF";
}

// ── デバイス列挙 ─────────────────────────────────────────────────────────────
// 初期化済みならインターフェース一覧を返す。
// 未初期化・初期化失敗の場合は空配列 [] を返す。
// 仕様書フォーマット準拠: インターフェース単位の列挙（スロット詳細は含めない）。
//
// 返却例:
//   [
//     { "type": "RE1",        "serial": "ABCD1234", "index": 0 },
//     { "type": "SPFM_TOWER", "port":   "COM4",     "index": 0 }
//   ]

FITOM_HWP_API const char* FITOM_HWP_CALL HWPlugin_Enumerate() {
    json arr = json::array();
    auto& reg = PluginRegistry::instance();

    if (reg.isInitialized()) {
        for (auto& iface : reg.interfaces) {
            json e;
            e["type"]  = iface->if_type;
            e["index"] = iface->index;
            if (!iface->serial.empty()) e["serial"] = iface->serial;
            if (!iface->port.empty())   e["port"]   = iface->port;
            arr.push_back(std::move(e));
        }
    }

    std::string s = arr.dump();
    char* buf = new char[s.size() + 1];
    std::memcpy(buf, s.c_str(), s.size() + 1);
    return buf;
}

FITOM_HWP_API void FITOM_HWP_CALL HWPlugin_FreeString(const char* str) {
    delete[] str;
}

// ── デバイスオープン ─────────────────────────────────────────────────────────
// プロファイルが未設定の場合、この時点で初めてプロファイルの読み込みを試みる。
// プロファイルが見つからない・読み込み失敗の場合は HW_ERR_OPEN_FAILED を返す。
//
// params_json フォーマット:
//   {
//     "type":        "RE1",        // 必須
//     "serial":      "ABCD1234",   // RE1/RE4: シリアル番号 (省略時 index で識別)
//     "port":        "COM4",       // SPFM 系: ポート名 (省略時 index で識別)
//     "index":       0,            // 同種インターフェースの通し番号 (省略時 0)
//     "slot":        0,            // 必須: スロット番号
//     "clock":       3579545,      // チップクロック Hz (省略時 0 = プロファイル値)
//     "pan":         0,            // パノラマ上書き (省略時プロファイル値)
//     "sample_rate": 44100         // 遅延キュー用サンプルレート (省略時 44100)
//   }

FITOM_HWP_API HWResult FITOM_HWP_CALL HWPlugin_Open(
    const char* params_json, HWHandle* out_handle)
{
    if (!params_json || !out_handle) return HW_ERR_INVALID_ARG;
    *out_handle = nullptr;

    // プロファイル未設定ならここで初期化を試みる
    if (!PluginRegistry::instance().ensureInitialized())
        return HW_ERR_OPEN_FAILED;

    json p;
    try { p = json::parse(params_json); }
    catch (...) { return HW_ERR_INVALID_ARG; }

    if (!p.contains("type") || !p["type"].is_string()) return HW_ERR_INVALID_ARG;
    if (!p.contains("slot"))                            return HW_ERR_INVALID_ARG;

    const std::string want_type    = p["type"].get<std::string>();
    const std::string want_serial  = p.value("serial",      "");
    const std::string want_port    = p.value("port",        "");
    const int         want_index   = p.value("index",        0);
    const uint8_t     want_slot    = static_cast<uint8_t>(p["slot"].get<int>());
    const int         pan_override = p.contains("pan") ? p["pan"].get<int>() : -1;
    const uint32_t    sample_rate  = p.value("sample_rate", 44100u);

    auto& reg = PluginRegistry::instance();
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

            // params_json の sample_rate をコントローラに設定
            iface->sample_rate = sample_rate;

            auto* dev = new HWDeviceOpaque();
            dev->iface        = iface.get();
            dev->slot         = &slot;
            dev->pan_override = pan_override;
            *out_handle = dev;
            return HW_OK;
        }
        return HW_ERR_NOT_FOUND; // インターフェースはあるがスロット番号不一致
    }
    return HW_ERR_NOT_FOUND;
}

FITOM_HWP_API void FITOM_HWP_CALL HWPlugin_Close(HWHandle handle) {
    if (!handle) return;
    handle->slot->in_use = false;
    delete handle;
}

// ── I/O ──────────────────────────────────────────────────────────────────────
// 未初期化の場合 handle == nullptr になるため、nullptr チェックで自然に弾かれる。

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
    try { handle->iface->ctrl->reset(pulse_us); }
    catch (...) { return HW_ERR_IO; }
    return HW_OK;
}

// ── メタ情報 ─────────────────────────────────────────────────────────────────
// nullptr ハンドルに対してはデフォルト値を返す (クラッシュしない)。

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

// 物理チップは即時デバイスなのでレイテンシは 0
FITOM_HWP_API uint32_t FITOM_HWP_CALL HWPlugin_GetLatencySamples(HWHandle handle) {
    (void)handle;
    return 0;
}

// FITOM コアから基準遅延量を受け取る。
// 0 より大きければ以降の Write はキューに積んで遅延送出する。
FITOM_HWP_API void FITOM_HWP_CALL HWPlugin_SetDelaySamples(
    HWHandle handle, uint32_t delay_samples)
{
    if (!handle) return;
    handle->iface->delay_samples.store(delay_samples);
}

} // extern "C"
