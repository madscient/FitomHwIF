#include "AdpcmLoader.hpp"
#include "ChipWaits.hpp"
#include "MSXGCAController.hpp"
#include "fake/FakeMga.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <memory>
#include <string>
#include <tuple>
#include <utility>

using hw::BusSpace;
using hw::CartridgeCatalog;
using hw::MSXGCAController;
using hw::MSXGCASlotConfig;
using fake::BusOp;
using fake::FakeMga;
using json = nlohmann::json;

namespace {

// コントローラは閉じるときにポートを捨てる。閉じた後も偽物の記録を読めるよう、共有して渡す
class SharedPort final : public hw::SerialPort {
public:
    explicit SharedPort(std::shared_ptr<FakeMga> f) : f_(std::move(f)) {}
    void write(const uint8_t* d, std::size_t n) override { f_->write(d, n); }
    std::size_t read(uint8_t* b, std::size_t n, std::chrono::milliseconds t) override { return f_->read(b, n, t); }

private:
    std::shared_ptr<FakeMga> f_;
};

MSXGCAController::Options fastOptions()
{
    MSXGCAController::Options o;
    o.responseTimeout = std::chrono::milliseconds(500);
    o.resyncQuiet     = std::chrono::milliseconds(5);
    return o;
}

CartridgeCatalog presets()
{
    return CartridgeCatalog::load(std::filesystem::path(FITOMHWIF_SOURCE_DIR) / "msxgca_cartridges.json");
}

hw::ChipWaitCatalog presetWaits()
{
    return hw::ChipWaitCatalog::load(std::filesystem::path(FITOMHWIF_SOURCE_DIR) / "chip_waits.json");
}

// chip が空なら、カートリッジの最初のチップ。待ちはプリセットの chip_waits.json から引く
MSXGCASlotConfig slotOf(const CartridgeCatalog& cat, const std::string& name, const std::string& chip = "",
                        uint8_t slotNo = 0, int cartridgeSlot = 1)
{
    const hw::CartridgeDef* d = cat.find(name);
    REQUIRE(d != nullptr);
    MSXGCASlotConfig c;
    c.slotNo        = slotNo;
    c.cartridgeSlot = cartridgeSlot;
    c.cartridge     = *d;
    c.chipIndex     = chip.empty() ? 0 : d->chipIndex(chip);
    c.waits         = presetWaits().forChip(c.chip().chip);
    return c;
}

std::unique_ptr<MSXGCAController> open(const std::shared_ptr<FakeMga>& f, std::vector<MSXGCASlotConfig> slots,
                                       MSXGCAController::Options o = fastOptions())
{
    return std::make_unique<MSXGCAController>(std::make_unique<SharedPort>(f), "FAKE", std::move(slots), o);
}

std::vector<BusOp> writes(FakeMga& f)
{
    auto lk = f.lock();
    std::vector<BusOp> w;
    for (const auto& op : f.bus)
        if (op.kind == BusOp::Kind::Write) w.push_back(op);
    return w;
}

bool isWrite(const BusOp& op, bool mem, uint16_t address, uint8_t data)
{
    return op.kind == BusOp::Kind::Write && op.mem == mem && op.address == address && op.data == data;
}

} // namespace

// ─── カートリッジの定義 ──────────────────────────────────────────────────────

TEST_CASE("presets: every listed cartridge parses")
{
    CartridgeCatalog cat = presets();
    const char* names[] = {"MSE", "MSE+FM-PAC", "MSE+FS-CA1", "MSE+SFG-01", "MSE+SFG-05",
                           "MSE+Makoto", "MSE+MoonSound", "MSE+SCC", "MSE+SCC+", "Y8960", "MSE+Y8960",
                           "MSE+AudioWave"};
    for (const char* name : names) {
        INFO(name);
        CHECK(cat.find(name) != nullptr);
    }
    CHECK(cat.cartridges().size() == 12);
    // MSE 単体だけが SCHK を要求しない（SW1-2 を短絡しないので、MGA が検出しない）
    for (const auto& d : cat.cartridges()) {
        INFO(d.name);
        CHECK(d.slotDetect == (d.name != "MSE"));
    }
    // 電源を入れた後に BIOS を写す Y8960 だけが、初期化の書き込みの前に待つ
    for (const auto& d : cat.cartridges()) {
        INFO(d.name);
        const bool y8960 = d.name == "Y8960" || d.name == "MSE+Y8960";
        CHECK(d.powerOnWaitMs == (y8960 ? 1000u : 0u));
    }
    // MGA に直接挿して使えないカートリッジは、単体では定義しない
    for (const char* name : {"FM-PAC", "FS-CA1", "SFG-01", "SFG-05", "Makoto", "MoonSound", "SCC", "SCC+", "AudioWave"}) {
        INFO(name);
        CHECK(cat.find(name) == nullptr);
    }
}

