#include "RE1Controller.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

using hw::RE1Controller;

namespace {

// RE1-MB00(GS) Rev.1.3 の回路図の配線をそのまま写した模型。バイトを 1 つずつ FT245R の DB0-DB7 に出し、
// 74HC574 の CLK の立ち上がりで取り込む。Q の bit0 が 1Q、bit7 が 8Q
//   DB0-3 → 3 つのラッチの 5D-8D。DB4 → IC3 の CLK、DB5 → IC7 の CLK、DB6 → IC2 の CLK、DB7 → LED1 (Low で点く)
//   IC7・IC3: 1D-4D ← 自分の 5Q-8Q。IC2: 1D-4D ← GND
//   IC7: 1Q-4Q = A0-A3、5Q-8Q = /EXSEL0-3。IC3: 1Q-8Q = D0-D7。IC2: 5Q = /WR、6Q = /RD、7Q = /IC、8Q = /BSEL
// RE1-EXT400 Rev.1.2 は /EXSEL0-3 を 2 bit ずつ 74HC139 でデコードするので、選ばれるモジュールは
// /EXSEL0-3 を High = 1 の 2 進で読んだ番号
struct Board {
    struct BusWrite { int module; int a; int d; };

    uint8_t pins = 0xFF;   // 開く前は FIFO のモードの入力で、内部の抵抗で High
    uint8_t ic2 = 0xFF, ic7 = 0, ic3 = 0;
    std::vector<BusWrite> writes;
    int  wrLowBytes = 0;         // /WR が Low の間に出たバイトの数
    int  minWrLowBytes = 1 << 30;
    int  icLowBytes = 0;
    int  maxIcLowBytes = 0;
    bool raceSeen = false;       // CLK の立ち上がりと同じバイトでデータの 4 bit が変わった
    bool busChangedWhileWrLow = false;
    bool wrLowWithoutBsel = false;
    bool rdLowSeen = false;      // /RD が Low になった (RE1-EXT400 のデータの 74HC245 の向きが変わる)

    bool wr()   const { return ic2 & 0x10; }
    bool rd()   const { return ic2 & 0x20; }
    bool ic()   const { return ic2 & 0x40; }
    bool bsel() const { return ic2 & 0x80; }
    bool ledOn() const { return !(pins & 0x80); }

    static uint8_t shift(uint8_t q, uint8_t nibble) {
        return static_cast<uint8_t>((q >> 4) | ((nibble & 0x0F) << 4));
    }

    void feed(uint8_t b) {
        const auto rose = [&](uint8_t bit) { return !(pins & bit) && (b & bit); };
        const bool anyRise = rose(0x10) || rose(0x20) || rose(0x40);
        if (anyRise && ((pins ^ b) & 0x0F)) raceSeen = true;

        const bool wasWr = wr();
        const uint8_t oldIc7 = ic7, oldIc3 = ic3;
        const uint8_t nibble = b & 0x0F;
        if (rose(0x10)) ic3 = shift(ic3, nibble);
        if (rose(0x20)) ic7 = shift(ic7, nibble);
        if (rose(0x40)) ic2 = static_cast<uint8_t>(nibble << 4);
        pins = b;
        if (!rd()) rdLowSeen = true;

        if (!wr()) {
            if (wasWr) {
                if (bsel()) wrLowWithoutBsel = true;
                writes.push_back({ ic7 >> 4, ic7 & 0x0F, ic3 });
                wrLowBytes = 0;
            } else if (ic7 != oldIc7 || ic3 != oldIc3) {
                busChangedWhileWrLow = true;
            }
            ++wrLowBytes;
        } else if (!wasWr) {
            if (wrLowBytes < minWrLowBytes) minWrLowBytes = wrLowBytes;
        }

        if (!ic()) ++icLowBytes;
        else if (icLowBytes > 0) { if (icLowBytes > maxIcLowBytes) maxIcLowBytes = icLowBytes; icLowBytes = 0; }
    }

