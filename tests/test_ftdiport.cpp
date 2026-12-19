#include "FtdiPort.hpp"

#include <catch2/catch_test_macros.hpp>

#include <vector>

using hw::FtdiChannel;
using hw::FtdiListEntry;
using hw::FtdiSelector;
using hw::ftdiSelect;

namespace {

constexpr int kVid      = 0x0403;
constexpr int kPidR     = 0x6001;  // FT232R・FT245R
constexpr int kPid2232  = 0x6010;  // FT2232D
constexpr uint32_t kIdR    = 0x04036001u;
constexpr uint32_t kId2232 = 0x04036010u;

FtdiListEntry entry(uint32_t id, const char* desc, const char* serial, uint32_t loc = 0x11) {
    FtdiListEntry e;
    e.id = id;
    e.description = desc;
    e.serial = serial;
    e.location = loc;
    return e;
}

// D2XX は、ほかで開かれている装置の Flags だけを埋める
FtdiListEntry busy() {
    FtdiListEntry e;
    e.opened = true;
    return e;
}

FtdiSelector byDescription(const char* d) { FtdiSelector s; s.description = d; return s; }
FtdiSelector bySerial(const char* d)      { FtdiSelector s; s.serial = d; return s; }
FtdiSelector byIndex(unsigned i)          { FtdiSelector s; s.index = i; return s; }

} // namespace

// RE1 のマザーと SPFM は同じ 0403:6001 で、SPFM が先に並んでもよい
TEST_CASE("ftdiport: description and serial pick the RE1 even when another FT232R comes first")
{
    const std::vector<FtdiListEntry> list = {
        entry(kIdR, "SPFM", "FTSPFM01"),
        entry(kIdR, "RE:birth MB1.3", "FTRE1001"),
    };
    CHECK(ftdiSelect(list, kVid, kPidR, FtdiChannel::Single, byDescription("RE:birth MB1.3")) == 1u);
    CHECK(ftdiSelect(list, kVid, kPidR, FtdiChannel::Single, bySerial("FTRE1001")) == 1u);
    CHECK(ftdiSelect(list, kVid, kPidR, FtdiChannel::Single, byDescription("SPFM")) == 0u);
}

TEST_CASE("ftdiport: description and serial must match exactly")
{
    const std::vector<FtdiListEntry> list = { entry(kIdR, "RE:birth MB1.3", "FTRE1001") };
    CHECK_FALSE(ftdiSelect(list, kVid, kPidR, FtdiChannel::Single, byDescription("RE:birth")));
    CHECK_FALSE(ftdiSelect(list, kVid, kPidR, FtdiChannel::Single, byDescription("RE:birth MB1.3x")));
    CHECK_FALSE(ftdiSelect(list, kVid, kPidR, FtdiChannel::Single, bySerial("FTRE100")));
}

TEST_CASE("ftdiport: a matching name on another VID/PID is not chosen")
{
    const std::vector<FtdiListEntry> list = { entry(kId2232, "RE:birth MB1.3", "FTRE1001") };
    CHECK_FALSE(ftdiSelect(list, kVid, kPidR, FtdiChannel::Single, byDescription("RE:birth MB1.3")));
    CHECK_FALSE(ftdiSelect(list, kVid, kPidR, FtdiChannel::Single, byIndex(0)));
}

TEST_CASE("ftdiport: index counts only free devices of the same VID/PID")
{
    const std::vector<FtdiListEntry> list = {
        busy(),
        entry(kId2232, "RE4 A", "XA"),
        entry(kIdR, "SPFM", "FTSPFM01"),
        busy(),
        entry(kIdR, "RE:birth MB1.3", "FTRE1001"),
    };
    CHECK(ftdiSelect(list, kVid, kPidR, FtdiChannel::Single, byIndex(0)) == 2u);
    CHECK(ftdiSelect(list, kVid, kPidR, FtdiChannel::Single, byIndex(1)) == 4u);
    CHECK_FALSE(ftdiSelect(list, kVid, kPidR, FtdiChannel::Single, byIndex(2)));
}

// ほかで開かれている行は、たまたま名前が残っていても選ばない
TEST_CASE("ftdiport: a device open elsewhere is never chosen")
{
    FtdiListEntry e = entry(kIdR, "RE:birth MB1.3", "FTRE1001");
    e.opened = true;
    const std::vector<FtdiListEntry> list = { e };
    CHECK_FALSE(ftdiSelect(list, kVid, kPidR, FtdiChannel::Single, byDescription("RE:birth MB1.3")));
    CHECK_FALSE(ftdiSelect(list, kVid, kPidR, FtdiChannel::Single, bySerial("FTRE1001")));
    CHECK_FALSE(ftdiSelect(list, kVid, kPidR, FtdiChannel::Single, byIndex(0)));
}

// FT2232D は D2XX の一覧にチャネルごとに並ぶ。プロファイルにはチャネルの文字を書かない
TEST_CASE("ftdiport: channel A of a two-channel chip is chosen without the channel letter in the profile")
{
    const std::vector<FtdiListEntry> list = {
        entry(kId2232, "RE4 B", "FT1234B"),
        entry(kId2232, "RE4 A", "FT1234A"),
        entry(kId2232, "RE4 B", "FT5678B"),
        entry(kId2232, "RE4 A", "FT5678A"),
    };
    CHECK(ftdiSelect(list, kVid, kPid2232, FtdiChannel::A, byDescription("RE4")) == 1u);
    CHECK(ftdiSelect(list, kVid, kPid2232, FtdiChannel::A, bySerial("FT5678")) == 3u);
    CHECK(ftdiSelect(list, kVid, kPid2232, FtdiChannel::A, byIndex(0)) == 1u);
    CHECK(ftdiSelect(list, kVid, kPid2232, FtdiChannel::A, byIndex(1)) == 3u);
    CHECK_FALSE(ftdiSelect(list, kVid, kPid2232, FtdiChannel::A, byIndex(2)));
}
