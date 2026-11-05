#include "fitom/IHWPlugin.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

namespace {

// プロファイルには必ず MGA ではないポートの名前を書く。省くと VID:PID で本物の MGA を探しに行く
#if defined(_WIN32)
constexpr const char* kNotMga = "COM250";
#else
constexpr const char* kNotMga = "/dev/fitomhwif-test-not-mga";
#endif

class TempProfile {
public:
    explicit TempProfile(const std::string& body)
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        dir_ = fs::temp_directory_path() / ("fitomhwif_test_" + std::to_string(stamp));
        fs::create_directories(dir_);
        path_ = dir_ / "fitom_hw_profile.json";
        std::ofstream(path_) << body;
    }
    ~TempProfile()
    {
        std::error_code ec;
        fs::remove_all(dir_, ec);
    }
    std::string path() const { return path_.string(); }

private:
    fs::path dir_;
    fs::path path_;
};

std::string catalogPath()
{
    std::string p = (fs::path(FITOMHWIF_SOURCE_DIR) / "msxgca_cartridges.json").generic_string();
    return p;
}

std::string profile(const std::string& slot, const std::string& extra = "")
{
    return std::string(R"({ "msxgca_cartridges": ")") + catalogPath() + R"(", )" + extra +
           R"( "interfaces": [ { "type": "MSXGCA", "port": ")" + kNotMga + R"(", "slots": [ )" + slot + " ] } ] }";
}

} // namespace

TEST_CASE("plugin: MSXGCA profile errors are HW_ERR_INVALID_ARG")
{
    {
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "NO-SUCH-CARTRIDGE" })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "FM-PAC", "chip": "OPM" })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "FM-PAC", "cartridge_slot": 3 })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "FM-PAC" }, { "slot": 1, "cartridge": "SCC" })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "FM-PAC" }, { "slot": 0, "cartridge": "FM-PAC" })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        TempProfile p(R"({ "msxgca_cartridges": "no_such_file.json",
            "interfaces": [ { "type": "MSXGCA", "port": "x", "slots": [ { "slot": 0, "cartridge": "FM-PAC" } ] } ] })");
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    CHECK(HWPlugin_Enumerate() == nullptr);
}

TEST_CASE("plugin: a port that is not an MGA is not opened")
{
    TempProfile p(profile(R"({ "slot": 0, "cartridge": "FM-PAC" })"));
    CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_OPEN_FAILED);
    CHECK(HWPlugin_Enumerate() == nullptr);
}
