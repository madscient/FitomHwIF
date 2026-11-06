/**
 * HWPluginImpl.cpp
 * FitomHwIF: IHWPlugin を実装し、物理 HW (RE1 / RE4 / SPFM 系 / MSXGCA) を束ねる hwif プラグイン。
 *
 * ─── アーキテクチャ ──────────────────────────────────────────────────────────
 *
 *  [DLL ロード時]
 *    PluginRegistry の static インスタンスが作成されるが初期化は行わない。
 *    HWPlugin_Init が成功するまで、Write/Reset/Open 等の操作系関数はすべて失敗を返す。
 *
 *  [HWPlugin_Init]  ← FITOM が DLL ロード後、他の関数より前に呼ぶ
 *    fitom_hw_profile.json を読み込み、InterfaceInstance 群を生成・オープンする。
 *    その後、スロット定義と PCM カタログを照合し、必要な ADPCM データを転送する。
 *
 * ─── PCM カタログとの連携 ───────────────────────────────────────────────────
 *
 *  FITOM_X 本体からは、HWPlugin_Init の profile_path として
 *  プラグイン固有設定ファイルのパスが渡される。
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
 *  HWPlugin_Init の profile_path が指定されていれば、そのパスだけを見る。
 *  nullptr または空文字のときは、次の順で探す。
 *  1. 環境変数 FITOM_HW_PROFILE
 *  2. fitom_hw.dll と同じディレクトリの fitom_hw_profile.json
 *  3. カレントディレクトリの fitom_hw_profile.json
 */