    template <class Seq>
    void feedAll(const Seq& seq) { for (uint8_t b : seq) feed(b); }
};

}  // namespace

TEST_CASE("re1: one bus write reaches the module selected by the slot number, with A0-A3 and D0-D7")
{
    struct Case { uint8_t slot, addr, data; };
    const Case cases[] = { {0, 0x0, 0x00}, {0, 0x1, 0x5A}, {1, 0x0, 0xFF}, {5, 0x3, 0xA5},
                           {10, 0xF, 0x0F}, {15, 0x2, 0xF0}, {3, 0xC, 0x81} };
    for (const auto& c : cases) {
        Board board;
        board.feedAll(RE1Controller::idleSequence());
        board.feedAll(RE1Controller::writeSequence(c.slot, c.addr, c.data));
        INFO("slot " << int(c.slot) << " addr " << int(c.addr) << " data " << int(c.data));
        REQUIRE(board.writes.size() == 1);
        CHECK(board.writes[0].module == c.slot);
        CHECK(board.writes[0].a == c.addr);
        CHECK(board.writes[0].d == c.data);
        CHECK_FALSE(board.wrLowWithoutBsel);
        CHECK_FALSE(board.busChangedWhileWrLow);
        CHECK_FALSE(board.raceSeen);
        CHECK_FALSE(board.rdLowSeen);
        // 書き終わりは /WR・/BSEL・/IC とも High で、ランプは消えている
        CHECK(board.wr());
        CHECK(board.bsel());
        CHECK(board.ic());
        CHECK_FALSE(board.ledOn());
    }
}

TEST_CASE("re1: consecutive writes each produce exactly one bus write, values do not leak between them")
{
    Board board;
    board.feedAll(RE1Controller::idleSequence());
    board.feedAll(RE1Controller::writeSequence(2, 0x0, 0x28));
    board.feedAll(RE1Controller::writeSequence(2, 0x1, 0x7F));
    board.feedAll(RE1Controller::writeSequence(9, 0x2, 0x01));
    REQUIRE(board.writes.size() == 3);
    CHECK(board.writes[0].module == 2); CHECK(board.writes[0].a == 0x0); CHECK(board.writes[0].d == 0x28);
    CHECK(board.writes[1].module == 2); CHECK(board.writes[1].a == 0x1); CHECK(board.writes[1].d == 0x7F);
    CHECK(board.writes[2].module == 9); CHECK(board.writes[2].a == 0x2); CHECK(board.writes[2].d == 0x01);
    CHECK_FALSE(board.raceSeen);
    CHECK_FALSE(board.busChangedWhileWrLow);
}

// /WR の幅の最小は、資料を見たチップでいちばん長い 380ns (YM2608 の ADPCM、Y8950)
TEST_CASE("re1: /WR stays low long enough for the slowest chip")
{
    Board board;
    board.feedAll(RE1Controller::idleSequence());
    board.feedAll(RE1Controller::writeSequence(0, 0x0, 0x00));
    REQUIRE(board.writes.size() == 1);
    CHECK(hw::RE1_BYTE_NS * static_cast<uint64_t>(board.minWrLowBytes) >= 380u);
}

TEST_CASE("re1: the lamp is lit while a write is being clocked out")
{
    Board board;
    board.feedAll(RE1Controller::idleSequence());
    bool litDuringWrite = false;
    for (uint8_t b : RE1Controller::writeSequence(0, 0x1, 0x23)) {
        board.feed(b);
        if (!board.wr() && board.ledOn()) litDuringWrite = true;
    }
    CHECK(litDuringWrite);
    CHECK_FALSE(board.ledOn());
}

