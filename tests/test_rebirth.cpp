#include "AdpcmLoader.hpp"
#include "ChipWaits.hpp"
#include "RebirthModules.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

using hw::RebirthBusAdapter;
using hw::RebirthCatalog;
using json = nlohmann::json;

namespace {

// 書かれたものを順に覚えるだけのコントローラ
class Recorder final : public hw::HWControllerBase {
public:
    struct W {
        uint8_t slot, addr, data, a_high;
        bool operator==(const W& o) const
        {
            return std::tie(slot, addr, data, a_high) == std::tie(o.slot, o.addr, o.data, o.a_high);
        }
    };
    struct Pad {
        std::size_t afterWrites;  // その時点で記録済みの書き込みの数
        unsigned    us;
        bool operator==(const Pad& o) const { return afterWrites == o.afterWrites && us == o.us; }
    };
    std::vector<W>*   log    = nullptr;
    std::vector<Pad>* pads   = nullptr;
    int*              resets = nullptr;
    uint64_t*         now    = nullptr;  // 偽の流れの時刻。padUs だけが進める
    int*              discards = nullptr;

    void write(uint8_t slot, uint8_t addr, uint8_t data, uint8_t a_high = 0) override
    {
        log->push_back({slot, addr, data, a_high});
    }
    void reset(unsigned int) override { ++*resets; }
    [[nodiscard]] bool isOpen() const noexcept override { return true; }
    [[nodiscard]] uint64_t streamTimeUs() const override { return *now; }
    void padUs(unsigned us) override
    {
        pads->push_back({log->size(), us});
        *now += us;
    }
    void discardInput() override { ++*discards; }
};

RebirthCatalog presets()
{
    return RebirthCatalog::load(std::filesystem::path(FITOMHWIF_SOURCE_DIR) / "rebirth_modules.json");
}

struct Rig {
    std::vector<Recorder::W>           log;
    std::vector<Recorder::Pad>         pads;
    int                                resets = 0;
    uint64_t                           now    = 0;
    int                                discards = 0;
    std::unique_ptr<RebirthBusAdapter> bus;

    Rig(RebirthBusAdapter::Mode mode, std::map<uint8_t, std::vector<hw::RebirthPort>> ports,
        std::map<uint8_t, hw::ChipWaitTable> waits = {})
    {
        auto r    = std::make_unique<Recorder>();
        r->log    = &log;
        r->pads   = &pads;
        r->resets = &resets;
        r->now    = &now;
        r->discards = &discards;
        bus       = std::make_unique<RebirthBusAdapter>(std::move(r), mode, std::move(ports), std::move(waits));
    }
};

hw::ChipWaitCatalog presetWaits()
{
    return hw::ChipWaitCatalog::load(std::filesystem::path(FITOMHWIF_SOURCE_DIR) / "chip_waits.json");
}

const std::vector<hw::RebirthPort>& portsOf(const RebirthCatalog& cat, const char* module)
{
    const hw::RebirthModule* m = cat.find(module);
    REQUIRE(m != nullptr);
    return m->chips.at(0).ports;
}

} // namespace

// ─── 定義 ────────────────────────────────────────────────────────────────────

TEST_CASE("rebirth presets: chips, alternatives, clocks and ports")
{
    RebirthCatalog cat = presets();
    CHECK(cat.modules().size() == 11);

    struct Want {
        const char*              module;
        std::vector<std::string> chips;
        int                      clock;       // FITOM に渡す値
        unsigned                 ramKb;
        int                      ports;
    };
    // 値は利用者の情報と RE:Birth のモジュールの一覧のページから
    const Want wants[] = {
        {"RE1-YM2151",      {"OPM", "OPP", "OPZ"},               3579545,  0,   1},
        {"RE1-YMF262-M",    {"OPL3"},                            14318180, 0,   2},
        {"RE1-89XX",        {"PSG", "SSG", "EPSG"},              1789772,  0,   1},
        {"RE1-YM2612/3438", {"OPN2", "OPN2C"},                   8000000,  0,   2},
        {"RE1-Y8950",       {"Y8950"},                           3579545,  256, 1},
        {"RE1-YMF288M+",    {"OPN3", "OPN2L"},                   8000000,  0,   2},
        {"RE1-YM2608",      {"OPNA"},                            8000000,  256, 2},
        {"RE1-YM2608 SMD",  {"OPNA"},                            8000000,  256, 2},
        {"RE1-YM2203",      {"OPN"},                             8000000,  0,   1},
        {"RE1-YM2413",      {"OPLL", "OPLLX", "OPLL2", "OPLLP"}, 3579545,  0,   1},
        {"RE1-YM3812_3526", {"OPL2", "OPL"},                     3579545,  0,   1},
    };
    for (const auto& w : wants) {
        INFO(w.module);
        const hw::RebirthModule* m = cat.find(w.module);
        REQUIRE(m != nullptr);
        REQUIRE(m->chips.size() == 1);
        const auto& c = m->chips[0];
        CHECK(c.chips == w.chips);
        CHECK(m->clock / c.clockDivider == w.clock);
        CHECK(c.adpcmRamKb == w.ramKb);
        REQUIRE(c.ports.size() == static_cast<std::size_t>(w.ports));
        // A0〜A3 はチップにそのままつながる: A0 がアドレスとデータ、A1 が 2 つ目のポート
        for (int p = 0; p < w.ports; ++p) {
            CHECK(c.ports[p].address == 2 * p);
            CHECK(c.ports[p].data == 2 * p + 1);
        }
    }
    // 専用コマンドのモジュールと、回路図を待っている SN76489 は定義しない
    for (const char* name : {"SPW2", "RE1-EXT-MSCCX+", "RE1-SN76489"}) CHECK(cat.find(name) == nullptr);
}

