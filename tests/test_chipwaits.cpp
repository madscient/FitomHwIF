#include "ChipWaits.hpp"
#include "MSXGCACatalog.hpp"
#include "SPFMController.hpp"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>

using hw::ChipWaitCatalog;
using json = nlohmann::json;

namespace {

ChipWaitCatalog presets()
{
    return ChipWaitCatalog::load(std::filesystem::path(FITOMHWIF_SOURCE_DIR) / "chip_waits.json");
}

} // namespace

// 期待値は各チップのアプリケーションマニュアルのサイクル数を、標準のクロックで µs に直した値
TEST_CASE("chip waits presets: the manuals' cycles are covered")
{
    const ChipWaitCatalog cat = presets();

    // YM2608 (8MHz): アドレスの後 17、FM のデータの後 83、リズムの $10 のデータの後 576
    const auto opna = cat.forChip("OPNA");
    CHECK(opna.lookup(0, 0x28).afterAddressUs >= 2.125);
    CHECK(opna.lookup(0, 0x28).afterDataUs >= 10.375);
    CHECK(opna.lookup(1, 0xA0).afterDataUs >= 10.375);
    CHECK(opna.lookup(0, 0x10).afterDataUs >= 72);
    CHECK(opna.lookup(0, 0x11).afterDataUs >= 10.375);

    // YM2413 (3.58MHz): アドレスの後 12、データの後 84
    const auto opll = cat.forChip("OPLL");
    CHECK(opll.lookup(0, 0x30).afterAddressUs >= 3.36);
    CHECK(opll.lookup(0, 0x30).afterDataUs >= 23.47);

    // Y8950 (3.58MHz): アドレスの後 12、データの後 84。$00〜$1A のデータの後は 12
    const auto y8950 = cat.forChip("Y8950");
    CHECK(y8950.lookup(0, 0x20).afterAddressUs >= 3.36);
    CHECK(y8950.lookup(0, 0x20).afterDataUs >= 23.47);
    CHECK(y8950.lookup(0, 0x0F).afterDataUs >= 3.36);
    CHECK(y8950.lookup(0, 0x0F).afterDataUs < 23);
    CHECK(y8950.lookup(0, 0x1B).afterDataUs >= 23.47);
}

TEST_CASE("chip waits presets: every MSXGCA chip has its own entry")
{
    const ChipWaitCatalog waits = presets();
    const auto carts = hw::CartridgeCatalog::load(std::filesystem::path(FITOMHWIF_SOURCE_DIR) / "msxgca_cartridges.json");
    for (const auto& d : carts.cartridges())
        for (const auto& c : d.chips) {
            INFO(d.name << " " << c.chip);
            CHECK(waits.contains(c.chip));
        }
}

TEST_CASE("chip waits: an unlisted chip uses the default and ranges override per port")
{
    const ChipWaitCatalog cat = ChipWaitCatalog::parse(json::parse(R"({
        "default": { "after_address_us": 10, "after_data_us": 50 },
        "chips": [ { "chip": "X", "after_address_us": 1, "after_data_us": 2,
                     "registers": [ { "port": 1, "from": "0x10", "to": "0x1F", "after_data_us": 7 } ] } ] })"));
    const auto none = cat.forChip("NOT-LISTED");
    CHECK(none.lookup(0, 0).afterAddressUs == 10);
    CHECK(none.lookup(0, 0).afterDataUs == 50);
    CHECK_FALSE(cat.contains("NOT-LISTED"));

    const auto x = cat.forChip("X");
    CHECK(x.lookup(1, 0x10).afterDataUs == 7);
    CHECK(x.lookup(1, 0x1F).afterDataUs == 7);
    CHECK(x.lookup(1, 0x10).afterAddressUs == 1);  // 範囲に書いていない値はチップの値
    CHECK(x.lookup(1, 0x20).afterDataUs == 2);
    CHECK(x.lookup(0, 0x10).afterDataUs == 2);     // 別のポート
}

TEST_CASE("chip waits: malformed files are rejected")
{
    auto base = [] {
        return json::parse(R"({ "default": { "after_address_us": 10, "after_data_us": 50 },
            "chips": [ { "chip": "X", "after_address_us": 1, "after_data_us": 2,
                         "registers": [ { "port": 0, "from": 0, "to": 15, "after_data_us": 3 } ] } ] })");
    };
    CHECK_NOTHROW(ChipWaitCatalog::parse(base()));

    auto j = base();
    j.erase("default");
    CHECK_THROWS_AS(ChipWaitCatalog::parse(j), hw::HWError);

    j = base();
    j["chips"][0].erase("after_data_us");
    CHECK_THROWS_AS(ChipWaitCatalog::parse(j), hw::HWError);

    j = base();
    j["chips"][0]["after_data_us"] = 0x10000;
    CHECK_THROWS_AS(ChipWaitCatalog::parse(j), hw::HWError);

    j = base();
    j["chips"][0]["registers"][0]["from"] = 16;  // from > to
    CHECK_THROWS_AS(ChipWaitCatalog::parse(j), hw::HWError);

    j = base();
    j["chips"][0]["registers"].push_back(json::parse(R"({ "port": 0, "from": 15, "to": 20, "after_data_us": 1 })"));
    CHECK_THROWS_AS(ChipWaitCatalog::parse(j), hw::HWError);  // 重なる

    j = base();
    j["chips"][0]["registers"].push_back(json::parse(R"({ "port": 1, "from": 15, "to": 20, "after_data_us": 1 })"));
    CHECK_NOTHROW(ChipWaitCatalog::parse(j));  // 別のポートなら重ならない

    j = base();
    j["chips"][0]["registers"][0].erase("after_data_us");  // 上書きする値が無い
    CHECK_THROWS_AS(ChipWaitCatalog::parse(j), hw::HWError);

    j = base();
    j["chips"][0]["wait_us"] = 1;  // 知らないキー
    CHECK_THROWS_AS(ChipWaitCatalog::parse(j), hw::HWError);

    j = base();
    j["chips"].push_back(j["chips"][0]);
    CHECK_THROWS_AS(ChipWaitCatalog::parse(j), hw::HWError);
}

TEST_CASE("msxgca catalog: waits are no longer written in cartridge definitions")
{
    const auto j = json::parse(R"({"cartridges":[{"name":"C","chips":[{"chip":"OPLL","clock":3579545,"ports":[
        {"type":"latch","space":"io","address":"0x7C","data":"0x7D","wait_after_data_us":24}]}]}]})");
    CHECK_THROWS_AS(hw::CartridgeCatalog::parse(j), hw::HWError);
}

// 1.5Mbps の 8N1 で 1 バイトは 10 bit、6.67us
TEST_CASE("spfm light: stream time counts UART bytes and padding rounds up")
{
    CHECK(hw::SPFMLight::bytesToUs(0) == 0);
    CHECK(hw::SPFMLight::bytesToUs(3) == 20);
    CHECK(hw::SPFMLight::bytesToUs(150) == 1000);
    CHECK(hw::SPFMLight::nopCountFor(0) == 0);
    CHECK(hw::SPFMLight::nopCountFor(1) == 1);
    CHECK(hw::SPFMLight::nopCountFor(7) == 2);
    CHECK(hw::SPFMLight::nopCountFor(80) == 12);
    CHECK(hw::SPFMLight::bytesToUs(hw::SPFMLight::nopCountFor(24)) >= 24);
}