TEST_CASE("presets: register map of each cartridge")
{
    CartridgeCatalog cat = presets();
    auto chipOf = [&](const char* cart, const char* chip) -> const hw::CartridgeChip& {
        const hw::CartridgeDef* d = cat.find(cart);
        REQUIRE(d != nullptr);
        return d->chips.at(d->chipIndex(chip));
    };

    // MSE の 2 チップはどの組み合わせでも同じ
    for (const char* name : {"MSE", "MSE+FM-PAC", "MSE+FS-CA1", "MSE+SFG-01", "MSE+SFG-05",
                             "MSE+Makoto", "MSE+MoonSound", "MSE+SCC", "MSE+SCC+", "MSE+Y8960", "MSE+AudioWave"}) {
        INFO(name);
        const auto& opll = chipOf(name, "MSE/OPLL");
        CHECK(opll.chip == "OPLL");
        CHECK(opll.ports.at(0).space == BusSpace::Io);
        CHECK(opll.ports.at(0).address == 0x7C);
        CHECK(opll.ports.at(0).data == 0x7D);
        const auto& ssg = chipOf(name, "MSE/SSG");
        CHECK(ssg.chip == "SSG");
        CHECK(ssg.ports.at(0).space == BusSpace::Io);
        CHECK(ssg.ports.at(0).address == 0xA0);
        CHECK(ssg.ports.at(0).data == 0xA1);
    }

    const auto& fmpac = chipOf("MSE+FM-PAC", "FM-PAC/OPLL");
    CHECK(fmpac.ports.at(0).space == BusSpace::Mem);
    CHECK(fmpac.ports.at(0).address == 0x7FF4);
    CHECK(fmpac.ports.at(0).data == 0x7FF5);

    const auto* ca1 = cat.find("MSE+FS-CA1");
    REQUIRE(ca1->init.size() == 1);
    CHECK(ca1->init[0].space == BusSpace::Mem);
    CHECK(ca1->init[0].address == 0x7FFF);
    CHECK(ca1->init[0].data == 0x01);
    CHECK(chipOf("MSE+FS-CA1", "Y8950").ports.at(0).address == 0xC0);

    // AudioWave は FS-CA1 と同じ配置
    {
        const auto* aw = cat.find("MSE+AudioWave");
        REQUIRE(aw != nullptr);
        REQUIRE(aw->init.size() == 1);
        CHECK(aw->init[0].space == BusSpace::Mem);
        CHECK(aw->init[0].address == 0x7FFF);
        CHECK(aw->init[0].data == 0x01);
        const auto& y = chipOf("MSE+AudioWave", "Y8950");
        CHECK(y.name == "AudioWave/Y8950");
        CHECK(y.ports.at(0).space == BusSpace::Io);
        CHECK(y.ports.at(0).address == 0xC0);
        CHECK(y.ports.at(0).data == 0xC1);
        CHECK(y.adpcmRamKb == 256);
        CHECK(aw->chips.size() == 3);
    }

    for (const char* name : {"MSE+SFG-01", "MSE+SFG-05"}) {
        INFO(name);
        CHECK(chipOf(name, "OPM").ports.at(0).space == BusSpace::Mem);
        CHECK(chipOf(name, "OPM").ports.at(0).address == 0x3FF0);
    }

    {
        const auto& opl4 = chipOf("MSE+MoonSound", "OPL4");
        REQUIRE(opl4.ports.size() == 3);
        CHECK(opl4.ports[0].address == 0xC4);
        CHECK(opl4.ports[1].address == 0xC6);
        CHECK(opl4.ports[2].address == 0x7E);
    }

    const auto& opna = chipOf("MSE+Makoto", "OPNA");
    REQUIRE(opna.ports.size() == 2);
    CHECK(opna.ports[0].address == 0x14);
    CHECK(opna.ports[1].address == 0x16);

    CHECK(chipOf("MSE+SCC", "SCC").ports.at(0).address == 0x9800);
    CHECK(chipOf("MSE+SCC+", "SCCP").ports.at(0).address == 0xB800);

    // Y8960 は MSE の OPLL と I/O が重なるので、どの構成でもメモリの窓で書く
    for (const char* name : {"Y8960", "MSE+Y8960"}) {
        INFO(name);
        const auto* d = cat.find(name);
        REQUIRE(d->init.size() == 1);
        CHECK(d->init[0].space == BusSpace::Mem);
        CHECK(d->init[0].address == 0x9000);
        CHECK(d->init[0].data == 0x3F);
        const std::tuple<const char*, uint16_t, uint16_t> latches[] = {
            {"OPLLEX", 0x7FF4, 0x7FF5}, {"OPL2EX", 0x7FF2, 0x7FF3}, {"SSGEX", 0x7FF0, 0x7FF1},
            {"OPM", 0x7FFB, 0x7FFC}};
        for (const auto& [chip, address, data] : latches) {
            INFO(chip);
            const auto& c = chipOf(name, chip);
            REQUIRE(c.ports.size() == 1);
            CHECK(c.ports[0].kind == hw::ChipPort::Kind::Latch);
            CHECK(c.ports[0].space == BusSpace::Mem);
            CHECK(c.ports[0].address == address);
            CHECK(c.ports[0].data == data);
        }
        // SCCEX の定位 (FITOM のチップ基準の 100h-104h) は、ポート 1 の窓
        const auto& scc = chipOf(name, "SCCEX");
        REQUIRE(scc.ports.size() == 2);
        CHECK(scc.ports[0].kind == hw::ChipPort::Kind::Window);
        CHECK(scc.ports[0].address == 0x9800);
        CHECK(scc.ports[0].size == 0x100);
        CHECK(scc.ports[1].kind == hw::ChipPort::Kind::Window);
        CHECK(scc.ports[1].address == 0x9900);
        CHECK(scc.ports[1].size == 0x05);
    }
}

TEST_CASE("presets: clocks, with and without the profile's slot_clock")
{
    CartridgeCatalog cat = presets();
    auto clockOf = [&](const char* cart, const char* chip, int slotClock) {
        const hw::CartridgeDef* d = cat.find(cart);
        REQUIRE(d != nullptr);
        return d->chipClock(d->chipIndex(chip), slotClock);
    };
    // スロットのクロックで動くチップ
    const std::pair<const char*, const char*> onSlot[] = {
        {"MSE", "MSE/OPLL"}, {"MSE+FM-PAC", "FM-PAC/OPLL"}, {"MSE+FS-CA1", "Y8950"},
        {"MSE+SFG-01", "OPM"}, {"MSE+SFG-05", "OPM"}, {"MSE+SCC", "SCC"}, {"MSE+SCC+", "SCCP"}};
    for (const auto& [cart, chip] : onSlot) {
        INFO(cart << " " << chip);
        CHECK(clockOf(cart, chip, 0) == 3579545);
        CHECK(clockOf(cart, chip, 4000000) == 4000000);
    }
    // YMZ294 は内部で 2 分周するので、FITOM には半分を渡す
    CHECK(clockOf("MSE+FS-CA1", "MSE/SSG", 0) == 1789772);
    CHECK(clockOf("MSE+FS-CA1", "MSE/SSG", 4000000) == 2000000);
    // 自前のクロックは slot_clock に左右されない
    CHECK(clockOf("MSE+Makoto", "OPNA", 0) == 8000000);
    CHECK(clockOf("MSE+Makoto", "OPNA", 4000000) == 8000000);
    CHECK(clockOf("MSE+MoonSound", "OPL4", 4000000) == 33868800);
    CHECK(clockOf("MSE+MoonSound", "OPL4", 0) == 33868800);
    CHECK(clockOf("MSE+AudioWave", "Y8950", 0) == 3579545);
    CHECK(clockOf("MSE+AudioWave", "Y8950", 4000000) == 3579545);
    CHECK_FALSE(cat.find("Y8960")->usesSlotClock());
    // Y8960 は自前のクロック。SSG 部には YM2149 のクロック (単体の SSG と同じ意味) を渡す
    for (const char* cart : {"Y8960", "MSE+Y8960"}) {
        INFO(cart);
        for (int slotClock : {0, 4000000}) {
            CHECK(clockOf(cart, "OPLLEX", slotClock) == 3579545);
            CHECK(clockOf(cart, "OPL2EX", slotClock) == 3579545);
            CHECK(clockOf(cart, "SSGEX", slotClock) == 1789772);
            CHECK(clockOf(cart, "SCCEX", slotClock) == 3579545);
            CHECK(clockOf(cart, "OPM", slotClock) == 3579545);
        }
    }
    CHECK_FALSE(cat.find("Y8960")->usesSlotClock());
    CHECK(clockOf("MSE+Y8960", "MSE/OPLL", 4000000) == 4000000);
}