TEST_CASE("rebirth: the profile's chip picks what is mounted")
{
    RebirthCatalog cat = presets();
    const hw::RebirthModule* opm = cat.find("RE1-YM2151");
    REQUIRE(opm != nullptr);
    CHECK(opm->choose("").chip == "OPM");
    CHECK(opm->choose("OPM").chip == "OPM");
    CHECK(opm->choose("OPP").chip == "OPP");
    CHECK(opm->choose("OPZ").chip == "OPZ");
    CHECK_THROWS_AS(opm->choose("OPN"), hw::HWError);
    CHECK(cat.find("RE1-89XX")->choose("SSG").chip == "SSG");
    CHECK(cat.find("RE1-89XX")->choose("EPSG").chip == "EPSG");
}

TEST_CASE("rebirth catalog: malformed definitions are rejected")
{
    auto base = [] {
        return json::parse(R"({"modules":[{"name":"M","clock":3579545,"chips":[
            {"chip":"OPM","alternatives":["OPP"],"ports":[{"address":0,"data":1}]}]}]})");
    };
    CHECK_NOTHROW(RebirthCatalog::parse(base()));

    auto j = base();
    j["modules"][0]["chips"][0]["ports"][0]["address"] = 16;  // A3〜A0 に収まらない
    CHECK_THROWS_AS(RebirthCatalog::parse(j), hw::HWError);

    j = base();
    j["modules"][0]["chips"][0]["ports"][0]["data"] = 0;  // アドレスと同じ番地
    CHECK_THROWS_AS(RebirthCatalog::parse(j), hw::HWError);

    j = base();
    j["modules"][0].erase("clock");
    CHECK_THROWS_AS(RebirthCatalog::parse(j), hw::HWError);

    j = base();
    j["modules"][0]["clock"] = 0;
    CHECK_THROWS_AS(RebirthCatalog::parse(j), hw::HWError);

    j = base();
    j["modules"][0]["chips"][0]["alternatives"] = json::array({"OPM"});  // 既定と重なる
    CHECK_THROWS_AS(RebirthCatalog::parse(j), hw::HWError);

    j = base();
    j["modules"][0]["chips"][0]["clock_divider"] = 0;
    CHECK_THROWS_AS(RebirthCatalog::parse(j), hw::HWError);

    j = base();
    j["modules"][0]["chips"][0]["adpcm_ram_kb"] = 257;
    CHECK_THROWS_AS(RebirthCatalog::parse(j), hw::HWError);

    j = base();
    j["modules"][0]["chips"][0]["chips"] = "OPM";  // 綴りの誤り
    CHECK_THROWS_AS(RebirthCatalog::parse(j), hw::HWError);

    j = base();
    j["modules"].push_back(j["modules"][0]);
    CHECK_THROWS_AS(RebirthCatalog::parse(j), hw::HWError);
}

// ─── バスの書き込み ──────────────────────────────────────────────────────────

