#pragma once

#include "HWControllerBase.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace hw {

enum class BusSpace { Io, Mem };

struct BusWrite {
    BusSpace space   = BusSpace::Io;
    uint16_t address = 0;
    uint8_t  data    = 0;
};

// (読んだ値 & mask) が 0 になるまで読み直す
struct BusyPoll {
    BusSpace space   = BusSpace::Io;
    uint16_t address = 0;
    uint8_t  mask    = 0;
};

// チップの口ひとつ。FITOM の addr の上位 8bit（a_high）が ports[] の添字になる
struct ChipPort {
    enum class Kind {
        Latch,  // アドレスのレジスタに番号を書き、データのレジスタに値を書く
        Window  // 窓の先頭 + レジスタの番号に値を書く（SCC）
    };
    Kind     kind  = Kind::Latch;
    BusSpace space = BusSpace::Io;

    uint16_t address = 0;  // Latch: アドレスのレジスタ。Window: 窓の先頭
    uint16_t data    = 0;  // Latch: データのレジスタ
    uint16_t size    = 0;  // Window: 窓の大きさ（1〜0x100）

    uint16_t waitAfterAddressUs = 0;  // Latch だけ
    uint16_t waitAfterDataUs    = 0;  // Window では 1 回の書き込みの後の待ち

    std::optional<BusyPoll> busy;  // 書く前ごとに見る
};

struct CartridgeChip {
    std::string           name;               // プロファイルの chip で選ぶ名前。定義で省くと chip と同じ
    std::string           chip;               // FITOM のチップ名
    int                   clock = 0;          // 自前のクロック。onSlotClock のときは 0
    bool                  onSlotClock = false;
    int                   clockDivider = 1;   // onSlotClock のとき、FITOM に渡すのは slotClock / clockDivider
    unsigned              adpcmRamKb = 0;     // ADPCM の RAM。0 なら RAM を持たない
    std::vector<ChipPort> ports;

    static constexpr unsigned kMaxAdpcmRamKb = 256;  // Y8950・OPNA の ADPCM が指せる大きさ
};

struct CartridgeDef {
    std::string                name;
    std::string                description;
    unsigned                   powerOnWaitMs = 0;
    int                        slotClock = 0;  // onSlotClock のチップが無ければ 0
    std::vector<BusWrite>      init;
    std::vector<CartridgeChip> chips;

    bool usesSlotClock() const;

    // key と name が一致するチップ。無ければ chip の種類が key と一致するただ 1 つのチップ。
    // 見つからないか 1 つに決まらなければ HWError
    std::size_t chipIndex(const std::string& key) const;

    // slotClock が 0 なら定義の slotClock を使う
    int chipClock(std::size_t index, int slotClock = 0) const;
};

// 製品名と音源チップの配置を結び付ける中間の設定ファイル（msxgca_cartridges.json）
class CartridgeCatalog {
public:
    static constexpr const char* kFileName = "msxgca_cartridges.json";

    // 書式が違えば、どこが違うかを添えて HWError
    static CartridgeCatalog parse(const nlohmann::json& root);
    static CartridgeCatalog load(const std::filesystem::path& path);

    const CartridgeDef* find(const std::string& name) const;
    const std::vector<CartridgeDef>& cartridges() const { return defs_; }

private:
    static CartridgeCatalog parseRoot(const nlohmann::json& root);

    std::vector<CartridgeDef> defs_;
};

} // namespace hw