TEST_CASE("catalog: a chip is chosen by its name, or by its type when only one has it")
{
    CartridgeCatalog cat = presets();
    const hw::CartridgeDef* d = cat.find("MSE+FM-PAC");
    REQUIRE(d != nullptr);
    CHECK(d->chipIndex("MSE/OPLL") == 0);
    CHECK(d->chipIndex("MSE/SSG") == 1);
    CHECK(d->chipIndex("FM-PAC/OPLL") == 2);
    CHECK(d->chipIndex("SSG") == 1);
    CHECK_THROWS_AS(d->chipIndex("OPLL"), hw::HWError);  // 2 つあって決まらない
    CHECK_THROWS_AS(d->chipIndex("OPM"), hw::HWError);
    CHECK(cat.find("MSE+MoonSound")->chipIndex("OPL4") == 2);
}

TEST_CASE("catalog: malformed definitions are rejected")
{
    auto base = [] {
        return json::parse(R"({"cartridges":[{"name":"X","chips":[{"chip":"OPLL","clock":3579545,
            "ports":[{"type":"latch","space":"io","address":"0x7C","data":"0x7D"}]}]}]})");
    };
    CHECK_NOTHROW(CartridgeCatalog::parse(base()));

    auto j = base();
    j["cartridges"][0]["chips"][0]["ports"][0]["adress"] = 1;
    CHECK_THROWS_AS(CartridgeCatalog::parse(j), hw::HWError);

    j = base();
    j["cartridges"][0]["chips"][0]["ports"][0]["address"] = "7C";
    CHECK_THROWS_AS(CartridgeCatalog::parse(j), hw::HWError);

    j = base();
    j["cartridges"][0]["chips"][0]["ports"][0] = json::parse(R"({"type":"window","space":"mem","base":"0xFF80","size":"0x100"})");
    CHECK_THROWS_AS(CartridgeCatalog::parse(j), hw::HWError);

    j = base();
    j["cartridges"].push_back(j["cartridges"][0]);
    CHECK_THROWS_AS(CartridgeCatalog::parse(j), hw::HWError);

    j = base();
    j["_comment"] = "ignored";
    j["cartridges"][0]["_note"] = "ignored";
    CHECK_NOTHROW(CartridgeCatalog::parse(j));

    j = base();
    CHECK(CartridgeCatalog::parse(j).cartridges()[0].slotDetect);
    j["cartridges"][0]["slot_detect"] = false;
    CHECK_FALSE(CartridgeCatalog::parse(j).cartridges()[0].slotDetect);
    j["cartridges"][0]["slot_detect"] = 0;
    CHECK_THROWS_AS(CartridgeCatalog::parse(j), hw::HWError);
    j["cartridges"][0]["slot_detect"] = "false";
    CHECK_THROWS_AS(CartridgeCatalog::parse(j), hw::HWError);
}

TEST_CASE("catalog: slot clock and chip names are checked")
{
    auto base = [] {
        return json::parse(R"({"cartridges":[{"name":"X","slot_clock":3579545,"chips":[
            {"name":"A/OPLL","chip":"OPLL","clock":"slot",
             "ports":[{"type":"latch","space":"io","address":"0x7C","data":"0x7D"}]},
            {"name":"B/OPLL","chip":"OPLL","clock":3579545,
             "ports":[{"type":"latch","space":"mem","address":"0x7FF4","data":"0x7FF5"}]}]}]})");
    };
    CHECK_NOTHROW(CartridgeCatalog::parse(base()));

    auto j = base();
    j["cartridges"][0].erase("slot_clock");  // スロットのクロックで動くチップがあるのに値が無い
    CHECK_THROWS_AS(CartridgeCatalog::parse(j), hw::HWError);

    j = base();
    j["cartridges"][0]["chips"][0]["clock"] = 3579545;  // スロットのクロックで動くチップが無いのに値がある
    CHECK_THROWS_AS(CartridgeCatalog::parse(j), hw::HWError);

    j = base();
    j["cartridges"][0]["chips"][1]["clock_divider"] = 2;  // 自前のクロックに分周は書けない
    CHECK_THROWS_AS(CartridgeCatalog::parse(j), hw::HWError);

    j = base();
    j["cartridges"][0]["chips"][0]["clock_divider"] = 0;
    CHECK_THROWS_AS(CartridgeCatalog::parse(j), hw::HWError);

    j = base();
    j["cartridges"][0]["chips"][1]["name"] = "A/OPLL";
    CHECK_THROWS_AS(CartridgeCatalog::parse(j), hw::HWError);

    j = base();
    j["cartridges"][0]["chips"][0].erase("name");
    j["cartridges"][0]["chips"][1].erase("name");  // 名前を省くと chip が名前になり、重なる
    CHECK_THROWS_AS(CartridgeCatalog::parse(j), hw::HWError);

    j = base();
    j["cartridges"][0]["chips"][0]["clock"] = "slow";
    CHECK_THROWS_AS(CartridgeCatalog::parse(j), hw::HWError);
}

