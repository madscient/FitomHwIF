#include "RebirthModules.hpp"

#include "../common/CatalogJson.hpp"

#include <fstream>
#include <set>

namespace hw {

namespace {

using namespace catalog_json;

RebirthPort parsePort(const json& j, const std::string& where)
{
    checkKeys(j, where, {"address", "data"});
    RebirthPort p;
    p.address = static_cast<uint8_t>(readNumber(j, "address", where, ADDR_MASK));
    p.data    = static_cast<uint8_t>(readNumber(j, "data", where, ADDR_MASK));
    if (p.address == p.data) bad(where, "address and data must differ");
    return p;
}

RebirthChip parseChip(const json& j, const std::string& where)
{
    checkKeys(j, where, {"name", "chip", "alternatives", "clock_divider", "adpcm_ram_kb", "ports"});
    RebirthChip c;
    c.chips.push_back(readString(j, "chip", where));
    if (j.contains("alternatives")) {
        const json& alt = readArray(j, "alternatives", where);
        for (std::size_t i = 0; i < alt.size(); ++i) {
            const std::string at = where + ".alternatives[" + std::to_string(i) + "]";
            if (!alt[i].is_string() || alt[i].get<std::string>().empty()) bad(at, "must be a chip name");
            c.chips.push_back(alt[i].get<std::string>());
        }
    }
    std::set<std::string> seen;
    for (const auto& k : c.chips)
        if (!seen.insert(k).second) bad(where, "chip \"" + k + "\" is listed twice");
    c.name         = j.contains("name") ? readString(j, "name", where) : c.chips.front();
    c.clockDivider = static_cast<int>(readNumberOr(j, "clock_divider", where, 64, 1));
    if (c.clockDivider == 0) bad(where + ".clock_divider", "must not be 0");
    if (j.contains("adpcm_ram_kb")) {
        c.adpcmRamKb = static_cast<unsigned>(readNumber(j, "adpcm_ram_kb", where, RebirthChip::kMaxAdpcmRamKb));
        if (c.adpcmRamKb == 0) bad(where + ".adpcm_ram_kb", "must not be 0");
    }
    const json& ports = readArray(j, "ports", where);
    if (ports.empty()) bad(where + ".ports", "must not be empty");
    for (std::size_t i = 0; i < ports.size(); ++i)
        c.ports.push_back(parsePort(ports[i], where + ".ports[" + std::to_string(i) + "]"));
    return c;
}

RebirthModule parseModule(const json& j, const std::string& where)
{
    checkKeys(j, where, {"name", "description", "clock", "chips"});
    RebirthModule m;
    m.name = readString(j, "name", where);
    if (j.contains("description")) m.description = readString(j, "description", where);
    m.clock = static_cast<int>(readNumber(j, "clock", where, 0x7FFFFFFF));
    if (m.clock == 0) bad(where + ".clock", "must not be 0");
    const json& chips = readArray(j, "chips", where);
    if (chips.empty()) bad(where + ".chips", "must not be empty");
    std::set<std::string> names;
    for (std::size_t i = 0; i < chips.size(); ++i) {
        const std::string at = where + ".chips[" + std::to_string(i) + "]";
        RebirthChip c = parseChip(chips[i], at);
        if (!names.insert(c.name).second) bad(at, "duplicate chip name \"" + c.name + "\"");
        m.chips.push_back(std::move(c));
    }
    return m;
}

} // namespace

RebirthModule::Choice RebirthModule::choose(const std::string& key) const
{
    if (key.empty()) {
        if (chips.size() != 1) throw HWError("\"" + name + "\" has more than one chip; \"chip\" is required");
        return {0, chips[0].chips.front()};
    }
    for (std::size_t i = 0; i < chips.size(); ++i)
        if (chips[i].name == key) return {i, chips[i].chips.front()};
    Choice found;
    int matches = 0;
    for (std::size_t i = 0; i < chips.size(); ++i) {
        for (const auto& k : chips[i].chips) {
            if (k == key) {
                found = {i, k};
                ++matches;
            }
        }
    }
    if (matches == 0) throw HWError("\"" + name + "\" cannot carry \"" + key + "\"");
    if (matches > 1) throw HWError("\"" + name + "\" has more than one place for " + key + "; give the chip name");
    return found;
}

RebirthCatalog RebirthCatalog::parse(const nlohmann::json& root)
{
    try {
        return parseRoot(root);
    } catch (const HWError& e) {
        throw HWError(std::string(kFileName) + ": " + e.what());
    }
}

RebirthCatalog RebirthCatalog::parseRoot(const nlohmann::json& root)
{
    checkKeys(root, "(root)", {"modules"});
    const json& arr = readArray(root, "modules", "(root)");
    RebirthCatalog cat;
    std::set<std::string> seen;
    for (std::size_t i = 0; i < arr.size(); ++i) {
        const std::string where = "modules[" + std::to_string(i) + "]";
        RebirthModule m = parseModule(arr[i], where);
        if (!seen.insert(m.name).second) bad(where, "duplicate name \"" + m.name + "\"");
        cat.modules_.push_back(std::move(m));
    }
    return cat;
}

RebirthCatalog RebirthCatalog::load(const std::filesystem::path& path)
{
    std::ifstream ifs(path);
    if (!ifs) throw HWError(std::string("cannot open ") + path.string());
    json root;
    try {
        root = json::parse(ifs, nullptr, true, true);
    } catch (const json::exception& e) {
        throw HWError(path.string() + ": " + e.what());
    }
    return parse(root);
}

const RebirthModule* RebirthCatalog::find(const std::string& name) const
{
    for (const auto& m : modules_)
        if (m.name == name) return &m;
    return nullptr;
}

// ─── RebirthBusAdapter ──────────────────────────────────────────────────────

RebirthBusAdapter::RebirthBusAdapter(std::unique_ptr<HWControllerBase> inner, Mode mode,
                                     std::map<uint8_t, std::vector<RebirthPort>> portsBySlot,
                                     std::map<uint8_t, ChipWaitTable> waitsBySlot)
    : inner_(std::move(inner)), mode_(mode), ports_(std::move(portsBySlot)), waits_(std::move(waitsBySlot))
{
    if (!inner_) throw HWError("RebirthBusAdapter: no controller");
    if (mode_ == Mode::SpfmLight) {
        // 台のファームは A0 を自分で上げ下げするので、渡せるのは A1〜A3 だけ
        for (const auto& [slot, ports] : ports_)
            for (const auto& p : ports)
                if ((p.address & 1) != 0 || p.data != p.address + 1)
                    throw HWError("SPFM_LIGHT: slot " + std::to_string(slot) +
                                  ": a port must use A0 for address/data (address even, data = address + 1)");
    }
}

void RebirthBusAdapter::write(uint8_t slot, uint8_t addr, uint8_t data, uint8_t a_high)
{
    auto it = ports_.find(slot);
    if (it == ports_.end()) throw HWError("RebirthBusAdapter: slot " + std::to_string(slot) + " has no module");
    if (a_high >= it->second.size())
        throw HWError("RebirthBusAdapter: slot " + std::to_string(slot) + " has no port " + std::to_string(a_high));
    const RebirthPort& p = it->second[a_high];

    WriteWait w;
    if (auto wt = waits_.find(slot); wt != waits_.end()) w = wt->second.lookup(a_high, addr);

    // 別のチップへの書き込みで経った時間は、流れの時刻の差として差し引かれる
    if (auto r = readyAtUs_.find(slot); r != readyAtUs_.end()) {
        const uint64_t now = inner_->streamTimeUs();
        if (now < r->second) inner_->padUs(static_cast<unsigned>(r->second - now));
    }

    if (mode_ == Mode::Bus) {
        inner_->write(slot, p.address, addr);
        if (w.afterAddressUs > 0) inner_->padUs(w.afterAddressUs);
        inner_->write(slot, p.data, data);
    } else {
        inner_->write(slot, addr, data, static_cast<uint8_t>(p.address & 0x0E));
    }
    readyAtUs_[slot] = inner_->streamTimeUs() + w.afterDataUs;
}

void RebirthBusAdapter::writeBlock(uint8_t slot, uint8_t startAddr, const uint8_t* data, std::size_t len)
{
    for (std::size_t i = 0; i < len; ++i)
        write(slot, static_cast<uint8_t>(startAddr + i), data[i]);
}

} // namespace hw
