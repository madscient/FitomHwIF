#include "RE4Controller.hpp"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>

using hw::RE4Controller;
using Bytes4 = std::array<uint8_t, 4>;
using Bytes3 = std::array<uint8_t, 3>;

// 期待値は RE4 のマザーボードの配線 (BD0-BD3 = A0-A3、BD4-BD7 = BSEL0-BSEL3 にモジュールの番号を 2 進で) と
// AN_108 の 4.5 節 (93h, アドレス上位, アドレス下位, データ) から直接書いている

TEST_CASE("re4: one extended write per bus write, module number and A0-A3 in the high address byte")
{
    CHECK(RE4Controller::writeCommand(0, 0x1, 0x5A) == Bytes4{ 0x93, 0x01, 0x00, 0x5A });
    CHECK(RE4Controller::writeCommand(1, 0x0, 0xFF) == Bytes4{ 0x93, 0x10, 0x00, 0xFF });
    CHECK(RE4Controller::writeCommand(10, 0xF, 0x00) == Bytes4{ 0x93, 0xAF, 0x00, 0x00 });
    CHECK(RE4Controller::writeCommand(15, 0x3, 0x80) == Bytes4{ 0x93, 0xF3, 0x00, 0x80 });
}

TEST_CASE("re4: /IC is I/O0 (ACBUS0) driven by 0x82, other high-byte lines stay inputs")
{
    CHECK(RE4Controller::icCommand(false) == Bytes3{ 0x82, 0x00, 0x01 });
    CHECK(RE4Controller::icCommand(true)  == Bytes3{ 0x82, 0x01, 0x01 });
}

// 下限は YM2608 の /IC の最小 (8MHz で 24µs) を大きく超える値にしてある
TEST_CASE("re4: /IC pulse is never shorter than the floor, longer requests pass through")
{
    CHECK(RE4Controller::icPulseUs(0) >= 24);
    CHECK(RE4Controller::icPulseUs(10) >= 24);
    CHECK(RE4Controller::icPulseUs(10) == RE4Controller::icPulseUs(0));
    CHECK(RE4Controller::icPulseUs(5000) == 5000);
}
