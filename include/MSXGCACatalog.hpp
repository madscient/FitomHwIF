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
    std::string           chip;
    int                   clock = 0;
    std::vector<ChipPort> ports;
};

struct CartridgeDef {
    std::string                name;
    std::string                description;
    unsigned                   powerOnWaitMs = 0;
    std::vector<BusWrite>      init;
    std::vector<CartridgeChip> chips;

    const CartridgeChip* findChip(const std::string& chip) const;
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
    std::vector<CartridgeDef> defs_;
};

} // namespace hw