TEST_CASE("rebirth bus: a register write becomes address then data on the module's A lines")
{
    RebirthCatalog cat = presets();
    Rig rig(RebirthBusAdapter::Mode::Bus, {{2, portsOf(cat, "RE1-YM2608")}});
    rig.bus->write(2, 0x28, 0xF0, 0);
    rig.bus->write(2, 0x10, 0x55, 1);
    const std::vector<Recorder::W> want = {
        {2, 0, 0x28, 0}, {2, 1, 0xF0, 0},  // ポート 0: A1 = 0
        {2, 2, 0x10, 0}, {2, 3, 0x55, 0},  // ポート 1: A1 = 1
    };
    CHECK(rig.log == want);
    CHECK_THROWS_AS(rig.bus->write(2, 0x00, 0x00, 2), hw::HWError);  // OPNA にポート 2 は無い
    CHECK_THROWS_AS(rig.bus->write(0, 0x00, 0x00, 0), hw::HWError);  // スロット 0 にモジュールが無い
}

TEST_CASE("rebirth bus: writeBlock keeps the full register number")
{
    RebirthCatalog cat = presets();
    Rig rig(RebirthBusAdapter::Mode::Bus, {{0, portsOf(cat, "RE1-YM2151")}});
    const uint8_t data[] = {0x11, 0x22};
    rig.bus->writeBlock(0, 0x20, data, 2);
    const std::vector<Recorder::W> want = {{0, 0, 0x20, 0}, {0, 1, 0x11, 0}, {0, 0, 0x21, 0}, {0, 1, 0x22, 0}};
    CHECK(rig.log == want);
}

TEST_CASE("rebirth spfm light: the register goes through and the port becomes A1")
{
    RebirthCatalog cat = presets();
    Rig rig(RebirthBusAdapter::Mode::SpfmLight, {{1, portsOf(cat, "RE1-YMF262-M")}});
    rig.bus->write(1, 0x05, 0x01, 1);
    rig.bus->write(1, 0xB0, 0x20, 0);
    const std::vector<Recorder::W> want = {{1, 0x05, 0x01, 0x02}, {1, 0xB0, 0x20, 0x00}};
    CHECK(rig.log == want);

    std::vector<hw::RebirthPort> odd = {{1, 2}};
    auto r = std::make_unique<Recorder>();
    CHECK_THROWS_AS(RebirthBusAdapter(std::move(r), RebirthBusAdapter::Mode::SpfmLight, {{0, odd}}, {}), hw::HWError);
}

// ─── 書き込みの後の待ち ──────────────────────────────────────────────────────

// 期待値は YM2608 のアプリケーションマニュアル 14 頁のサイクル数を 8MHz で µs に直した値:
// アドレスの後 17 (2.125us)、FM のデータの後 83 (10.375us)、リズムの $10 のデータの後 576 (72us)
TEST_CASE("rebirth bus: the OPNA's waits come from the chip table")
{
    RebirthCatalog cat = presets();
    Rig rig(RebirthBusAdapter::Mode::Bus, {{0, portsOf(cat, "RE1-YM2608")}}, {{0, presetWaits().forChip("OPNA")}});
    rig.bus->write(0, 0x28, 0xF0, 0);  // FM のキーオン
    rig.bus->write(0, 0x10, 0x01, 0);  // リズムのキーオン
    rig.bus->write(0, 0x11, 0x3F, 0);
    REQUIRE(rig.log.size() == 6);
    REQUIRE(rig.pads.size() == 5);
    // アドレスとデータの間
    for (int i : {0, 2, 4}) {
        CHECK(rig.pads[i].afterWrites == static_cast<std::size_t>(i + 1));
        CHECK(rig.pads[i].us >= 2.125);
    }
    // 次の書き込みの前
    CHECK(rig.pads[1].afterWrites == 2);
    CHECK(rig.pads[1].us >= 10.375);
    CHECK(rig.pads[3].afterWrites == 4);
    CHECK(rig.pads[3].us >= 72);
}

TEST_CASE("rebirth bus: time spent on another chip counts toward the wait")
{
    RebirthCatalog cat = presets();
    const hw::ChipWaitCatalog waits = presetWaits();
    Rig rig(RebirthBusAdapter::Mode::Bus, {{0, portsOf(cat, "RE1-YM2413")}, {1, portsOf(cat, "RE1-YM2151")}},
            {{0, waits.forChip("OPLL")}, {1, waits.forChip("OPM")}});
    const unsigned opllData = waits.forChip("OPLL").base.afterDataUs;
    rig.bus->write(0, 0x30, 0x00);
    rig.pads.clear();
    rig.now += opllData;              // 別のチップへの書き込みで、その分の時間が経った
    rig.bus->write(1, 0x08, 0x00);    // OPM：OPLL の待ちには関わらない
    rig.bus->write(0, 0x31, 0x00);    // OPLL：待ちはもう満ちている
    for (const auto& p : rig.pads) CHECK(p.us != opllData);
    CHECK(std::none_of(rig.pads.begin(), rig.pads.end(), [&](const Recorder::Pad& p) { return p.afterWrites == 4; }));
}

