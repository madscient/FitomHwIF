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

// CS と A1・A2 の位置は SPFM インターフェース仕様書 (2015-08-26) の 3-2 の値。bit7 は仕様書の 0 ではなく 1:
// SPFMPlayer は E0h・D0h・B0h を送り、3000000 bps の塔は 60h では鳴らず E0h で鳴った (2026-11-10)
TEST_CASE("SPFM tower: the slot selects one CS and a_high goes to A1/A2")
{
    CHECK(hw::SPFMTower::commandByte(0, 0, false) == 0xE0);
    CHECK(hw::SPFMTower::commandByte(0, 1, false) == 0xE1);  // OPNA の拡張 FM 部
    CHECK(hw::SPFMTower::commandByte(1, 0, false) == 0xD0);
    CHECK(hw::SPFMTower::commandByte(2, 0, false) == 0xB0);
    CHECK(hw::SPFMTower::commandByte(2, 2, false) == 0xB2);  // A2
    CHECK_THROWS_AS(hw::SPFMTower::commandByte(3, 0, false), hw::HWError);
}

// "T2" の版の形は SCCI 2017-07-13 の scci.dll (x64) の塔の書き込み (RVA 0x159c7〜0x15a28) の読解：
// (port << 2) | E1h・D1h・B1h。実機の 3000000 bps の塔で、E1h・E5h・B1h・D1h の FM が鳴った (2026-11-10)
TEST_CASE("SPFM tower: T2 firmware sets bit0 and shifts A1/A2 by two")
{
    CHECK(hw::SPFMTower::commandByte(0, 0, true) == 0xE1);
    CHECK(hw::SPFMTower::commandByte(0, 1, true) == 0xE5);
    CHECK(hw::SPFMTower::commandByte(1, 0, true) == 0xD1);
    CHECK(hw::SPFMTower::commandByte(2, 0, true) == 0xB1);
    CHECK(hw::SPFMTower::commandByte(2, 2, true) == 0xB9);
    const uint8_t t2[2] = {0x54, 0x32}, ok[2] = {0x4F, 0x4B};
    CHECK(hw::SPFMTower::isT2Response(t2));
    CHECK_FALSE(hw::SPFMTower::isT2Response(ok));
}

// NOP の数は SCCI 2017-07-13 の scci.dll (x64) の塔の書き込み (RVA 0x15a4e〜0x15c44) の読解。T2 は 2 倍。
// 625000 bps では詰めない (仕様書は NOP を高速版だけのコマンドとしている)
TEST_CASE("SPFM tower: NOPs after a write follow SCCI, doubled for T2, none at 625000 bps")
{
    using T = hw::SPFMTower;
    CHECK(T::nopsFor(1500000, false, 0, 0, 0x30) == 3);   // OPNA
    CHECK(T::nopsFor(1500000, false, 0, 1, 0x08) == 6);   // OPNA の ADPCM-B のデータ
    CHECK(T::nopsFor(1500000, false, 0, 0, 0x10) == 8);   // OPNA のリズム
    CHECK(T::nopsFor(1500000, false, 0, 1, 0x10) == 3);
    CHECK(T::nopsFor(1500000, false, 0, 0, 0x08) == 3);
    CHECK(T::nopsFor(1500000, false, 1, 0, 0x08) == 4);   // OPM
    CHECK(T::nopsFor(1500000, false, 2, 0, 0x30) == 3);   // OPNB
    CHECK(T::nopsFor(1500000, false, 2, 1, 0x00) == 8);   // OPNB の ADPCM-A のキー
    CHECK(T::nopsFor(1500000, false, 2, 1, 0x01) == 3);
    CHECK(T::nopsFor(1500000, false, 2, 2, 0x00) == 0);   // OPNB の A2 側
    CHECK(T::nopsFor(3000000, true, 0, 0, 0x30) == 6);
    CHECK(T::nopsFor(3000000, true, 0, 0, 0x10) == 16);
    CHECK(T::nopsFor(3000000, true, 1, 0, 0x08) == 8);
    CHECK(T::nopsFor(3000000, true, 2, 2, 0x04) == 0);
    CHECK(T::nopsFor(625000, false, 0, 0, 0x10) == 0);
    CHECK(T::nopsFor(625000, false, 1, 0, 0x08) == 0);
}

// 速さの順は SCCI 2017-07-13 の scci.dll (x64) の塔の開き方 (3000000、1500000、625000 の順に詰めた表を添字で回す)。
// 625000・1500000 と "OK" は SPFM インターフェース仕様書 (2015-08-26) の値。3000000 と "T2" は仕様書に無く、
// scci.dll の応答の比べ方 ('O' 'K' の次に 'T' '2') と、実機の塔が 3000000 bps で返した 54h 32h (2026-11-10) で確かめた
TEST_CASE("SPFM tower: speeds are tried in SCCI's order, and both OK and T2 open the tower")
{
    REQUIRE(std::size(hw::kSpfmTowerBauds) == 3);
    CHECK(hw::kSpfmTowerBauds[0] == 3000000);
    CHECK(hw::kSpfmTowerBauds[1] == 1500000);
    CHECK(hw::kSpfmTowerBauds[2] == 625000);

    const uint8_t ok[2] = {0x4F, 0x4B}, t2[2] = {0x54, 0x32};
    CHECK(hw::SPFMTower::isInitResponse(ok));
    CHECK(hw::SPFMTower::isInitResponse(t2));
    const uint8_t lt[2] = {0x4C, 0x54}, tk[2] = {0x54, 0x4B}, o2[2] = {0x4F, 0x32}, fb[2] = {0x66, 0xFB};
    CHECK_FALSE(hw::SPFMTower::isInitResponse(lt));  // SPFM Light の応答
    CHECK_FALSE(hw::SPFMTower::isInitResponse(tk));
    CHECK_FALSE(hw::SPFMTower::isInitResponse(o2));
    CHECK_FALSE(hw::SPFMTower::isInitResponse(fb));  // 3000000 bps の塔に 2000000 bps で送ったときに返ったもの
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
