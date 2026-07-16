/**
 * HWPluginImpl.cpp
 * FitomHwIF: IHWPlugin を実装し、物理 HW (RE1 / RE4 / SPFM 系) を束ねる hwif プラグイン。
 *
 * ─── アーキテクチャ ──────────────────────────────────────────────────────────
 *
 *  [DLL ロード時]
 *    PluginRegistry の static インスタンスが作成されるが初期化は行わない。
 *    プロファイル未設定状態では Write/Reset/Open 等の操作系関数はすべて失敗を返す。
 *
 *  [HWPlugin_Open が初めて呼ばれたとき (ensureInitialized)]
 *    fitom_hw_profile.json を読み込み、InterfaceInstance 群を生成・オープンする。
 *    その後、スロット定義と PCM カタログを照合し、必要な ADPCM データを転送する。
 *
 * ─── PCM カタログとの連携 ───────────────────────────────────────────────────
 *
 *  FITOM_X 本体から HWPlugin_Open に渡される params_json に
 *  "profile" フィールドとしてプラグイン固有設定ファイルのパスが渡される。
 *
 *  プラグイン固有設定ファイル (fitom_hw_profile.json) には
 *  "pcm_catalog" キーで PCM カタログファイルへのパスを記述する:
 *
 *    { "pcm_catalog": "samples/pcm_image_catalog.json" }
 *
 *  PCM カタログ (pcm_image_catalog.schema.json 準拠) の種別キー:
 *    "ADPCM-B"      ... OPNA (YM2608) / Y8950 用
 *    "OPNB_ADPCM-B" ... OPNB/OPNBB (YM2610/YM2610B) の ADPCM-B 専用
 *                       (OPNA とはバウンダリが異なるため別イメージ必須)
 *    "ADPCM-A"      ... OPNB/OPNBB の ADPCM-A 用
 *
 *  チップ種別 (slot.chip) → カタログキー → adpcm.type のマッピング:
 *    OPNA          → "ADPCM-B"       → OPNA  (チップ直接書き込み)
 *    Y8950         → "ADPCM-B"       → Y8950 (チップ直接書き込み)
 *    OPNB/OPNBB (ADPCM-B 側スロット) → "OPNB_ADPCM-B" → OPNB_B (SPFM コンテナ経由)
 *    OPNB/OPNBB (ADPCM-A 側スロット) → "ADPCM-A"      → OPNB_A (SPFM コンテナ経由)
 *
 *  スロット定義に "adpcm_type" フィールドを追加することで、
 *  カタログキーと adpcm.type を明示的に指定できる (省略時はチップ名から自動推定)。
 *
 * ─── プロファイル JSON (fitom_hw_profile.json) ────────────────────────────
 *
 *  {
 *    "pcm_catalog": "samples/pcm_image_catalog.json",
 *    "interfaces": [
 *      {
 *        "type": "RE1", "description": "RE1MB00GS",
 *        "slots": [
 *          { "slot": 0, "chip": "OPNA", "clock": 7987200, "pan": 0 }
 *          // adpcm_type 省略時 → chip="OPNA" から自動推定
 *          // → catalog["ADPCM-B"] を OPNA 方式でロード
 *        ]
 *      },
 *      {
 *        "type": "SPFM_TOWER", "port": "COM4",
 *        "slots": [
 *          { "slot": 0, "chip": "OPNB", "clock": 8000000, "pan": 0,
 *            "adpcm_type": "OPNB_A" },  // 明示: カタログの "ADPCM-A" を ADPCM-A 方式でロード
 *          { "slot": 1, "chip": "OPNB", "clock": 8000000, "pan": 0,
 *            "adpcm_type": "OPNB_B" }   // 明示: カタログの "OPNB_ADPCM-B" を ADPCM-B 方式でロード
 *        ]
 *      }
 *    ]
 *  }
 *
 * ─── プロファイルパス解決 ─────────────────────────────────────────────────
 *  1. HWPlugin_Open の params_json["profile"] で指定したパス
 *  2. 環境変数 FITOM_HW_PROFILE
 *  3. fitom_hw.dll と同じディレクトリの fitom_hw_profile.json
 *  4. カレントディレクトリの fitom_hw_profile.json
 */

// Windows: boost/asio.hpp (winsock2.h) を windows.h より先にインクルード
#include "SPFMController.hpp"
#include "RE1Controller.hpp"
#include "RE4Controller.hpp"
#include "FTDIDeviceInfo.hpp"
#include "AdpcmLoader.hpp"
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
// PCM カタログ
//   "images": { "ADPCM-B": "path", "OPNB_ADPCM-B": "path", "ADPCM-A": "path", ... }
// ─────────────────────────────────────────────────────────────────────────────