// ─── スクリプトの符号 ───────────────────────────────────────────────────────

TEST_CASE("script: encoding follows com_command.md")
{
    hw::MgaScript s;
    s.write(BusSpace::Mem, 0x7FF4, 0x10);
    s.write(BusSpace::Io, 0xC0, 0x20);
    s.waitUs(24);
    s.pollUntilClear({BusSpace::Io, 0xC4, 0x01});
    s.end();
    const std::vector<uint8_t> want = {
        0x02, 0x7F, 0xF4, 0x10,
        0x04, 0x00, 0xC0, 0x20,
        0x05, 0x00, 0x18, 0x00,
        0x03, 0x00, 0xC4, 0x00,
        0x07, 0x00, 0x00, 0x01,
        0x0A, 0x00, 0x00, 0xFE,
        0xFF, 0x00, 0x00, 0x00,
    };
    CHECK(s.bytes() == want);
    CHECK_THROWS(s.jumpBack(0));
    CHECK_THROWS(s.jumpBack(129));
}

// ─── 開く・閉じる ───────────────────────────────────────────────────────────

TEST_CASE("open: resync, check cartridge, power on, init writes; close: power off")
{
    auto f = std::make_shared<FakeMga>();
    f->preload("leftover of a previous run\nOK\n");
    CartridgeCatalog cat = presets();
    {
        auto c = open(f, {slotOf(cat, "MSE+FS-CA1", "FS-CA1/Y8950")});
        CHECK(c->isOpen());
        auto lk = f->lock();
        REQUIRE(f->commands.size() >= 4);
        CHECK(f->commands[0] == "HVER");
        CHECK(f->commands[1] == "SCHK");
        CHECK(f->commands[2] == "SPON");
        CHECK(f->commands[3] == "SRST");
        CHECK(f->resets == 1);
        // init の書き込み (BSCR) がリセットより後にあること
        auto firstScript = std::find_if(f->commands.begin(), f->commands.end(),
            [](const std::string& s) { return s.rfind("BSCR", 0) == 0; });
        REQUIRE(firstScript != f->commands.end());
        CHECK(firstScript - f->commands.begin() > 3);
        CHECK(f->powered);
    }
    auto w = writes(*f);
    REQUIRE(w.size() == 1);
    CHECK(isWrite(w[0], true, 0x7FFF, 0x01));
    CHECK(w[0].slot == 1);
    auto lk = f->lock();
    CHECK_FALSE(f->powered);
    CHECK(f->commands.back() == "SPOFF");
}

namespace {

// 前の実行が BRCV の本体の途中で書けなくなった MGA。本体の残りを待ち、届いたものを本体として食べる
void leaveWaitingForBody(FakeMga& f, unsigned length, std::size_t sent)
{
    char head[32];
    std::snprintf(head, sizeof(head), "BRCV,0,%X\r\n", length);
    f.write(reinterpret_cast<const uint8_t*>(head), std::strlen(head));
    const std::vector<uint8_t> body(sent, 0x04);
    if (!body.empty()) f.write(body.data(), body.size());
}

bool inOrder(const std::vector<std::string>& v, std::initializer_list<const char*> want)
{
    auto it = v.begin();
    for (const char* w : want) {
        it = std::find(it, v.end(), w);
        if (it == v.end()) return false;
        ++it;
    }
    return true;
}

} // namespace

TEST_CASE("open: an MGA waiting for the rest of a BRCV body is filled and opens")
{
    CartridgeCatalog cat = presets();
    SECTION("part of the body arrived")
    {
        auto f = std::make_shared<FakeMga>();
        leaveWaitingForBody(*f, 0x200, 100);
        auto c = open(f, {slotOf(cat, "MSE", "MSE/OPLL")});
        CHECK(c->isOpen());
        auto lk = f->lock();
        CHECK(inOrder(f->commands, {"BRCV,0,200", "HVER", "SPON", "SRST"}));
        CHECK(f->powered);
    }
    SECTION("the largest leftover the plugin can leave: a whole region")
    {
        auto f = std::make_shared<FakeMga>();
        leaveWaitingForBody(*f, MSXGCAController::kRegionSize, 0);
        auto c = open(f, {slotOf(cat, "MSE", "MSE/OPLL")});
        CHECK(c->isOpen());
        auto lk = f->lock();
        CHECK(inOrder(f->commands, {"BRCV,0,800", "HVER", "SPON"}));
    }
}

TEST_CASE("open: an MGA that does not answer even after the fill fails before power on")
{
    CartridgeCatalog cat = presets();
    SECTION("a leftover larger than a region")
    {
        auto f = std::make_shared<FakeMga>();
        leaveWaitingForBody(*f, 0x1000, 0);
        CHECK_THROWS_AS(open(f, {slotOf(cat, "MSE", "MSE/OPLL")}), hw::HWError);
        auto lk = f->lock();
        CHECK(std::find(f->commands.begin(), f->commands.end(), "SPON") == f->commands.end());
    }
    SECTION("no answer at all")
    {
        auto f = std::make_shared<FakeMga>();
        f->respond = false;
        CHECK_THROWS_AS(open(f, {slotOf(cat, "MSE", "MSE/OPLL")}), hw::HWError);
        auto lk = f->lock();
        CHECK(f->commands.empty());
    }
}

TEST_CASE("open: missing cartridge stops before power on")
{
    auto f = std::make_shared<FakeMga>();
    f->schk = "0000";
    CartridgeCatalog cat = presets();
    CHECK_THROWS_AS(open(f, {slotOf(cat, "MSE+FM-PAC", "FM-PAC/OPLL")}), hw::HWError);
    auto lk = f->lock();
    CHECK(std::find(f->commands.begin(), f->commands.end(), "SPON") == f->commands.end());
}

TEST_CASE("open: a cartridge without slot_detect opens although SCHK sees nothing")
{
    auto f = std::make_shared<FakeMga>();
    f->schk = "0000";
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "MSE", "MSE/OPLL")});
    CHECK(c->isOpen());
    auto lk = f->lock();
    CHECK(f->powered);
    CHECK(std::find(f->commands.begin(), f->commands.end(), "SCHK") == f->commands.end());
}