TEST_CASE("rebirth bus: a slot without a table is not delayed")
{
    RebirthCatalog cat = presets();
    Rig rig(RebirthBusAdapter::Mode::Bus, {{0, portsOf(cat, "RE1-YM2151")}});
    rig.bus->write(0, 0x08, 0x00);
    rig.bus->write(0, 0x08, 0x01);
    CHECK(rig.pads.empty());
}

TEST_CASE("rebirth spfm light: only the wait after data can be inserted")
{
    RebirthCatalog cat = presets();
    Rig rig(RebirthBusAdapter::Mode::SpfmLight, {{0, portsOf(cat, "RE1-YM2413")}}, {{0, presetWaits().forChip("OPLL")}});
    rig.bus->write(0, 0x30, 0x00);
    rig.bus->write(0, 0x31, 0x00);
    REQUIRE(rig.log.size() == 2);
    REQUIRE(rig.pads.size() == 1);
    CHECK(rig.pads[0].afterWrites == 1);
    CHECK(rig.pads[0].us >= 23.47);  // YM2413：データの後 84 サイクル (3.58MHz で約 23.47us)
}

TEST_CASE("rebirth bus: ADPCM of the OPNA module goes to port 1")
{
    RebirthCatalog cat = presets();
    Rig rig(RebirthBusAdapter::Mode::Bus, {{0, portsOf(cat, "RE1-YM2608")}});
    std::vector<hw::AdpcmVoice> voices(128);
    const uint8_t data[4] = {1, 2, 3, 4};
    hw::loadAdpcmDelta(*rig.bus, 0, hw::ChipAdpcmRegmap::opna(), voices, 0, data, 4);
    REQUIRE(rig.log.size() >= 2);
    for (const auto& w : rig.log) {
        INFO(int(w.addr));
        CHECK((w.addr == 2 || w.addr == 3));  // ADPCM-B はポート 1 の側
    }
    CHECK(rig.log[0] == Recorder::W{0, 2, 0x10, 0});  // フラグのレジスタ
}

TEST_CASE("rebirth bus: reset reaches the controller")
{
    RebirthCatalog cat = presets();
    Rig rig(RebirthBusAdapter::Mode::Bus, {{0, portsOf(cat, "RE1-YM2151")}});
    rig.bus->reset(10);
    CHECK(rig.resets == 1);
}

// プラグインは変換層だけを見て呼ぶ。渡らないと、RE1 の受信が満杯のままになる
TEST_CASE("rebirth bus: discarding the unread input reaches the controller")
{
    RebirthCatalog cat = presets();
    Rig rig(RebirthBusAdapter::Mode::Bus, {{0, portsOf(cat, "RE1-YM2151")}});
    rig.bus->discardInput();
    CHECK(rig.discards == 1);
    CHECK(rig.log.empty());
    CHECK(rig.pads.empty());
}

// ─── プロファイルのサンプル ──────────────────────────────────────────────────

TEST_CASE("profile example: reads as JSON and its modules resolve")
{
    std::ifstream ifs(std::filesystem::path(FITOMHWIF_SOURCE_DIR) / "fitom_hw_profile.example.json");
    REQUIRE(ifs);
    json root;
    REQUIRE_NOTHROW(root = json::parse(ifs, nullptr, true, true));
    RebirthCatalog cat = presets();
    int modules = 0;
    for (const auto& iface : root.at("interfaces")) {
        const std::string type = iface.at("type").get<std::string>();
        INFO(type);
        if (type == "SPFM_TOWER") CHECK_FALSE(iface.contains("slots"));
        for (const auto& slot : iface.value("slots", json::array())) CHECK_FALSE(slot.contains("adpcm_type"));
        if (type != "RE1" && type != "RE4" && type != "SPFM_LIGHT") continue;
        for (const auto& slot : iface.at("slots")) {
            const std::string name = slot.at("module").get<std::string>();
            INFO(type << " " << name);
            const hw::RebirthModule* m = cat.find(name);
            REQUIRE(m != nullptr);
            CHECK_NOTHROW(m->choose(slot.value("chip", "")));
            ++modules;
        }
    }
    CHECK(modules == 6);
}