struct PcmCatalog {
    std::unordered_map<std::string, fs::path> images; ///< カタログキー → ファイルパス

    static PcmCatalog load(const fs::path& catalog_path) {
        std::ifstream ifs(catalog_path);
        if (!ifs) throw hw::HWError("PCM catalog not found: " + catalog_path.string());

        json root = json::parse(ifs, nullptr, true, true);
        PcmCatalog cat;
        for (auto& [key, val] : root.at("images").items()) {
            fs::path p = fs::path(val.get<std::string>());
            // 相対パスはカタログファイルと同じディレクトリを基準にする
            cat.images[key] = p.is_absolute() ? p : catalog_path.parent_path() / p;
        }
        return cat;
    }

    bool has(const std::string& key) const {
        return images.count(key) > 0;
    }

    const fs::path& get(const std::string& key) const {
        return images.at(key);
    }
};

// ─────────────────────────────────────────────────────────────────────────────
// チップ種別 → (カタログキー, adpcm_type) マッピング
//
// adpcm_type はスロット定義で明示しない場合にチップ名から自動推定する。
// OPNB/OPNBB は ADPCM-A と ADPCM-B を持つが、どちらをロードするかは
// "adpcm_type" フィールドで明示する必要がある (自動推定では ADPCM-A を選択)。
// ─────────────────────────────────────────────────────────────────────────────

struct ChipAdpcmMapping {
    std::string catalog_key; ///< PcmCatalog の images キー
    std::string adpcm_type;  ///< AdpcmLoader の type 文字列
};

// chip 名から推定マッピングを返す。対応なしの場合は nullopt。
static std::optional<ChipAdpcmMapping> chip_to_adpcm_mapping(
    const std::string& chip, const std::string& adpcm_type_hint)
{
    // adpcm_type が明示されている場合はそちらを優先
    if (!adpcm_type_hint.empty()) {
        if (adpcm_type_hint == "OPNA")   return ChipAdpcmMapping{"ADPCM-B",      "OPNA"};
        if (adpcm_type_hint == "Y8950")  return ChipAdpcmMapping{"ADPCM-B",      "Y8950"};
        if (adpcm_type_hint == "OPNB_A") return ChipAdpcmMapping{"ADPCM-A",      "OPNB_A"};
        if (adpcm_type_hint == "OPNB_B") return ChipAdpcmMapping{"OPNB_ADPCM-B", "OPNB_B"};
        return std::nullopt; // 不明な adpcm_type
    }

    // チップ名から自動推定
    if (chip == "OPNA")              return ChipAdpcmMapping{"ADPCM-B",      "OPNA"};
    if (chip == "Y8950")             return ChipAdpcmMapping{"ADPCM-B",      "Y8950"};
    if (chip == "OPNB" ||
        chip == "OPNBB")             return ChipAdpcmMapping{"ADPCM-A",      "OPNB_A"};

    return std::nullopt; // ADPCM を持たないチップ
}

// ─────────────────────────────────────────────────────────────────────────────
// SlotInfo
// ─────────────────────────────────────────────────────────────────────────────

struct SlotInfo {
    uint8_t     slot_no   = 0;
    std::string chip;
    std::string adpcm_type_hint; ///< プロファイルの "adpcm_type" フィールド (省略可)
    int         clock     = 0;
    int         panpot    = 0;
    bool        in_use    = false;

    std::vector<hw::AdpcmVoice> adpcm_voices; ///< ADPCM ボイステーブル
};

// ─────────────────────────────────────────────────────────────────────────────
// 遅延キュー
// ─────────────────────────────────────────────────────────────────────────────

struct WriteCmd {
    uint8_t  slot_no;
    uint16_t addr;
    uint8_t  data;
    uint64_t fire_sample;
};

// ─────────────────────────────────────────────────────────────────────────────
// InterfaceInstance
// ─────────────────────────────────────────────────────────────────────────────

struct InterfaceInstance {
    std::string if_type;
    std::string description;
    std::string serial;
    std::string port;
    int         index = 0;

    std::unique_ptr<hw::HWControllerBase> ctrl;
    std::mutex                            mtx;