TEST_CASE("open: SCHK still checks the slots whose cartridge asks for it")
{
    CartridgeCatalog cat = presets();
    auto slots = [&] {
        return std::vector<MSXGCASlotConfig>{slotOf(cat, "MSE", "MSE/OPLL", 0, 1),
                                             slotOf(cat, "MSE+FM-PAC", "FM-PAC/OPLL", 1, 2)};
    };
    {
        auto f = std::make_shared<FakeMga>();
        f->schk = "0000";
        CHECK_THROWS_AS(open(f, slots()), hw::HWError);
        auto lk = f->lock();
        CHECK(std::find(f->commands.begin(), f->commands.end(), "SPON") == f->commands.end());
    }
    {
        // スロット 2 だけ挿してある。スロット 1 の MSE は検出を要求しない
        auto f = std::make_shared<FakeMga>();
        f->schk = "0100";
        auto c = open(f, slots());
        CHECK(c->isOpen());
    }
}

TEST_CASE("open: two cartridges in one MGA slot are rejected")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    CHECK_THROWS_AS(open(f, {slotOf(cat, "MSE+FM-PAC", "FM-PAC/OPLL", 0, 1), slotOf(cat, "MSE+SCC", "SCC", 1, 1)}), hw::HWError);
}

// ─── 書き込み ────────────────────────────────────────────────────────────────

TEST_CASE("latch: address and data go to the mapped registers with the chip's waits")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "MSE+FM-PAC", "FM-PAC/OPLL")});
    c->write(0, 0x10, 0x55);
    c->write(0, 0x20, 0x11);
    c->flush();

    auto w = writes(*f);
    REQUIRE(w.size() == 4);
    CHECK(isWrite(w[0], true, 0x7FF4, 0x10));
    CHECK(isWrite(w[1], true, 0x7FF5, 0x55));
    CHECK(isWrite(w[2], true, 0x7FF4, 0x20));
    CHECK(isWrite(w[3], true, 0x7FF5, 0x11));
    for (const auto& op : w) CHECK(op.slot == 1);
    // YM2413：アドレスの後 12 クロック（3.4us）、データの後 84 クロック（23.5us）
    CHECK(w[1].timeUs - w[0].timeUs >= 4);
    CHECK(w[2].timeUs - w[1].timeUs >= 24);
    CHECK(w[3].timeUs - w[2].timeUs >= 4);
}

// YM2608 のアプリケーションマニュアル 14 頁：リズムの $10 はデータの後 576 サイクル (8MHz で 72us)
TEST_CASE("latch: the OPNA's rhythm key-on waits longer than other registers")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "MSE+Makoto", "OPNA")});
    {
        auto lk = f->lock();
        f->bus.clear();
    }
    c->write(0, 0x11, 0x3F);
    c->write(0, 0x10, 0x01);
    c->write(0, 0x11, 0x3F);
    c->flush();
    auto w = writes(*f);
    REQUIRE(w.size() == 6);
    CHECK(w[2].timeUs - w[1].timeUs < 72);   // $11 の後は 83 サイクル
    CHECK(w[4].timeUs - w[3].timeUs >= 72);  // $10 の後
}

TEST_CASE("latch: waits are not inserted between different chips")
{
    auto f = std::make_shared<FakeMga>();
    f->schk = "0110";
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "MSE+FS-CA1", "Y8950", 0, 1), slotOf(cat, "MSE+FM-PAC", "FM-PAC/OPLL", 1, 2)});
    {
        auto lk = f->lock();
        f->bus.clear();
    }
    c->write(0, 0x20, 0x01);  // Y8950 ($20 以降はデータの後 24us)
    c->write(1, 0x0E, 0x20);  // OPLL：Y8950 のデータの後の 24us を待たずに書ける
    c->flush();
    auto w = writes(*f);
    REQUIRE(w.size() == 4);
    CHECK(isWrite(w[0], false, 0xC0, 0x20));
    CHECK(isWrite(w[1], false, 0xC1, 0x01));
    CHECK(isWrite(w[2], true, 0x7FF4, 0x0E));
    CHECK(w[2].slot == 2);
    CHECK(w[2].timeUs - w[1].timeUs < 24);
}

TEST_CASE("latch: MSE and the cartridge in its pass-through slot share one MGA slot")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "MSE+FS-CA1", "MSE/OPLL", 0, 1), slotOf(cat, "MSE+FS-CA1", "MSE/SSG", 1, 1),
                      slotOf(cat, "MSE+FS-CA1", "Y8950", 2, 1)});
    {
        auto lk = f->lock();
        f->bus.clear();
    }
    c->write(0, 0x10, 0x55);
    c->write(1, 0x07, 0x38);
    c->write(2, 0x01, 0x20);
    c->flush();
    auto w = writes(*f);
    REQUIRE(w.size() == 6);
    CHECK(isWrite(w[0], false, 0x7C, 0x10));
    CHECK(isWrite(w[1], false, 0x7D, 0x55));
    CHECK(isWrite(w[2], false, 0xA0, 0x07));
    CHECK(isWrite(w[3], false, 0xA1, 0x38));
    CHECK(isWrite(w[4], false, 0xC0, 0x01));
    CHECK(isWrite(w[5], false, 0xC1, 0x20));
}

TEST_CASE("latch: a_high selects the port")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "MSE+Makoto", "OPNA")});
    c->write(0, 0x29, 0x80, 0);
    c->write(0, 0x10, 0x01, 1);
    CHECK_THROWS_AS(c->write(0, 0x00, 0x00, 2), hw::HWError);
    c->flush();
    auto w = writes(*f);
    REQUIRE(w.size() == 4);
    CHECK(isWrite(w[0], false, 0x14, 0x29));
    CHECK(isWrite(w[1], false, 0x15, 0x80));
    CHECK(isWrite(w[2], false, 0x16, 0x10));
    CHECK(isWrite(w[3], false, 0x17, 0x01));
}

