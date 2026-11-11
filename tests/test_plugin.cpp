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

std::string rebirthPath()
{
    return (fs::path(FITOMHWIF_SOURCE_DIR) / "rebirth_modules.json").generic_string();
}

// RE1・RE4 はどの装置とも一致しない description で、SPFM Light は MGA ではないポートで書く
std::string rebirthProfile(const std::string& type, const std::string& slots)
{
    const std::string ident = (type == "SPFM_LIGHT")
        ? std::string(R"("port": ")") + kNotMga + R"(", )"
        : std::string(R"("description": "fitomhwif-test-no-such-device", )");
    return std::string(R"({ "rebirth_modules": ")") + rebirthPath() + R"(", "interfaces": [ { "type": ")" + type +
           R"(", )" + ident + R"("slots": [ )" + slots + " ] } ] }";
}

} // namespace

TEST_CASE("plugin: RE:Birth module profile errors are HW_ERR_INVALID_ARG")
{
    const std::pair<const char*, const char*> cases[] = {
        {"RE1", R"({ "slot": 0, "chip": "OPM" })"},                                      // module が無い
        {"RE1", R"({ "slot": 0, "module": "NO-SUCH-MODULE" })"},
        {"RE1", R"({ "slot": 0, "module": "RE1-YM2151", "chip": "OPN" })"},              // 載せられない
        {"RE1", R"({ "slot": 16, "module": "RE1-YM2151" })"},                            // 0〜15
        {"RE1", R"({ "slot": 0, "module": "RE1-YM2151" }, { "slot": 0, "module": "RE1-YM2203" })"},
        {"RE1", R"({ "slot": 0, "module": "RE1-YM2151", "module_clock": 0 })"},
        {"RE1", R"({ "slot": 0, "module": "RE1-YM2151", "adpcm_ram_kb": 256 })"},         // ADPCM の RAM が無い
        {"RE4", R"({ "slot": 0, "module": "RE1-Y8950", "adpcm_ram_kb": 300 })"},
        {"RE4", R"({ "slot": 16, "module": "RE1-YM2151" })"},                            // 0〜15
        {"SPFM_LIGHT", R"({ "slot": 2, "module": "RE1-YM2151" })"},                      // 台は 0 と 1
        {"RE1", R"({ "slot": 0, "module": "RE1-YM2608", "adpcm_type": "OPNA" })"},       // メモリはチップで決まる
    };
    for (const auto& [type, slots] : cases) {
        INFO(type << " " << slots);
        TempProfile p(rebirthProfile(type, slots));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        TempProfile p(R"({ "rebirth_modules": "no_such_file.json", "interfaces": [ { "type": "RE1",
            "description": "fitomhwif-test-no-such-device", "slots": [ { "slot": 0, "module": "RE1-YM2151" } ] } ] })");
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    CHECK(HWPlugin_Enumerate() == nullptr);
}

// 開くところまで進むので、プロファイルの読み取りが通ったことも分かる
TEST_CASE("plugin: RE4 accepts slots up to 15 (module expander)")
{
    TempProfile p(rebirthProfile("RE4", R"({ "slot": 15, "module": "RE1-YM2151" })"));
    CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_OPEN_FAILED);
    CHECK(HWPlugin_Enumerate() == nullptr);
}

// RE1-EXT400 は 4 枚まで数珠つなぎにでき、/EXSEL0-3 の番号で 16 枚を選ぶ
TEST_CASE("plugin: RE1 accepts slots up to 15 (RE1-EXT400)")
{
    TempProfile p(rebirthProfile("RE1", R"({ "slot": 15, "module": "RE1-YM2151" })"));
    CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_OPEN_FAILED);
    CHECK(HWPlugin_Enumerate() == nullptr);
}

TEST_CASE("plugin: an SPFM Light port that does not exist is not opened")
{
    TempProfile p(rebirthProfile("SPFM_LIGHT",
        R"({ "slot": 0, "module": "RE1-YMF288M+", "chip": "OPN2L", "module_clock": 7670454 },
           { "slot": 1, "module": "RE1-Y8950", "adpcm_ram_kb": 32 })"));
    CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_OPEN_FAILED);
    CHECK(HWPlugin_Enumerate() == nullptr);
}

