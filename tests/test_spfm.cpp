#include "SPFMController.hpp"
#include "AdpcmLoader.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <string>
#include <tuple>
#include <vector>

namespace {

struct Write {
    uint8_t slot, addr, data, aHigh;
    bool operator==(const Write& o) const
    {
        return std::tie(slot, addr, data, aHigh) == std::tie(o.slot, o.addr, o.data, o.aHigh);
    }
};

class Recorder final : public hw::HWControllerBase {
public:
    std::vector<Write> writes;
    void write(uint8_t slot, uint8_t addr, uint8_t data, uint8_t a_high = 0) override
    {
        writes.push_back({slot, addr, data, a_high});
    }
    void reset(unsigned int = 10u) override {}
    [[nodiscard]] bool isOpen() const noexcept override { return true; }
};

} // namespace

// 期待値は SPFM インターフェース仕様書 (2015-08-26) の 3-2 の値
TEST_CASE("SPFM tower: the slot selects one CS and a_high goes to A1/A2")
{
    CHECK(hw::SPFMTower::commandByte(0, 0) == 0x60);
    CHECK(hw::SPFMTower::commandByte(0, 1) == 0x61);  // OPNA の拡張 FM 部
    CHECK(hw::SPFMTower::commandByte(1, 0) == 0x50);
    CHECK(hw::SPFMTower::commandByte(2, 0) == 0x30);
    CHECK(hw::SPFMTower::commandByte(2, 2) == 0x32);  // A2
    CHECK_THROWS_AS(hw::SPFMTower::commandByte(3, 0), hw::HWError);
}

TEST_CASE("SPFM tower: the chips are fixed by the board")
{
    REQUIRE(hw::kSpfmTowerSlots == 3);
    CHECK(std::string(hw::kSpfmTowerChips[0].chip) == "OPNA");
    CHECK(hw::kSpfmTowerChips[0].clock == 8000000);
    CHECK(std::string(hw::kSpfmTowerChips[1].chip) == "OPM");
    CHECK(hw::kSpfmTowerChips[1].clock == 4000000);
    CHECK(std::string(hw::kSpfmTowerChips[2].chip) == "OPNB");
    CHECK(hw::kSpfmTowerChips[2].clock == 8000000);
}

TEST_CASE("ADPCM memories: OPNB has both ADPCM-A and ADPCM-B, written only through the tower")
{
    const auto m = hw::chipMemories("OPNB");
    REQUIRE(m.size() == 2);
    CHECK(std::strcmp(m[0].memory, "ADPCM_A") == 0);
    CHECK(std::strcmp(m[0].catalogKey, "ADPCM-A") == 0);
    CHECK(std::strcmp(m[1].memory, "ADPCM_B") == 0);
    CHECK(std::strcmp(m[1].catalogKey, "OPNB_ADPCM-B") == 0);
    CHECK(hw::chipMemories("OPM").empty());

    CHECK(hw::memoryPath("SPFM_TOWER", "OPNB", "ADPCM_A") == hw::MemoryPath::SpfmTowerOpnbA);
    CHECK(hw::memoryPath("SPFM_TOWER", "OPNB", "ADPCM_B") == hw::MemoryPath::SpfmTowerOpnbB);
    CHECK(hw::memoryPath("SPFM_LIGHT", "OPNB", "ADPCM_A") == hw::MemoryPath::None);
    CHECK(hw::memoryPath("SPFM_TOWER", "OPNA", "ADPCM_B") == hw::MemoryPath::OpnaRegisters);
    CHECK(hw::memoryPath("RE1", "Y8950", "ADPCM_B") == hw::MemoryPath::Y8950Registers);
}

// FITOM はイメージの中の番地を先頭 0 から数えるので、1MB の境界をまたぐイメージも番地 0 から書く
TEST_CASE("ADPCM memories: an OPNB ADPCM-A image over 1MB is written from address 0")
{
    const std::vector<uint8_t> data(0x100100, 0x55);
    Recorder r;
    std::vector<hw::AdpcmVoice> voices(1);
    hw::loadAdpcmOpnbA(r, 2, voices, 0, data.data(), data.size());
    REQUIRE(r.writes.size() == 4 + data.size());
    CHECK(r.writes[0] == Write{2, 0x00, 0x00, 2});
    CHECK(r.writes[1] == Write{2, 0x01, 0x00, 2});
    CHECK(r.writes[2] == Write{2, 0x02, 0x00, 2});
    CHECK(r.writes[3] == Write{2, 0x03, 0x01, 2});
}

// 期待値は SPFMPlayer の vgm.cpp (データブロック 82h・83h) が送る並び:
// A2 側の 00h に 0、01h・02h に先頭の番地の bit8〜23、03h に ADPCM-A なら 1・ADPCM-B なら 0、04h にデータ
TEST_CASE("ADPCM memories: the tower's OPNB is written through A2 like SPFMPlayer does")
{
    const uint8_t data[] = {0x11, 0x22, 0x33};
    for (const bool adpcmA : {true, false}) {
        INFO((adpcmA ? "ADPCM-A" : "ADPCM-B"));
        Recorder r;
        std::vector<hw::AdpcmVoice> voices(2);
        voices[0] = {0, 0x12300};  // prog 1 の先頭は 0x012300
        if (adpcmA) hw::loadAdpcmOpnbA(r, 2, voices, 1, data, sizeof(data));
        else        hw::loadAdpcmOpnbB(r, 2, voices, 1, data, sizeof(data));

        REQUIRE(r.writes.size() == 4 + 256);
        CHECK(r.writes[0] == Write{2, 0x00, 0x00, 2});
        CHECK(r.writes[1] == Write{2, 0x01, 0x23, 2});
        CHECK(r.writes[2] == Write{2, 0x02, 0x01, 2});
        CHECK(r.writes[3] == Write{2, 0x03, uint8_t(adpcmA ? 1 : 0), 2});
        CHECK(r.writes[4] == Write{2, 0x04, 0x11, 2});
        CHECK(r.writes[6] == Write{2, 0x04, 0x33, 2});
        CHECK(r.writes[7] == Write{2, 0x04, 0x80, 2});
        CHECK(r.writes.back() == Write{2, 0x04, 0x80, 2});
    }
}