TEST_CASE("window: SCC and SCC+ write base + register in their MGA slots")
{
    auto f = std::make_shared<FakeMga>();
    f->schk = "0110";
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "MSE+SCC", "SCC", 0, 1), slotOf(cat, "MSE+SCC+", "SCCP", 1, 2)});

    auto init = writes(*f);
    REQUIRE(init.size() == 3);
    CHECK(isWrite(init[0], true, 0x9000, 0x3F));
    CHECK(init[0].slot == 1);
    CHECK(isWrite(init[1], true, 0xBFFE, 0x20));
    CHECK(init[1].slot == 2);
    CHECK(isWrite(init[2], true, 0xB000, 0x80));
    CHECK(init[2].slot == 2);

    c->write(0, 0x8F, 0x1F);
    c->write(1, 0xAF, 0x1F);
    c->flush();
    auto w = writes(*f);
    REQUIRE(w.size() == 5);
    CHECK(isWrite(w[3], true, 0x988F, 0x1F));
    CHECK(w[3].slot == 1);
    CHECK(isWrite(w[4], true, 0xB8AF, 0x1F));
    CHECK(w[4].slot == 2);
}

TEST_CASE("window: the Y8960 SCC's panpots are the window on port 1")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "Y8960", "SCCEX")});
    auto init = writes(*f);
    REQUIRE(init.size() == 1);
    CHECK(isWrite(init[0], true, 0x9000, 0x3F));

    c->write(0, 0x8F, 0x1F, 0);
    c->write(0, 0x04, 0xFF, 1);
    CHECK_THROWS_AS(c->write(0, 0x05, 0x80, 1), hw::HWError);
    c->flush();
    auto w = writes(*f);
    REQUIRE(w.size() == 3);
    CHECK(isWrite(w[1], true, 0x988F, 0x1F));
    CHECK(isWrite(w[2], true, 0x9904, 0xFF));
}

TEST_CASE("window: register outside the window is rejected")
{
    auto j = json::parse(R"({"cartridges":[{"name":"W","chips":[{"chip":"SCC","clock":3579545,
        "ports":[{"type":"window","space":"mem","base":"0x9800","size":"0x10"}]}]}]})");
    CartridgeCatalog cat = CartridgeCatalog::parse(j);
    auto f = std::make_shared<FakeMga>();
    auto c = open(f, {slotOf(cat, "W")});
    CHECK_NOTHROW(c->write(0, 0x0F, 0x00));
    CHECK_THROWS_AS(c->write(0, 0x10, 0x00), hw::HWError);
}

TEST_CASE("busy: reads the status until the busy bit clears")
{
    auto f = std::make_shared<FakeMga>();
    int busyReads = 3;
    f->readHook = [&](bool mem, uint16_t addr) -> uint8_t {
        if (!mem && addr == 0xC4 && busyReads > 0) {
            --busyReads;
            return 0x01;
        }
        return 0x00;
    };
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "MSE+MoonSound", "OPL4")});
    c->write(0, 0x05, 0x03, 1);
    c->flush();
    auto lk = f->lock();
    REQUIRE(f->bus.size() == 6);
    for (int i = 0; i < 4; ++i) {
        CHECK(f->bus[i].kind == BusOp::Kind::Read);
        CHECK(f->bus[i].address == 0xC4);
    }
    CHECK(isWrite(f->bus[4], false, 0xC6, 0x05));
    CHECK(isWrite(f->bus[5], false, 0xC7, 0x03));
}

TEST_CASE("busy: a chip that never clears fails the script and later writes")
{
    auto f = std::make_shared<FakeMga>();
    f->loopMax = 20;
    f->readHook = [](bool, uint16_t) -> uint8_t { return 0x01; };
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "MSE+MoonSound", "OPL4")});
    c->write(0, 0x05, 0x03, 1);
    CHECK_THROWS_AS(c->flush(), hw::HWError);
    CHECK_FALSE(c->isOpen());
    CHECK_THROWS_AS(c->write(0, 0x05, 0x03, 1), hw::HWError);
}

TEST_CASE("pipeline: many writes span regions without overwriting a pending script")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "MSE+FS-CA1", "FS-CA1/Y8950")});
    {
        auto lk = f->lock();
        f->bus.clear();
    }
    // 1 回の書き込みは 4 命令（16 バイト）。8 領域（各 2KB）を何周もする数
    const int n = 4000;
    for (int i = 0; i < n; ++i) c->write(0, static_cast<uint8_t>(i & 0xFF), static_cast<uint8_t>((i >> 8) & 0xFF));
    c->flush();
    auto w = writes(*f);
    REQUIRE(w.size() == static_cast<std::size_t>(2 * n));
    bool inOrder = true;
    for (int i = 0; i < n && inOrder; ++i) {
        inOrder = isWrite(w[2 * i], false, 0xC0, static_cast<uint8_t>(i & 0xFF)) &&
                  isWrite(w[2 * i + 1], false, 0xC1, static_cast<uint8_t>((i >> 8) & 0xFF));
        if (!inOrder) INFO("mismatch at write " << i);
    }
    CHECK(inOrder);
    // Y8950 のデータの後は 84 サイクル (3.58MHz で約 23.5us)。$00〜$1A だけ 12 サイクル (約 3.4us)
    for (std::size_t i = 1; i + 1 < w.size(); i += 2) {
        const uint8_t reg = w[i - 1].data;
        const unsigned need = reg <= 0x1A ? 4 : 24;
        if (w[i + 1].timeUs - w[i].timeUs < need) {
            FAIL("data-to-next-address gap below " << need << "us after register " << int(reg) << " at " << i);
        }
    }
    auto lk = f->lock();
    CHECK(f->scriptsRun > static_cast<int>(MSXGCAController::kRegionCount));
}

TEST_CASE("reset: SRST then the init writes again")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "MSE+FS-CA1", "FS-CA1/Y8950")});
    c->reset();
    auto lk = f->lock();
    CHECK(f->resets == 2);  // 開くときの 1 回と reset の 1 回
    int enables = 0;
    for (const auto& op : f->bus)
        if (isWrite(op, true, 0x7FFF, 0x01)) ++enables;
    CHECK(enables == 2);
}

