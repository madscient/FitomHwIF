#pragma once

#include "HWControllerBase.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace hw {

// 1 回の書き込みの後に要る待ち [µs]
struct WriteWait {
    unsigned afterAddressUs = 0;  // レジスタ番号を書いてから、値を書くまで
    unsigned afterDataUs    = 0;  // 値を書いてから、同じチップへ次に書くまで
};

// チップひとつの待ち。ポート (FITOM の a_high) とレジスタ番号の範囲ごとに上書きできる
struct ChipWaitTable {
    struct Range {
        uint8_t                 port = 0;
        uint8_t                 from = 0;
        uint8_t                 to   = 0;
        std::optional<unsigned> afterAddressUs;
        std::optional<unsigned> afterDataUs;
    };

    WriteWait          base;
    std::vector<Range> ranges;  // 同じポートの中で重ならない

    WriteWait lookup(uint8_t port, uint8_t reg) const;
};

// チップ名で引く書き込みの後の待ち (chip_waits.json)。RE1・RE4・SPFM Light・MSXGCA で共有する
class ChipWaitCatalog {
public:
    static constexpr const char* kFileName = "chip_waits.json";
    static constexpr unsigned    kMaxUs    = 0xFFFF;

    static ChipWaitCatalog parse(const nlohmann::json& root);
    static ChipWaitCatalog load(const std::filesystem::path& path);

    // ファイルに無いチップは既定値で、範囲の上書きを持たない
    ChipWaitTable forChip(const std::string& chip) const;
    bool          contains(const std::string& chip) const;
    const WriteWait& defaults() const { return default_; }

private:
    static ChipWaitCatalog parseRoot(const nlohmann::json& root);

    WriteWait                                          default_;
    std::vector<std::pair<std::string, ChipWaitTable>> chips_;
};

} // namespace hw