TEST_CASE("plugin: the SPFM tower takes no slots from the profile")
{
    const std::string port = std::string(R"("port": ")") + kNotMga + R"(")";
    {
        TempProfile p(R"({ "interfaces": [ { "type": "SPFM_TOWER", )" + port +
                      R"(, "slots": [ { "slot": 0, "chip": "OPNA", "clock": 8000000 } ] } ] })");
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        // スロットを書かなければプロファイルは通り、存在しないポートを開くところで止まる
        TempProfile p(R"({ "interfaces": [ { "type": "SPFM_TOWER", )" + port + R"( } ] })");
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_OPEN_FAILED);
    }
    CHECK(HWPlugin_Enumerate() == nullptr);
}

TEST_CASE("plugin: MSXGCA profile errors are HW_ERR_INVALID_ARG")
{
    {
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "MSE+FS-CA1", "chip": "Y8950", "adpcm_type": "Y8950" })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "NO-SUCH-CARTRIDGE" })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        // MGA に直接挿して使えないカートリッジには、単体の定義が無い
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "FM-PAC" })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        // MoonSound は +12V を使うので、12V の無い MGA に直接は挿せない
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "MoonSound" })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        // AudioWave は MGA に直接挿すと音が出ない (12V かスロットのクロックかは分けていない)
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "AudioWave" })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "MSE+FM-PAC", "chip": "OPM" })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "MSE+FM-PAC" })"));  // チップが 3 つあるのに chip が無い
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "MSE+FM-PAC", "chip": "OPLL" })"));  // OPLL が 2 つある
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "MSE+MoonSound", "chip": "OPL4", "cartridge_slot": 3 })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "MSE+MoonSound", "chip": "OPL4" },
                                 { "slot": 1, "cartridge": "MSE+SCC", "chip": "SCC" })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "MSE+MoonSound", "chip": "OPL4" },
                                 { "slot": 0, "cartridge": "MSE+MoonSound", "chip": "OPL4" })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        // Y8960 にはスロットのクロックで動くチップが無い
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "Y8960", "chip": "OPM", "slot_clock": 3579545 })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "MSE+FM-PAC", "chip": "MSE/OPLL", "slot_clock": 3579545 },
                                 { "slot": 1, "cartridge": "MSE+FM-PAC", "chip": "FM-PAC/OPLL", "slot_clock": 4000000 })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "MSE", "chip": "MSE/OPLL", "slot_clock": 0 })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        // MSE の OPLL に ADPCM の RAM は無い
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "MSE+FS-CA1", "chip": "MSE/OPLL", "adpcm_ram_kb": 256 })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    for (int kb : {0, 257}) {
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "MSE+FS-CA1", "chip": "Y8950", "adpcm_ram_kb": )" +
                              std::to_string(kb) + " }"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    {
        TempProfile p(R"({ "msxgca_cartridges": "no_such_file.json",
            "interfaces": [ { "type": "MSXGCA", "port": "x",
                              "slots": [ { "slot": 0, "cartridge": "MSE+MoonSound", "chip": "OPL4" } ] } ] })");
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_INVALID_ARG);
    }
    CHECK(HWPlugin_Enumerate() == nullptr);
}

// 開くところまで進むので、プロファイルの読み取りが通ったことも分かる
TEST_CASE("plugin: a port that is not an MGA is not opened")
{
    {
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "MSE+MoonSound", "chip": "OPL4" })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_OPEN_FAILED);
    }
    {
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "MSE+FM-PAC", "chip": "MSE/OPLL", "slot_clock": 4000000 },
                                 { "slot": 1, "cartridge": "MSE+FM-PAC", "chip": "SSG" },
                                 { "slot": 2, "cartridge": "MSE+FM-PAC", "chip": "FM-PAC/OPLL", "slot_clock": 4000000 })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_OPEN_FAILED);
    }
    {
        TempProfile p(profile(R"({ "slot": 0, "cartridge": "MSE+FS-CA1", "chip": "Y8950", "adpcm_ram_kb": 256 })"));
        CHECK(HWPlugin_Init(p.path().c_str()) == HW_ERR_OPEN_FAILED);
    }
    CHECK(HWPlugin_Enumerate() == nullptr);
}