TEST_CASE("power_on_wait_ms: the wait comes between SPON and SRST on open, and between SRST and the init writes on open and on reset")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    auto slot = slotOf(cat, "Y8960", "SCCEX");
    // 試験を速くするため、プリセットの 1000ms より短くする
    slot.cartridge.powerOnWaitMs = 150;
    const auto wait = std::chrono::milliseconds(150);
    auto c = open(f, {slot});
    c->reset();
    auto lk = f->lock();
    REQUIRE(f->resets == 2);
    REQUIRE(f->commandTimes.size() == f->commands.size());
    auto spon = std::find(f->commands.begin(), f->commands.end(), "SPON");
    REQUIRE(spon != f->commands.end());
    auto firstReset = std::find(spon, f->commands.end(), "SRST");
    REQUIRE(firstReset != f->commands.end());
    CHECK(f->commandTimes[static_cast<std::size_t>(firstReset - f->commands.begin())] -
          f->commandTimes[static_cast<std::size_t>(spon - f->commands.begin())] >= wait);
    int seen = 0;
    for (std::size_t i = 0; i < f->commands.size(); ++i) {
        if (f->commands[i] != "SRST") continue;
        auto next = std::find_if(f->commands.begin() + static_cast<std::ptrdiff_t>(i) + 1, f->commands.end(),
            [](const std::string& s) { return s.rfind("BSCR", 0) == 0; });
        REQUIRE(next != f->commands.end());
        CHECK(f->commandTimes[static_cast<std::size_t>(next - f->commands.begin())] - f->commandTimes[i] >= wait);
        ++seen;
    }
    CHECK(seen == 2);
    int inits = 0;
    for (const auto& op : f->bus)
        if (isWrite(op, true, 0x9000, 0x3F)) ++inits;
    CHECK(inits == 2);
}

TEST_CASE("timeout: MGA that stops responding is reported")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    auto o = fastOptions();
    o.responseTimeout = std::chrono::milliseconds(100);
    auto c = open(f, {slotOf(cat, "MSE+FM-PAC", "FM-PAC/OPLL")}, o);
    {
        auto lk = f->lock();
        f->respond = false;
    }
    c->write(0, 0x10, 0x55);
    CHECK_THROWS_AS(c->flush(), hw::HWError);
    CHECK_FALSE(c->isOpen());
}

TEST_CASE("shutdown: later writes fail")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "MSE+FM-PAC", "FM-PAC/OPLL")});
    c->shutdown();
    CHECK_FALSE(c->isOpen());
    CHECK_THROWS_AS(c->write(0, 0x10, 0x55), hw::HWError);
    CHECK_NOTHROW(c->shutdown());
}

// ─── ADPCM の転送 ───────────────────────────────────────────────────────────

namespace {

using RegWrite = std::pair<uint8_t, uint8_t>;

// latch の書き込みを (レジスタ, 値) の組に戻す。mem はメモリの窓の latch
std::vector<RegWrite> latchWrites(const std::vector<BusOp>& w, uint16_t addressPort, uint16_t dataPort,
                                  bool mem = false)
{
    std::vector<RegWrite> out;
    for (std::size_t i = 0; i + 1 < w.size(); ++i) {
        if (w[i].mem == mem && w[i].address == addressPort && w[i + 1].mem == mem && w[i + 1].address == dataPort) {
            out.emplace_back(w[i].data, w[i + 1].data);
            ++i;
        }
    }
    return out;
}

std::vector<uint8_t> pcm(std::size_t n)
{
    std::vector<uint8_t> d(n);
    for (std::size_t i = 0; i < n; ++i) d[i] = static_cast<uint8_t>(i * 7 + 1);
    return d;
}

} // namespace

// 期待値は Y8950 のレジスタの配置 (openMSX の Y8950Adpcm.cc の writeReg) から書く:
// 04h フラグ、07h START/REC/MEMDATA/…/RESET、08h …/64K/ROM、09h/0Ah 開始、0Bh/0Ch 終了、0Fh データ。
// アドレスの 1 単位は 4 バイト
TEST_CASE("adpcm: Y8950 enters memory write mode and writes start, stop and data")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "MSE+FS-CA1", "Y8950")});
    {
        auto lk = f->lock();
        f->bus.clear();
    }
    std::vector<hw::AdpcmVoice> voices(128);
    const auto data = pcm(64);
    hw::loadAdpcmDelta(*c, 0, hw::ChipAdpcmRegmap::y8950(), voices, 0, data.data(), data.size());
    c->flush();

    const auto r = latchWrites(writes(*f), 0xC0, 0xC1);
    std::vector<RegWrite> want = {
        {0x04, 0x00}, {0x04, 0x80}, {0x07, 0x01}, {0x07, 0x60}, {0x08, 0x00},
        {0x09, 0x00}, {0x0A, 0x00}, {0x0B, 0x0F}, {0x0C, 0x00}};  // 64 バイト = 16 単位、終了は 15
    for (uint8_t b : data) want.emplace_back(0x0F, b);
    want.push_back({0x07, 0x01});
    want.push_back({0x07, 0x00});
    CHECK(r == want);
}

TEST_CASE("adpcm: data beyond the RAM is not written")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "MSE+FS-CA1", "Y8950")});
    {
        auto lk = f->lock();
        f->bus.clear();
    }
    std::vector<hw::AdpcmVoice> voices(128);
    const auto data = pcm(1500);
    hw::loadAdpcmDelta(*c, 0, hw::ChipAdpcmRegmap::y8950(), voices, 0, data.data(), data.size(), 1024);
    c->flush();

    const auto r = latchWrites(writes(*f), 0xC0, 0xC1);
    std::size_t memWrites = 0;
    for (const auto& [reg, val] : r)
        if (reg == 0x0F) ++memWrites;
    CHECK(memWrites == 1024);
    // 1024 バイト = 256 単位、終了は 255
    CHECK(std::find(r.begin(), r.end(), RegWrite{0x0B, 0xFF}) != r.end());
    CHECK(std::find(r.begin(), r.end(), RegWrite{0x0C, 0x00}) != r.end());
    REQUIRE(r.size() >= 2);
    CHECK(r[r.size() - 3] == RegWrite{0x0F, data[1023]});
}