    std::vector<SlotInfo> slots;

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
                sample_pos.store(static_cast<uint64_t>(elapsed_us) * sr / 1'000'000ULL);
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
            try {
                std::lock_guard<std::mutex> dl(mtx);
                ctrl->write(cmd.slot_no,
                            static_cast<uint8_t>(cmd.addr & 0xFF),
                            cmd.data,
                            static_cast<uint8_t>(cmd.addr >> 8));
            } catch (...) {}
            write_queue.pop_front();
        }
    }

    HWResult writeDelayed(uint8_t slot_no, uint16_t addr, uint8_t data) {
        if (delay_samples.load() == 0) {
            try {
                std::lock_guard<std::mutex> lk(mtx);
                ctrl->write(slot_no,
                            static_cast<uint8_t>(addr & 0xFF),
                            data,
                            static_cast<uint8_t>(addr >> 8));
            } catch (...) { return HW_ERR_IO; }
        } else {
            WriteCmd cmd{slot_no, addr, data, sample_pos.load() + delay_samples.load()};
            std::lock_guard<std::mutex> ql(queue_mtx);
            write_queue.push_back(cmd);
        }
        return HW_OK;
    }
};

// ─────────────────────────────────────────────────────────────────────────────
// ADPCM ロードヘルパ
// ─────────────────────────────────────────────────────────────────────────────

static std::vector<uint8_t> read_binary_file(const fs::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) throw hw::HWError("file not found: " + path.string());
    return {std::istreambuf_iterator<char>(ifs), {}};
}

