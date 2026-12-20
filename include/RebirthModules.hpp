#pragma once

#include "ChipWaits.hpp"
#include "HWControllerBase.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace hw {

// チップのポートひとつ。FITOM の addr の上位 8bit (a_high) が ports[] の添字になる。
// address にレジスタ番号を、data に値を書く (どちらもバスの A3〜A0 の値)
struct RebirthPort {
    uint8_t address = 0;
    uint8_t data    = 1;
};

struct RebirthChip {
    std::string              name;               // プロファイルの chip で選ぶ名前。定義で省くと chips[0] と同じ
    std::vector<std::string> chips;              // 載せられる FITOM のチップ名。先頭が既定
    int                      clockDivider = 1;   // FITOM に渡すクロックは、モジュールのクロック / clockDivider
    unsigned                 adpcmRamKb   = 0;   // ADPCM の RAM。0 なら RAM を持たない
    std::vector<RebirthPort> ports;

    static constexpr unsigned kMaxAdpcmRamKb = 256;
};

struct RebirthModule {
    std::string              name;
    std::string              description;
    int                      clock = 0;  // モジュールに入るクロック (付属のオシレータ)
    std::vector<RebirthChip> chips;

    struct Choice {
        std::size_t chipIndex = 0;
        std::string chip;  // 載っている FITOM のチップ名
    };

    // key が空なら、チップが 1 つのときにその既定の種類。key がチップの名前ならその既定の種類。
    // それ以外は、key を載せられるただ 1 つのチップ。見つからないか 1 つに決まらなければ HWError
    Choice choose(const std::string& key) const;
};

// RE:Birth のモジュール規格に沿うモジュールの定義 (rebirth_modules.json)。RE1・RE4・SPFM Light で共有する
class RebirthCatalog {
public:
    static constexpr const char* kFileName = "rebirth_modules.json";

    static RebirthCatalog parse(const nlohmann::json& root);
    static RebirthCatalog load(const std::filesystem::path& path);

    const RebirthModule* find(const std::string& name) const;
    const std::vector<RebirthModule>& modules() const { return modules_; }

private:
    static RebirthCatalog parseRoot(const nlohmann::json& root);

    std::vector<RebirthModule> modules_;
};

// FITOM のレジスタの書き込みを、スロットに載ったモジュールのポートの定義でバスの書き込みに直す。
// チップの待ちは、包んだコントローラの streamTimeUs と padUs で作る
class RebirthBusAdapter final : public HWControllerBase {
public:
    enum class Mode {
        Bus,       // RE1・RE4: address にレジスタ番号、data に値を、2 回に分けてバスに書く
        SpfmLight  // SPFM Light: 台のファームがラッチを受け持つ。A1〜A3 を a_high で渡す
    };

    // portsBySlot に無いスロットへの書き込みは HWError。waitsBySlot に無いスロットは待たない。
    // SpfmLight では、どのポートも address が偶数で data == address + 1 でなければ HWError。
    // SpfmLight ではアドレスと値をファームが続けて書くので、アドレスの後の待ちは入れられない
    RebirthBusAdapter(std::unique_ptr<HWControllerBase> inner, Mode mode,
                      std::map<uint8_t, std::vector<RebirthPort>> portsBySlot,
                      std::map<uint8_t, ChipWaitTable> waitsBySlot);

    void write(uint8_t slot, uint8_t addr, uint8_t data, uint8_t a_high = 0) override;
    void writeBlock(uint8_t slot, uint8_t startAddr, const uint8_t* data, std::size_t len) override;
    void reset(unsigned int pulseUs = 10u) override { inner_->reset(pulseUs); }
    [[nodiscard]] bool isOpen() const noexcept override { return inner_->isOpen(); }
    [[nodiscard]] uint64_t streamTimeUs() const override { return inner_->streamTimeUs(); }
    void padUs(unsigned us) override { inner_->padUs(us); }
    void discardInput() override { inner_->discardInput(); }

    HWControllerBase& inner() { return *inner_; }

private:
    std::unique_ptr<HWControllerBase>            inner_;
    Mode                                         mode_;
    std::map<uint8_t, std::vector<RebirthPort>> ports_;
    std::map<uint8_t, ChipWaitTable>             waits_;
    std::map<uint8_t, uint64_t>                  readyAtUs_;  // そのスロットのチップへ次に書いてよい流れの時刻
};

} // namespace hw
