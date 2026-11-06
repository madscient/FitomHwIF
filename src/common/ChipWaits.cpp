#include "ChipWaits.hpp"

#include "CatalogJson.hpp"

#include <fstream>
#include <set>

namespace hw {

namespace {

using namespace catalog_json;

constexpr const char* kAfterAddress = "after_address_us";
constexpr const char* kAfterData    = "after_data_us";

WriteWait parseWait(const json& j, const std::string& where)
{
    WriteWait w;
    w.afterAddressUs = static_cast<unsigned>(readNumber(j, kAfterAddress, where, ChipWaitCatalog::kMaxUs));
    w.afterDataUs    = static_cast<unsigned>(readNumber(j, kAfterData, where, ChipWaitCatalog::kMaxUs));
    return w;
}

ChipWaitTable::Range parseRange(const json& j, const std::string& where)
{
    checkKeys(j, where, {"port", "from", "to", kAfterAddress, kAfterData});
    ChipWaitTable::Range r;
    r.port = static_cast<uint8_t>(readNumber(j, "port", where, 0xFF));
    r.from = static_cast<uint8_t>(readNumber(j, "from", where, 0xFF));
    r.to   = static_cast<uint8_t>(readNumber(j, "to", where, 0xFF));
    if (r.from > r.to) bad(where, "\"from\" must not be greater than \"to\"");
    if (j.contains(kAfterAddress))
        r.afterAddressUs = static_cast<unsigned>(readNumber(j, kAfterAddress, where, ChipWaitCatalog::kMaxUs));
    if (j.contains(kAfterData))
        r.afterDataUs = static_cast<unsigned>(readNumber(j, kAfterData, where, ChipWaitCatalog::kMaxUs));
    if (!r.afterAddressUs && !r.afterDataUs)
        bad(where, std::string("needs \"") + kAfterAddress + "\" or \"" + kAfterData + "\"");
    return r;
}

ChipWaitTable parseChip(const json& j, const std::string& where, std::string& name)
{
    checkKeys(j, where, {"chip", kAfterAddress, kAfterData, "registers"});
    name = readString(j, "chip", where);
    ChipWaitTable t;
    t.base = parseWait(j, where);
    if (j.contains("registers")) {
        const json& regs = readArray(j, "registers", where);
        for (std::size_t i = 0; i < regs.size(); ++i) {
            const std::string at = where + ".registers[" + std::to_string(i) + "]";
            ChipWaitTable::Range r = parseRange(regs[i], at);
            for (const auto& o : t.ranges)
                if (o.port == r.port && r.from <= o.to && o.from <= r.to)
                    bad(at, "overlaps another range of port " + std::to_string(r.port));
            t.ranges.push_back(r);
        }
    }
    return t;
}

} // namespace

WriteWait ChipWaitTable::lookup(uint8_t port, uint8_t reg) const
{
    WriteWait w = base;
    for (const auto& r : ranges) {
        if (r.port != port || reg < r.from || reg > r.to) continue;
        if (r.afterAddressUs) w.afterAddressUs = *r.afterAddressUs;
        if (r.afterDataUs)    w.afterDataUs    = *r.afterDataUs;
        break;
    }
    return w;
}

ChipWaitCatalog ChipWaitCatalog::parse(const nlohmann::json& root)
{
    try {
        return parseRoot(root);
    } catch (const HWError& e) {
        throw HWError(std::string(kFileName) + ": " + e.what());
    }
}

ChipWaitCatalog ChipWaitCatalog::parseRoot(const nlohmann::json& root)
{
    checkKeys(root, "(root)", {"default", "chips"});
    if (!root.contains("default")) bad("(root).default", "is required");
    const json& def = root.at("default");
    checkKeys(def, "default", {kAfterAddress, kAfterData});

    ChipWaitCatalog cat;
    cat.default_ = parseWait(def, "default");
    const json& arr = readArray(root, "chips", "(root)");
    std::set<std::string> seen;
    for (std::size_t i = 0; i < arr.size(); ++i) {
        const std::string where = "chips[" + std::to_string(i) + "]";
        std::string name;
        ChipWaitTable t = parseChip(arr[i], where, name);
        if (!seen.insert(name).second) bad(where, "duplicate chip \"" + name + "\"");
        cat.chips_.emplace_back(std::move(name), std::move(t));
    }
    return cat;
}

ChipWaitCatalog ChipWaitCatalog::load(const std::filesystem::path& path)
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

ChipWaitTable ChipWaitCatalog::forChip(const std::string& chip) const
{
    for (const auto& [name, table] : chips_)
        if (name == chip) return table;
    ChipWaitTable t;
    t.base = default_;
    return t;
}

bool ChipWaitCatalog::contains(const std::string& chip) const
{
    for (const auto& c : chips_)
        if (c.first == chip) return true;
    return false;
}

} // namespace hw