// OPNA の ADPCM-B はポート 1 の側にある (00h コントロール 1、01h コントロール 2、02h〜05h 開始・終了、08h データ、
// 0Ch/0Dh リミット、10h フラグ)。Makoto のポート 1 は I/O 16h/17h
TEST_CASE("adpcm: OPNA writes the ADPCM-B registers on port 1")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "MSE+Makoto", "OPNA")});
    {
        auto lk = f->lock();
        f->bus.clear();
    }
    std::vector<hw::AdpcmVoice> voices(128);
    const auto data = pcm(64);
    hw::loadAdpcmDelta(*c, 0, hw::ChipAdpcmRegmap::opna(), voices, 0, data.data(), data.size());
    c->flush();

    CHECK(latchWrites(writes(*f), 0x14, 0x15).empty());
    const auto r = latchWrites(writes(*f), 0x16, 0x17);
    REQUIRE(r.size() == 11 + 64 + 2);
    const uint8_t regs[] = {0x10, 0x10, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x0C, 0x0D};
    for (std::size_t i = 0; i < 11; ++i) {
        INFO(i);
        CHECK(r[i].first == regs[i]);
    }
    CHECK(r[1].second == 0x80);
    CHECK(r[3].second == 0x60);
    CHECK(r[5].second == 0x00);
    CHECK(r[6].second == 0x00);
    for (std::size_t i = 0; i < 64; ++i) CHECK(r[11 + i] == RegWrite{0x08, data[i]});
    CHECK(r[75] == RegWrite{0x00, 0x01});
    CHECK(r[76] == RegWrite{0x00, 0x00});
}

// メモリの名前とカタログのキーは FitomEmuIF の pcm_mappings_for_chip と同じ
TEST_CASE("adpcm: Y8960 OPL2EX has the ADPCM-B memory, written with the Y8950 registers")
{
    const auto m = hw::chipMemories("OPL2EX");
    REQUIRE(m.size() == 1);
    CHECK(std::string(m[0].memory) == "ADPCM_B");
    CHECK(std::string(m[0].catalogKey) == "ADPCM-B");
    CHECK(hw::memoryPath("MSXGCA", "OPL2EX", "ADPCM_B") == hw::MemoryPath::Y8950Registers);
}

// FITOM はイメージの中の番地を先頭 0 から数える (FITOM_X の ADPCM_new.cpp の registerVoice)。
// 32KB (256Kbit) の境界をまたぐイメージも、番地 0 から書く
TEST_CASE("adpcm: an image over 32KB is written from address 0 (Y8960 OPL2EX, memory window)")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    auto slot = slotOf(cat, "Y8960", "OPL2EX");
    slot.cartridge.powerOnWaitMs = 0;
    auto c = open(f, {slot});
    {
        auto lk = f->lock();
        f->bus.clear();
    }
    std::vector<hw::AdpcmVoice> voices(1);
    const auto data = pcm(40000);
    hw::loadAdpcmDelta(*c, 0, hw::ChipAdpcmRegmap::y8950(), voices, 0, data.data(), data.size(), 256 * 1024);
    c->flush();

    const auto r = latchWrites(writes(*f), 0x7FF2, 0x7FF3, true);
    REQUIRE(r.size() == 9 + 40000 + 2);
    // 40000 バイト = 10000 単位、終了は 9999 = 270Fh
    const std::vector<RegWrite> head = {
        {0x04, 0x00}, {0x04, 0x80}, {0x07, 0x01}, {0x07, 0x60}, {0x08, 0x00},
        {0x09, 0x00}, {0x0A, 0x00}, {0x0B, 0x0F}, {0x0C, 0x27}};
    CHECK(std::vector<RegWrite>(r.begin(), r.begin() + 9) == head);
    std::size_t mismatched = 0;
    for (std::size_t i = 0; i < data.size(); ++i)
        if (r[9 + i] != RegWrite{0x0F, data[i]}) ++mismatched;
    CHECK(mismatched == 0);
    CHECK(r[r.size() - 2] == RegWrite{0x07, 0x01});
    CHECK(r.back() == RegWrite{0x07, 0x00});
}

TEST_CASE("presets: ADPCM RAM of the Y8960 OPL2EX is 256KB")
{
    CartridgeCatalog cat = presets();
    for (const char* name : {"Y8960", "MSE+Y8960"}) {
        INFO(name);
        const hw::CartridgeDef* d = cat.find(name);
        REQUIRE(d != nullptr);
        CHECK(d->chips.at(d->chipIndex("OPL2EX")).adpcmRamKb == 256);
        CHECK(d->chips.at(d->chipIndex("OPLLEX")).adpcmRamKb == 0);
    }
}

TEST_CASE("presets: ADPCM RAM of the FS-CA1 is 32KB")
{
    CartridgeCatalog cat = presets();
    const hw::CartridgeDef* d = cat.find("MSE+FS-CA1");
    REQUIRE(d != nullptr);
    CHECK(d->chips.at(d->chipIndex("Y8950")).adpcmRamKb == 32);
    CHECK(d->chips.at(d->chipIndex("MSE/OPLL")).adpcmRamKb == 0);
    const hw::CartridgeDef* makoto = cat.find("MSE+Makoto");
    REQUIRE(makoto != nullptr);
    CHECK(makoto->chips.at(makoto->chipIndex("OPNA")).adpcmRamKb == 256);

    auto j = json::parse(R"({"cartridges":[{"name":"X","chips":[{"chip":"Y8950","clock":3579545,"adpcm_ram_kb":256,
        "ports":[{"type":"latch","space":"io","address":"0xC0","data":"0xC1"}]}]}]})");
    CHECK_NOTHROW(CartridgeCatalog::parse(j));
    j["cartridges"][0]["chips"][0]["adpcm_ram_kb"] = 0;
    CHECK_THROWS_AS(CartridgeCatalog::parse(j), hw::HWError);
    j["cartridges"][0]["chips"][0]["adpcm_ram_kb"] = 257;
    CHECK_THROWS_AS(CartridgeCatalog::parse(j), hw::HWError);
}