// Windows: boost/asio.hpp (winsock2.h) を windows.h より先にインクルード
#include "SPFMController.hpp"
#include "MSXGCAController.hpp"
#include "RE1Controller.hpp"
#include "RE4Controller.hpp"
#include "RebirthModules.hpp"
#include "ChipWaits.hpp"
#include "FTDIDeviceInfo.hpp"
#include "AdpcmLoader.hpp"
#include "fitom/IHWPlugin.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <map>
#include <optional>
#include <set>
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
    std::size_t adpcm_ram_bytes = 0;         ///< 0 なら制限しない (MSXGCA 以外は常に 0)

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
                           slot.adpcm_voices, 0, data.data(), data.size(), slot.adpcm_ram_bytes);
    } else if (t == "Y8950") {
        hw::loadAdpcmDelta(*iface.ctrl, slot.slot_no,
                           hw::ChipAdpcmRegmap::y8950(),
                           slot.adpcm_voices, 0, data.data(), data.size(), slot.adpcm_ram_bytes);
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

// HWPlugin_Init の戻り値で、プロファイルの不備とデバイスを開けなかった場合を区別するための型。
struct DeviceOpenError : hw::HWError {
    using hw::HWError::HWError;
};

struct PluginRegistry {
    std::vector<std::unique_ptr<InterfaceInstance>> interfaces;
    std::atomic<bool> initialized{false};
    std::mutex        init_mtx;
    std::string       init_error;

    static PluginRegistry& instance() {
        static PluginRegistry reg;
        return reg;
    }

    bool isInitialized() const noexcept {
        return initialized.load();
    }

    HWResult init(const char* profile_path) {
        std::lock_guard<std::mutex> lk(init_mtx);
        if (initialized.load()) return HW_ERR_OPEN_FAILED;

        try {
            auto path = find_profile(profile_path);
            if (!path)
                throw std::runtime_error("fitom_hw_profile.json が見つかりません");
            load(*path);
        } catch (const DeviceOpenError& e) {
            return fail(e.what(), HW_ERR_OPEN_FAILED);
        } catch (const std::exception& e) {
            return fail(e.what(), HW_ERR_INVALID_ARG);
        }

        initialized.store(true);
        return HW_OK;
    }

    static std::optional<fs::path> find_profile(const char* profile_path) {
        // 指定されたパスが無いときに既定の場所へ落とすと、意図しないプロファイルで
        // 起動してしまうので、指定があればそのパスだけを見る。
        if (profile_path && profile_path[0] != '\0') {
            fs::path p(profile_path);
            if (fs::exists(p)) return p;
            return std::nullopt;
        }
        // 1. 環境変数
        if (const char* env = std::getenv("FITOM_HW_PROFILE")) {
            fs::path p(env);
            if (fs::exists(p)) return p;
        }
        // 2. DLL と同じディレクトリ
        {
            fs::path p = fs::path(dll_dir()) / "fitom_hw_profile.json";
            if (fs::exists(p)) return p;
        }
        // 3. カレントディレクトリ
        {
            fs::path p = fs::current_path() / "fitom_hw_profile.json";
            if (fs::exists(p)) return p;
        }
        return std::nullopt;
    }

private:
    PluginRegistry() = default;

    // Init に失敗した直後に DLL がアンロードされても遅延送出スレッドが残らないよう、
    // 途中まで開いたインターフェースをここで閉じる。
    HWResult fail(const char* what, HWResult code) {
        interfaces.clear();
        init_error = what;
        return code;
    }

    void load(const fs::path& profile_path) {
        const fs::path profile_dir = profile_path.parent_path();

        std::ifstream ifs(profile_path);
        if (!ifs)
            throw std::runtime_error("cannot open: " + profile_path.string());

        json root = json::parse(ifs, nullptr, true, true);

        // ── PCM カタログの読み込み ───────────────────────────────────────────
        // "pcm_catalog" キーにカタログファイルパスを指定する
        std::optional<PcmCatalog> catalog;
        if (root.contains("pcm_catalog")) {
            fs::path cat_path = fs::path(root["pcm_catalog"].get<std::string>());
            if (cat_path.is_relative()) cat_path = profile_dir / cat_path;
            catalog = PcmCatalog::load(cat_path);
        }

        // ── インターフェースの構築 ───────────────────────────────────────────
        // カートリッジ定義は MSXGCA があるときだけ要るので、最初に要ったときに読む
        std::optional<hw::CartridgeCatalog> cartridges;
        std::optional<hw::RebirthCatalog>   modules;
        std::optional<hw::ChipWaitCatalog>  waits;
        std::unordered_map<std::string, int> type_index_counter;
        for (auto& if_json : root.at("interfaces")) {
            const std::string type = if_json.at("type").get<std::string>();
            if (type == "MSXGCA") {
                if (!cartridges) cartridges = load_catalog<hw::CartridgeCatalog>(root, profile_dir, "msxgca_cartridges");
                if (!waits) waits = load_catalog<hw::ChipWaitCatalog>(root, profile_dir, "chip_waits");
                load_msxgca(if_json, type_index_counter, catalog, *cartridges, *waits);
            } else {
                if (type == "RE1" || type == "RE4" || type == "SPFM_LIGHT") {
                    if (!modules) modules = load_catalog<hw::RebirthCatalog>(root, profile_dir, "rebirth_modules");
                    if (!waits) waits = load_catalog<hw::ChipWaitCatalog>(root, profile_dir, "chip_waits");
                }
                load_interface(if_json, type_index_counter, catalog, modules ? &*modules : nullptr,
                               waits ? &*waits : nullptr);
            }
        }
    }

    // 定義ファイルは要るインターフェースがあるときだけ読む。プロファイルに key があればそのパスだけを見る。
    // 無ければプロファイルと同じディレクトリ、次に DLL と同じディレクトリの Catalog::kFileName を探す
    template <class Catalog>
    static Catalog load_catalog(const json& root, const fs::path& profile_dir, const char* key)
    {
        fs::path p;
        if (root.contains(key)) {
            p = fs::path(root[key].get<std::string>());
            if (p.is_relative()) p = profile_dir / p;
        } else {
            p = profile_dir / Catalog::kFileName;
            if (!fs::exists(p)) p = fs::path(dll_dir()) / Catalog::kFileName;
        }
        if (!fs::exists(p))
            throw std::runtime_error(std::string(Catalog::kFileName) + " が見つかりません: " + p.string());
        return Catalog::load(p);
    }

    // RE1・RE4・SPFM Light の slots[]。スロット 1 つが、そこに載ったモジュールのチップ 1 つにあたる
    static void read_module_slots(const std::string& if_type, const json& if_json, const hw::RebirthCatalog& modules,
                                  const hw::ChipWaitCatalog& waits,
                                  std::vector<SlotInfo>& slots,
                                  std::map<uint8_t, std::vector<hw::RebirthPort>>& ports,
                                  std::map<uint8_t, hw::ChipWaitTable>& wait_tables)
    {
        const int max_slot = (if_type == "SPFM_LIGHT") ? 1 : (if_type == "RE4") ? 15 : 3;
        for (auto& slot_json : if_json.at("slots")) {
            const int slot_no = slot_json.at("slot").get<int>();
            const std::string at = if_type + ": slot " + std::to_string(slot_no);
            if (slot_no < 0 || slot_no > max_slot) throw std::runtime_error(at + ": out of range");
            if (ports.count(static_cast<uint8_t>(slot_no))) throw std::runtime_error(at + ": duplicate");
            if (!slot_json.contains("module")) throw std::runtime_error(at + ": \"module\" is required");

            const std::string name = slot_json.at("module").get<std::string>();
            const hw::RebirthModule* def = modules.find(name);
            if (!def) throw std::runtime_error(at + ": unknown module \"" + name + "\"");
            const hw::RebirthModule::Choice choice = def->choose(slot_json.value("chip", ""));
            const hw::RebirthChip& chip = def->chips[choice.chipIndex];

            int module_clock = def->clock;
            if (slot_json.contains("module_clock")) {
                module_clock = slot_json.at("module_clock").get<int>();
                if (module_clock <= 0) throw std::runtime_error(at + ": module_clock must be positive");
            }

            unsigned ram_kb = chip.adpcmRamKb;
            if (slot_json.contains("adpcm_ram_kb")) {
                if (ram_kb == 0) throw std::runtime_error(at + ": \"" + name + "\" has no ADPCM RAM");
                const int kb = slot_json.at("adpcm_ram_kb").get<int>();
                if (kb <= 0 || kb > static_cast<int>(hw::RebirthChip::kMaxAdpcmRamKb))
                    throw std::runtime_error(at + ": adpcm_ram_kb out of range");
                ram_kb = static_cast<unsigned>(kb);
            }

            if (if_type == "SPFM_LIGHT")
                for (const auto& p : chip.ports)
                    if ((p.address & 1) != 0 || p.data != p.address + 1)
                        throw std::runtime_error(at + ": \"" + name + "\" does not use A0 for address/data");

            SlotInfo s;
            s.slot_no         = static_cast<uint8_t>(slot_no);
            s.chip            = choice.chip;
            s.adpcm_type_hint = slot_json.value("adpcm_type", "");
            s.clock           = slot_json.value("clock", module_clock / chip.clockDivider);
            s.panpot          = slot_json.value("pan", 0);
            s.adpcm_ram_bytes = static_cast<std::size_t>(ram_kb) * 1024;
            slots.push_back(std::move(s));
            ports[static_cast<uint8_t>(slot_no)]       = chip.ports;
            wait_tables[static_cast<uint8_t>(slot_no)] = waits.forChip(choice.chip);
        }
    }

    // プロファイルの不備はデバイスを開く前に見つけて std::runtime_error にする
    // (HWPlugin_Init が HW_ERR_INVALID_ARG を返す)。開けなかったときだけ DeviceOpenError
    void load_msxgca(const json& if_json,
                     std::unordered_map<std::string, int>& type_index_counter,
                     const std::optional<PcmCatalog>& catalog,
                     const hw::CartridgeCatalog& cartridges,
                     const hw::ChipWaitCatalog& waits)
    {
        auto inst = std::make_unique<InterfaceInstance>();
        inst->if_type = "MSXGCA";
        inst->port    = if_json.value("port", "");
        inst->index   = if_json.contains("index")
            ? if_json["index"].get<int>()
            : type_index_counter[inst->if_type]++;

        // slot_clock はカートリッジ 1 枚に 1 つ。同じ cartridge_slot のどのスロットに書いてもよく、
        // 書かなかったスロットもその値を使うので、先に集める
        std::map<int, int> slot_clock_in;
        for (auto& slot_json : if_json.at("slots")) {
            if (!slot_json.contains("slot_clock")) continue;
            const int clock = slot_json.at("slot_clock").get<int>();
            if (clock <= 0) throw std::runtime_error("MSXGCA: slot_clock must be positive");
            const int cartridge_slot = slot_json.value("cartridge_slot", 1);
            auto [where, added] = slot_clock_in.emplace(cartridge_slot, clock);
            if (!added && where->second != clock)
                throw std::runtime_error("MSXGCA: cartridge_slot " + std::to_string(cartridge_slot) +
                                         " has two slot_clock values");
        }

        std::vector<hw::MSXGCASlotConfig> configs;
        std::set<int> seen_slots;
        std::map<int, std::string> cartridge_in;
        for (auto& slot_json : if_json.at("slots")) {
            const int slot_no = slot_json.at("slot").get<int>();
            if (slot_no < 0 || slot_no > 0xFF)
                throw std::runtime_error("MSXGCA: slot out of range: " + std::to_string(slot_no));
            if (!seen_slots.insert(slot_no).second)
                throw std::runtime_error("MSXGCA: duplicate slot " + std::to_string(slot_no));

            const std::string name = slot_json.at("cartridge").get<std::string>();
            const hw::CartridgeDef* def = cartridges.find(name);
            if (!def) throw std::runtime_error("MSXGCA: unknown cartridge \"" + name + "\"");

            std::size_t chip_index = 0;
            const std::string chip = slot_json.value("chip", "");
            if (chip.empty()) {
                if (def->chips.size() != 1)
                    throw std::runtime_error("MSXGCA: \"" + name + "\" has more than one chip; \"chip\" is required");
            } else {
                chip_index = def->chipIndex(chip);
            }

            const int cartridge_slot = slot_json.value("cartridge_slot", 1);
            if (cartridge_slot != 1 && cartridge_slot != 2)
                throw std::runtime_error("MSXGCA: cartridge_slot must be 1 or 2");
            auto [where, added] = cartridge_in.emplace(cartridge_slot, name);
            if (!added && where->second != name)
                throw std::runtime_error("MSXGCA: cartridge_slot " + std::to_string(cartridge_slot) +
                                         " has both " + where->second + " and " + name);

            int slot_clock = 0;
            if (auto sc = slot_clock_in.find(cartridge_slot); sc != slot_clock_in.end()) {
                if (!def->usesSlotClock())
                    throw std::runtime_error("MSXGCA: \"" + name + "\" has no chip on the slot clock; slot_clock is not used");
                slot_clock = sc->second;
            }

            SlotInfo s;
            s.slot_no         = static_cast<uint8_t>(slot_no);
            s.chip            = def->chips[chip_index].chip;
            s.adpcm_type_hint = slot_json.value("adpcm_type", "");
            s.clock           = slot_json.value("clock", def->chipClock(chip_index, slot_clock));
            unsigned ram_kb = def->chips[chip_index].adpcmRamKb;
            if (slot_json.contains("adpcm_ram_kb")) {
                if (ram_kb == 0)
                    throw std::runtime_error("MSXGCA: \"" + name + "\" " + def->chips[chip_index].name +
                                             " has no ADPCM RAM; adpcm_ram_kb is not used");
                const int kb = slot_json.at("adpcm_ram_kb").get<int>();
                if (kb <= 0 || kb > static_cast<int>(hw::CartridgeChip::kMaxAdpcmRamKb))
                    throw std::runtime_error("MSXGCA: adpcm_ram_kb out of range");
                ram_kb = static_cast<unsigned>(kb);
            }
            s.adpcm_ram_bytes = static_cast<std::size_t>(ram_kb) * 1024;
            s.panpot          = slot_json.value("pan", 0);
            inst->slots.push_back(std::move(s));

            hw::MSXGCASlotConfig c;
            c.slotNo        = static_cast<uint8_t>(slot_no);
            c.cartridgeSlot = cartridge_slot;
            c.cartridge     = *def;
            c.chipIndex     = chip_index;
            c.waits         = waits.forChip(def->chips[chip_index].chip);
            configs.push_back(std::move(c));
        }

        hw::MSXGCAController* ctrl = nullptr;
        try {
            auto c = std::make_unique<hw::MSXGCAController>(inst->port, std::move(configs));
            inst->port = c->portName();
            ctrl = c.get();
            inst->ctrl = std::move(c);
        } catch (const std::exception& e) {
            throw DeviceOpenError(e.what());
        }

        load_adpcm_all(*inst, catalog);
        // ADPCM の転送を貯めたまま Init を返すと、最初の発音が転送の後ろで待たされる
        try { ctrl->flush(); } catch (const std::exception&) {}

        inst->startFlushThread();
        interfaces.push_back(std::move(inst));
    }

    static void load_adpcm_all(InterfaceInstance& inst, const std::optional<PcmCatalog>& catalog)
    {
        if (!catalog) return;
        for (auto& slot : inst.slots) {
            try {
                load_adpcm_for_slot(inst, slot, *catalog);
            } catch (const std::exception&) {
                // ロード失敗は警告扱い。インターフェース自体は使用可能。
                // TODO: ロギング機構があればここで出力する
            }
        }
    }

    void load_interface(const json& if_json,
                        std::unordered_map<std::string, int>& type_index_counter,
                        const std::optional<PcmCatalog>& catalog,
                        const hw::RebirthCatalog* modules,
                        const hw::ChipWaitCatalog* waits)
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

        const bool is_spfm = (if_type == "SPFM_TOWER" || if_type == "SPFM_LIGHT");
        if (if_type != "RE1" && if_type != "RE4" && !is_spfm)
            throw std::runtime_error("unknown interface type: " + if_type);
        if (is_spfm && inst->port.empty())
            throw std::runtime_error(if_type + ": port is required");

        // ── スロット定義の読み込み (装置を開く前に、プロファイルの不備を見つける) ──
        const bool uses_modules = (if_type != "SPFM_TOWER");
        std::map<uint8_t, std::vector<hw::RebirthPort>> module_ports;
        std::map<uint8_t, hw::ChipWaitTable>            wait_tables;
        if (uses_modules) {
            if (!modules || !waits) throw std::runtime_error(if_type + ": module definitions are not loaded");
            read_module_slots(if_type, if_json, *modules, *waits, inst->slots, module_ports, wait_tables);
        } else {
            for (auto& slot_json : if_json.at("slots")) {
                SlotInfo s;
                s.slot_no        = static_cast<uint8_t>(slot_json.at("slot").get<int>());
                s.chip           = slot_json.at("chip").get<std::string>();
                s.adpcm_type_hint = slot_json.value("adpcm_type", "");
                s.clock          = slot_json.value("clock", 0);
                s.panpot         = slot_json.value("pan",   0);
                inst->slots.push_back(std::move(s));
            }
        }

        // ── コントローラ生成・オープン (識別優先順: description > serial > index) ──
        // コントローラは HWError 以外 (Boost.Asio の例外等) も投げるので、ここから出る
        // 例外はまとめてデバイスを開けなかったものとして扱う。
        try {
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
                inst->ctrl = std::make_unique<hw::SPFMTower>(inst->port);

            } else {
                inst->ctrl = std::make_unique<hw::SPFMLight>(inst->port);
            }
        } catch (const std::exception& e) {
            throw DeviceOpenError(e.what());
        }

        // RE1・RE4・SPFM Light には FITOM のレジスタ番号が届くので、モジュールのポートの定義でバスの書き込みに直す
        if (uses_modules) {
            const auto mode = (if_type == "SPFM_LIGHT") ? hw::RebirthBusAdapter::Mode::SpfmLight
                                                         : hw::RebirthBusAdapter::Mode::Bus;
            inst->ctrl = std::make_unique<hw::RebirthBusAdapter>(std::move(inst->ctrl), mode, std::move(module_ports),
                                                                 std::move(wait_tables));
        }

        // ── PCM カタログと照合して ADPCM をロード ───────────────────────────
        load_adpcm_all(*inst, catalog);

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

// ── 初期化 ───────────────────────────────────────────────────────────────────

FITOM_HWP_API HWResult FITOM_HWP_CALL HWPlugin_Init(const char* profile_path) {
    try { return PluginRegistry::instance().init(profile_path); }
    catch (...) { return HW_ERR_OPEN_FAILED; }
}

// ── デバイス列挙 ─────────────────────────────────────────────────────────────

FITOM_HWP_API const char* FITOM_HWP_CALL HWPlugin_Enumerate() {
    auto& reg = PluginRegistry::instance();
    if (!reg.isInitialized()) return nullptr;

    json arr = json::array();
    for (auto& iface : reg.interfaces) {
        json e;
        e["type"]  = iface->if_type;
        e["index"] = iface->index;
        if (!iface->description.empty()) e["description"] = iface->description;
        else if (!iface->serial.empty()) e["serial"]      = iface->serial;
        if (!iface->port.empty())        e["port"]        = iface->port;
        arr.push_back(std::move(e));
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
//     "sample_rate": 44100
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

    auto& reg = PluginRegistry::instance();
    if (!reg.isInitialized()) return HW_ERR_OPEN_FAILED;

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

// ── 部位ごとのゲイン ─────────────────────────────────────────────────────────
// このプラグインが扱うインターフェースには、ゲインを調整できるものが無い
// (部位のミックスはボード上の回路で決まる)。どのデバイスも部位 0 個として答える。

FITOM_HWP_API uint32_t FITOM_HWP_CALL HWPlugin_GetPartCount(HWHandle) {
    return 0;
}

FITOM_HWP_API const char* FITOM_HWP_CALL HWPlugin_GetPartName(HWHandle, uint32_t) {
    return nullptr;
}

// 部位が無いので、どの名前も「デバイスが持たない部位」にあたる。

FITOM_HWP_API HWResult FITOM_HWP_CALL HWPlugin_SetPartGain(
    HWHandle, const char*, float, float)
{
    return HW_ERR_INVALID_ARG;
}

FITOM_HWP_API HWResult FITOM_HWP_CALL HWPlugin_GetPartGain(
    HWHandle, const char*, float*, float*)
{
    return HW_ERR_INVALID_ARG;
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
    // MSXGCA は送受信のスレッドを持つ。止めてからスロットの電源を切る
    for (auto& iface : reg.interfaces) {
        if (auto* gca = dynamic_cast<hw::MSXGCAController*>(iface->ctrl.get())) {
            try { gca->shutdown(); } catch (...) {}
        }
    }
}

} // extern "C"