TEST_CASE("re1: idle sequence after power-up leaves /WR, /IC and /BSEL high")
{
    Board board;
    board.ic2 = 0x00;  // 電源を入れた直後の 74HC574 の出力は定まらない。いちばん悪い値から始める
    board.pins = 0x00;
    board.feedAll(RE1Controller::idleSequence());
    CHECK(board.wr());
    CHECK(board.bsel());
    CHECK(board.ic());
    CHECK(board.writes.empty());
}

TEST_CASE("re1: padding bytes latch nothing")
{
    Board board;
    board.feedAll(RE1Controller::idleSequence());
    board.feedAll(RE1Controller::writeSequence(4, 0x5, 0x66));
    const uint8_t ic2 = board.ic2, ic7 = board.ic7, ic3 = board.ic3;
    for (int i = 0; i < 20; ++i) board.feed(RE1Controller::padByte());
    CHECK(board.ic2 == ic2);
    CHECK(board.ic7 == ic7);
    CHECK(board.ic3 == ic3);
    CHECK(board.writes.size() == 1);
    // 前のバイトで CLK が High だと、詰め物に CLK が立っていても立ち上がりにならない。
    // どのクロックも Low の状態から詰めても、何も取り込まないこと
    for (uint8_t before : { uint8_t{0x00}, uint8_t{0x80}, uint8_t{0x0F} }) {
        Board b2 = board;
        b2.pins = before;
        for (int i = 0; i < 3; ++i) b2.feed(RE1Controller::padByte());
        INFO("before " << int(before));
        CHECK(b2.ic2 == ic2);
        CHECK(b2.ic7 == ic7);
        CHECK(b2.ic3 == ic3);
    }
    // 詰め物の後の書き込みも、詰め物の前と同じに届く
    board.feedAll(RE1Controller::writeSequence(4, 0x6, 0x77));
    REQUIRE(board.writes.size() == 2);
    CHECK(board.writes[1].module == 4); CHECK(board.writes[1].a == 0x6); CHECK(board.writes[1].d == 0x77);
    CHECK_FALSE(board.raceSeen);
}

// 待ちを数える 1 バイトの間隔は、AN232R-01 の 2 章 (クロックはボーレートの 16 倍) と 62500 baud から 1µs。
// 実機で測った間隔はこれより長い (4µs ほど) ので、数えた待ちは下限になる
TEST_CASE("re1: padding covers the requested time at 1 byte per microsecond")
{
    CHECK(static_cast<uint64_t>(hw::RE1_BITBANG_BAUD) * 16u * hw::RE1_BYTE_NS == 1000000000u);
    CHECK(RE1Controller::bytesToUs(1000) == 1000);
    for (unsigned us : { 0u, 1u, 12u, 72u, 999u }) {
        INFO("us " << us);
        CHECK(RE1Controller::bytesToUs(RE1Controller::padCountFor(us)) >= us);
        CHECK(RE1Controller::padCountFor(us) == us);
    }
}

// 下限は YM2608 の /IC の最小 (8MHz で 24µs) を大きく超える値にしてある
TEST_CASE("re1: reset holds /IC low for at least the floor without writing, then releases it")
{
    for (unsigned pulse : { 0u, 10u, 5000u }) {
        Board board;
        board.feedAll(RE1Controller::idleSequence());
        board.feedAll(RE1Controller::resetSequence(pulse));
        INFO("pulse " << pulse);
        CHECK(board.ic());
        CHECK(board.wr());
        CHECK(board.bsel());
        CHECK(board.writes.empty());
        CHECK_FALSE(board.raceSeen);
        CHECK_FALSE(board.rdLowSeen);
        CHECK_FALSE(board.ledOn());
        const unsigned want = pulse < 24u ? 24u : pulse;
        CHECK(RE1Controller::bytesToUs(static_cast<uint64_t>(board.maxIcLowBytes)) >= want);
    }
    CHECK(RE1Controller::icPulseUs(0) == RE1Controller::icPulseUs(10));
    CHECK(RE1Controller::icPulseUs(5000) == 5000);
}