// スロットのチップ種別と PCM カタログを照合し、対応するイメージをロードする。
// カタログに該当キーがなければ何もしない (エラーにしない)。
static void load_adpcm_for_slot(InterfaceInstance& iface, SlotInfo& slot,
                                 const PcmCatalog& catalog)
{
    auto mapping = chip_to_adpcm_mapping(slot.chip, slot.adpcm_type_hint);
    if (!mapping) return;                        // ADPCM 不要なチップ
    if (!catalog.has(mapping->catalog_key)) return; // カタログに該当エントリなし

    const fs::path& file_path = catalog.get(mapping->catalog_key);
    slot.adpcm_voices.resize(128);

    auto data = read_binary_file(file_path);
    const std::string& t = mapping->adpcm_type;

    if (t == "OPNA") {
        hw::loadAdpcmDelta(*iface.ctrl, slot.slot_no,
                           hw::ChipAdpcmRegmap::opna(),
                           slot.adpcm_voices, 0, data.data(), data.size());
    } else if (t == "Y8950") {
        hw::loadAdpcmDelta(*iface.ctrl, slot.slot_no,
                           hw::ChipAdpcmRegmap::y8950(),
                           slot.adpcm_voices, 0, data.data(), data.size());
    } else if (t == "OPNB_A") {
        hw::loadAdpcmOpnbA(*iface.ctrl, slot.slot_no,
                           slot.adpcm_voices, 0, data.data(), data.size());
    } else if (t == "OPNB_B") {
        hw::loadAdpcmOpnbB(*iface.ctrl, slot.slot_no,
                           slot.adpcm_voices, 0, data.data(), data.size());
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// PluginRegistry
// ─────────────────────────────────────────────────────────────────────────────

struct PluginRegistry {
    enum class State { Uninitialized, Initialized, Failed };

    std::vector<std::unique_ptr<InterfaceInstance>> interfaces;
    std::atomic<State> state{State::Uninitialized};
    std::mutex         init_mtx;
    std::string        init_error;

    // HWPlugin_Open の params_json["profile"] から渡されたパス (初回のみ使用)
    std::string profile_path_from_params;

    static PluginRegistry& instance() {
        static PluginRegistry reg;
        return reg;
    }

    bool isInitialized() const noexcept {
        return state.load() == State::Initialized;
    }

    bool ensureInitialized() {
        State s = state.load();
        if (s == State::Initialized) return true;
        if (s == State::Failed)      return false;

        std::lock_guard<std::mutex> lk(init_mtx);
        s = state.load();
        if (s == State::Initialized) return true;
        if (s == State::Failed)      return false;

        load();
        return state.load() == State::Initialized;
    }

    static std::optional<fs::path> find_profile(const std::string& hint) {
        // 1. params_json["profile"] からのヒント
        if (!hint.empty()) {
            fs::path p(hint);
            if (fs::exists(p)) return p;
        }
        // 2. 環境変数
        if (const char* env = std::getenv("FITOM_HW_PROFILE")) {
            fs::path p(env);
            if (fs::exists(p)) return p;
        }
        // 3. DLL と同じディレクトリ
        {
            fs::path p = fs::path(dll_dir()) / "fitom_hw_profile.json";
            if (fs::exists(p)) return p;
        }
        // 4. カレントディレクトリ
        {
            fs::path p = fs::current_path() / "fitom_hw_profile.json";
            if (fs::exists(p)) return p;
        }
        return std::nullopt;
    }

private:
    PluginRegistry() = default;

    void load() {
        auto profile_path = find_profile(profile_path_from_params);
        if (!profile_path) {
            init_error = "fitom_hw_profile.json が見つかりません";
            state.store(State::Failed);
            return;
        }
        try {
            const fs::path profile_dir = profile_path->parent_path();

            std::ifstream ifs(*profile_path);
            if (!ifs)
                throw std::runtime_error("cannot open: " + profile_path->string());

            json root = json::parse(ifs, nullptr, true, true);

            // ── PCM カタログの読み込み ───────────────────────────────────────
            // "pcm_catalog" キーにカタログファイルパスを指定する
            std::optional<PcmCatalog> catalog;
            if (root.contains("pcm_catalog")) {
                fs::path cat_path = fs::path(root["pcm_catalog"].get<std::string>());
                if (cat_path.is_relative()) cat_path = profile_dir / cat_path;
                catalog = PcmCatalog::load(cat_path);
            }

            // ── インターフェースの構築 ───────────────────────────────────────
            std::unordered_map<std::string, int> type_index_counter;
            for (auto& if_json : root.at("interfaces"))
                load_interface(if_json, type_index_counter, catalog);

            state.store(State::Initialized);
        } catch (const std::exception& e) {
            init_error = e.what();
            state.store(State::Failed);
        }
    }

    void load_interface(const json& if_json,
                        std::unordered_map<std::string, int>& type_index_counter,
                        const std::optional<PcmCatalog>& catalog)
    {
        std::string if_type = if_json.at("type").get<std::string>();

        auto inst = std::make_unique<InterfaceInstance>();
        inst->if_type     = if_type;
        inst->description = if_json.value("description", "");
        inst->serial      = if_json.value("serial",      "");
        inst->port        = if_json.value("port",        "");
        inst->index       = if_json.contains("index")
            ? if_json["index"].get<int>()
            : type_index_counter[if_type]++;

        // ── コントローラ生成・オープン (識別優先順: description > serial > index) ──
        if (if_type == "RE1") {
            auto ctrl = std::make_unique<hw::RE1Controller>();
            if (!inst->description.empty())
                ctrl->openByDescription(inst->description);
            else if (!inst->serial.empty())
                ctrl->openBySerial(inst->serial);
            else
                ctrl->openByIndex(static_cast<unsigned>(inst->index));
            inst->ctrl = std::move(ctrl);

        } else if (if_type == "RE4") {
            auto ctrl = std::make_unique<hw::RE4Controller>();
            if (!inst->description.empty())
                ctrl->openByDescription(inst->description);
            else if (!inst->serial.empty())
                ctrl->openBySerial(inst->serial);
            else
                ctrl->openByIndex(static_cast<unsigned>(inst->index));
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

        // ── スロット定義の読み込み ───────────────────────────────────────────
        for (auto& slot_json : if_json.at("slots")) {
            SlotInfo s;
            s.slot_no        = static_cast<uint8_t>(slot_json.at("slot").get<int>());
            s.chip           = slot_json.at("chip").get<std::string>();
            s.adpcm_type_hint = slot_json.value("adpcm_type", "");
            s.clock          = slot_json.value("clock", 0);
            s.panpot         = slot_json.value("pan",   0);
            inst->slots.push_back(std::move(s));
        }

        // ── PCM カタログと照合して ADPCM をロード ───────────────────────────
        if (catalog) {
            for (auto& slot : inst->slots) {
                try {
                    load_adpcm_for_slot(*inst, slot, *catalog);
                } catch (const std::exception&) {
                    // ロード失敗は警告扱い。インターフェース自体は使用可能。
                    // TODO: ロギング機構があればここで出力する
                }
            }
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
    int                pan_override = -1;
};

static int effective_panpot(const HWDeviceOpaque* dev) {
    return (dev->pan_override >= 0) ? dev->pan_override : dev->slot->panpot;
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
    json arr = json::array();
    auto& reg = PluginRegistry::instance();

    if (reg.isInitialized()) {
        for (auto& iface : reg.interfaces) {
            json e;
            e["type"]  = iface->if_type;
            e["index"] = iface->index;
            if (!iface->description.empty()) e["description"] = iface->description;
            else if (!iface->serial.empty()) e["serial"]      = iface->serial;
            if (!iface->port.empty())        e["port"]        = iface->port;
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
// params_json フォーマット:
//   {
//     "type":        "RE1",
//     "description": "RE1MB00GS",  // 識別子 (優先順: description > serial > index)
//     "serial":      "ABCD1234",
//     "port":        "COM4",
//     "index":       0,
//     "slot":        0,            // 必須
//     "clock":       7987200,
//     "pan":         0,
//     "sample_rate": 44100,
//     "profile":     "/path/to/fitom_hw_profile.json"  // 初回のみ参照
//   }

FITOM_HWP_API HWResult FITOM_HWP_CALL HWPlugin_Open(
    const char* params_json, HWHandle* out_handle)
{
    if (!params_json || !out_handle) return HW_ERR_INVALID_ARG;
    *out_handle = nullptr;

    json p;
    try { p = json::parse(params_json); }
    catch (...) { return HW_ERR_INVALID_ARG; }

    if (!p.contains("type") || !p["type"].is_string()) return HW_ERR_INVALID_ARG;
    if (!p.contains("slot"))                            return HW_ERR_INVALID_ARG;

    // "profile" フィールドがあれば初期化ヒントとして保存 (初回のみ有効)
    auto& reg = PluginRegistry::instance();
    {
        std::lock_guard<std::mutex> lk(reg.init_mtx);
        if (reg.state.load() == PluginRegistry::State::Uninitialized) {
            if (p.contains("profile"))
                reg.profile_path_from_params = p["profile"].get<std::string>();
        }
    }

    if (!reg.ensureInitialized()) return HW_ERR_OPEN_FAILED;

    const std::string want_type  = p["type"].get<std::string>();
    const std::string want_desc  = p.value("description", "");
    const std::string want_serial= p.value("serial",      "");
    const std::string want_port  = p.value("port",        "");
    const int         want_index = p.value("index",        0);
    const uint8_t     want_slot  = static_cast<uint8_t>(p["slot"].get<int>());
    const int  pan_override      = p.contains("pan") ? p["pan"].get<int>() : -1;
    const uint32_t sample_rate   = p.value("sample_rate", 44100u);

    for (auto& iface : reg.interfaces) {
        if (iface->if_type != want_type) continue;

        bool match = false;
        if (!want_desc.empty())   match = (iface->description == want_desc);
        else if (!want_serial.empty()) match = (iface->serial == want_serial);
        else if (!want_port.empty())   match = (iface->port   == want_port);
        else                           match = (iface->index  == want_index);
        if (!match) continue;

        for (auto& slot : iface->slots) {
            if (slot.slot_no != want_slot) continue;
            if (slot.in_use) return HW_ERR_OPEN_FAILED;

            slot.in_use = true;
            iface->sample_rate = sample_rate;

            auto* dev = new HWDeviceOpaque();
            dev->iface        = iface.get();
            dev->slot         = &slot;
            dev->pan_override = pan_override;
            *out_handle = dev;
            return HW_OK;
        }
        return HW_ERR_NOT_FOUND;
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
        HWResult r = handle->iface->writeDelayed(
            handle->slot->slot_no,
            static_cast<uint16_t>((startAddr + i) & 0xFF),
            data[i]);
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
    return 0;
}

FITOM_HWP_API void FITOM_HWP_CALL HWPlugin_SetDelaySamples(
    HWHandle handle, uint32_t delay_samples)
{
    if (!handle) return;
    handle->iface->delay_samples.store(delay_samples);
}

// ── プラグイン全体のシャットダウン ───────────────────────────────────────────
// 物理チップ (fitom_hw) には RtAudio のようなオーディオストリームはないが、
// 各 InterfaceInstance が遅延送出スレッドを持つ。
// HWPlugin_Shutdown はすべての遅延送出スレッドを同期的に停止・join することで、
// DllMain/DLL_PROCESS_DETACH 内での join が不要になる (デッドロック回避)。
// FITOM_X は GetProcAddress/dlsym でこの関数を探し、見つかれば呼ぶ。

FITOM_HWP_API void FITOM_HWP_CALL HWPlugin_Shutdown()
{
    auto& reg = PluginRegistry::instance();
    // 初期化済みでなければ何もしない (スレッドは存在しない)
    if (!reg.isInitialized()) return;

    // 全インターフェースの遅延送出スレッドを同期的に停止・join する。
    // stopFlushThread() は flush_running = false → thread.join() を行う。
    for (auto& iface : reg.interfaces) {
        iface->stopFlushThread();
    }
}

} // extern "C"
