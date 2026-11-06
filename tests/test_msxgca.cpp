#include "MSXGCAController.hpp"
#include "fake/FakeMga.hpp"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <memory>
#include <string>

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

MSXGCASlotConfig slotOf(const CartridgeCatalog& cat, const std::string& name, uint8_t slotNo = 0,
                        int cartridgeSlot = 1, std::size_t chipIndex = 0)
{
    const hw::CartridgeDef* d = cat.find(name);
    REQUIRE(d != nullptr);
    MSXGCASlotConfig c;
    c.slotNo        = slotNo;
    c.cartridgeSlot = cartridgeSlot;
    c.cartridge     = *d;
    c.chipIndex     = chipIndex;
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
    for (const char* name : {"FM-PAC", "FS-CA1", "SFG-01", "SFG-05", "Makoto", "MoonSound", "SCC", "SCC+"}) {
        INFO(name);
        CHECK(cat.find(name) != nullptr);
    }
    CHECK(cat.cartridges().size() == 8);
}

TEST_CASE("presets: register map of each cartridge")
{
    CartridgeCatalog cat = presets();
    const auto& opll = cat.find("FM-PAC")->chips.at(0);
    CHECK(opll.chip == "OPLL");
    CHECK(opll.ports.at(0).space == BusSpace::Mem);
    CHECK(opll.ports.at(0).address == 0x7FF4);
    CHECK(opll.ports.at(0).data == 0x7FF5);

    const auto* ca1 = cat.find("FS-CA1");
    REQUIRE(ca1->init.size() == 1);
    CHECK(ca1->init[0].space == BusSpace::Mem);
    CHECK(ca1->init[0].address == 0x7FFF);
    CHECK(ca1->init[0].data == 0x01);
    CHECK(ca1->chips.at(0).ports.at(0).address == 0xC0);

    const auto& opl4 = cat.find("MoonSound")->chips.at(0);
    REQUIRE(opl4.ports.size() == 3);
    CHECK(opl4.ports[0].address == 0xC4);
    CHECK(opl4.ports[1].address == 0xC6);
    CHECK(opl4.ports[2].address == 0x7E);

    const auto& opna = cat.find("Makoto")->chips.at(0);
    REQUIRE(opna.ports.size() == 2);
    CHECK(opna.ports[0].address == 0x14);
    CHECK(opna.ports[1].address == 0x16);

    CHECK(cat.find("SCC")->chips.at(0).ports.at(0).address == 0x9800);
    CHECK(cat.find("SCC+")->chips.at(0).ports.at(0).address == 0xB800);
    CHECK(cat.find("SCC+")->chips.at(0).chip == "SCCP");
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
        auto c = open(f, {slotOf(cat, "FS-CA1")});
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

TEST_CASE("open: missing cartridge stops before power on")
{
    auto f = std::make_shared<FakeMga>();
    f->schk = "0000";
    CartridgeCatalog cat = presets();
    CHECK_THROWS_AS(open(f, {slotOf(cat, "FM-PAC")}), hw::HWError);
    auto lk = f->lock();
    CHECK(std::find(f->commands.begin(), f->commands.end(), "SPON") == f->commands.end());
}

TEST_CASE("open: two cartridges in one MGA slot are rejected")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    CHECK_THROWS_AS(open(f, {slotOf(cat, "FM-PAC", 0, 1), slotOf(cat, "SCC", 1, 1)}), hw::HWError);
}

// ─── 書き込み ────────────────────────────────────────────────────────────────

TEST_CASE("latch: address and data go to the mapped registers with the chip's waits")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "FM-PAC")});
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

TEST_CASE("latch: waits are not inserted between different chips")
{
    auto f = std::make_shared<FakeMga>();
    f->schk = "0110";
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "FS-CA1", 0, 1), slotOf(cat, "FM-PAC", 1, 2)});
    {
        auto lk = f->lock();
        f->bus.clear();
    }
    c->write(0, 0x01, 0x20);  // Y8950
    c->write(1, 0x0E, 0x20);  // OPLL：Y8950 のデータの後の 24us を待たずに書ける
    c->flush();
    auto w = writes(*f);
    REQUIRE(w.size() == 4);
    CHECK(isWrite(w[0], false, 0xC0, 0x01));
    CHECK(isWrite(w[1], false, 0xC1, 0x20));
    CHECK(isWrite(w[2], true, 0x7FF4, 0x0E));
    CHECK(w[2].slot == 2);
    CHECK(w[2].timeUs - w[1].timeUs < 24);
}

TEST_CASE("latch: a_high selects the port")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "Makoto")});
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
    auto c = open(f, {slotOf(cat, "SCC", 0, 1), slotOf(cat, "SCC+", 1, 2)});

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
    auto c = open(f, {slotOf(cat, "MoonSound")});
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
    auto c = open(f, {slotOf(cat, "MoonSound")});
    c->write(0, 0x05, 0x03, 1);
    CHECK_THROWS_AS(c->flush(), hw::HWError);
    CHECK_FALSE(c->isOpen());
    CHECK_THROWS_AS(c->write(0, 0x05, 0x03, 1), hw::HWError);
}

TEST_CASE("pipeline: many writes span regions without overwriting a pending script")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "FS-CA1")});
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
    for (std::size_t i = 1; i + 1 < w.size(); i += 2) {
        if (w[i + 1].timeUs - w[i].timeUs < 24) {
            FAIL("data-to-next-address gap below 24us at " << i);
        }
    }
    auto lk = f->lock();
    CHECK(f->scriptsRun > static_cast<int>(MSXGCAController::kRegionCount));
}

TEST_CASE("reset: SRST then the init writes again")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    auto c = open(f, {slotOf(cat, "FS-CA1")});
    c->reset();
    auto lk = f->lock();
    CHECK(f->resets == 2);  // 開くときの 1 回と reset の 1 回
    int enables = 0;
    for (const auto& op : f->bus)
        if (isWrite(op, true, 0x7FFF, 0x01)) ++enables;
    CHECK(enables == 2);
}

TEST_CASE("timeout: MGA that stops responding is reported")
{
    auto f = std::make_shared<FakeMga>();
    CartridgeCatalog cat = presets();
    auto o = fastOptions();
    o.responseTimeout = std::chrono::milliseconds(100);
    auto c = open(f, {slotOf(cat, "FM-PAC")}, o);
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
    auto c = open(f, {slotOf(cat, "FM-PAC")});
    c->shutdown();
    CHECK_FALSE(c->isOpen());
    CHECK_THROWS_AS(c->write(0, 0x10, 0x55), hw::HWError);
    CHECK_NOTHROW(c->shutdown());
}
