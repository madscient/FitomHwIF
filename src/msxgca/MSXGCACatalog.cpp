#include "MSXGCACatalog.hpp"

#include <fstream>
#include <initializer_list>
#include <set>

namespace hw {

namespace {

using json = nlohmann::json;

[[noreturn]] void bad(const std::string& where, const std::string& what)
{
    throw HWError(std::string(CartridgeCatalog::kFileName) + ": " + where + ": " + what);
}

// 「_」で始まるキーは注記として読み飛ばす。それ以外の知らないキーは綴りの誤りとして止める
void checkKeys(const json& obj, const std::string& where, std::initializer_list<const char*> known)
{
    if (!obj.is_object()) bad(where, "must be an object");
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        const std::string& k = it.key();
        if (!k.empty() && k[0] == '_') continue;
        bool ok = false;
        for (const char* n : known) {
            if (k == n) { ok = true; break; }
        }
        if (!ok) bad(where, "unknown key \"" + k + "\"");
    }
}

// 数値か、"0x" で始まる 16 進の文字列
unsigned long readNumber(const json& obj, const char* key, const std::string& where, unsigned long max)
{
    const std::string at = where + "." + key;
    if (!obj.contains(key)) bad(at, "is required");
    const json& v = obj.at(key);
    unsigned long n = 0;
    if (v.is_number_unsigned()) {
        n = v.get<unsigned long>();
    } else if (v.is_number_integer()) {
        long long s = v.get<long long>();
        if (s < 0) bad(at, "must not be negative");
        n = static_cast<unsigned long>(s);
    } else if (v.is_string()) {
        const std::string s = v.get<std::string>();
        if (s.size() < 3 || s[0] != '0' || (s[1] != 'x' && s[1] != 'X'))
            bad(at, "string must be hexadecimal starting with 0x");
        std::size_t used = 0;
        try {
            n = std::stoul(s.substr(2), &used, 16);
        } catch (const std::exception&) {
            bad(at, "invalid hexadecimal \"" + s + "\"");
        }
        if (used != s.size() - 2) bad(at, "invalid hexadecimal \"" + s + "\"");
    } else {
        bad(at, "must be a number or a 0x string");
    }
    if (n > max) bad(at, "out of range (max " + std::to_string(max) + ")");
    return n;
}

unsigned long readNumberOr(const json& obj, const char* key, const std::string& where,
                           unsigned long max, unsigned long fallback)
{
    return obj.contains(key) ? readNumber(obj, key, where, max) : fallback;
}

std::string readString(const json& obj, const char* key, const std::string& where)
{
    const std::string at = where + "." + key;
    if (!obj.contains(key)) bad(at, "is required");
    if (!obj.at(key).is_string()) bad(at, "must be a string");
    std::string s = obj.at(key).get<std::string>();
    if (s.empty()) bad(at, "must not be empty");
    return s;
}

BusSpace readSpace(const json& obj, const std::string& where)
{
    const std::string s = readString(obj, "space", where);
    if (s == "io")  return BusSpace::Io;
    if (s == "mem") return BusSpace::Mem;
    bad(where + ".space", "must be \"io\" or \"mem\"");
}

const json& readArray(const json& obj, const char* key, const std::string& where)
{
    const std::string at = where + "." + key;
    if (!obj.contains(key)) bad(at, "is required");
    if (!obj.at(key).is_array()) bad(at, "must be an array");
    return obj.at(key);
}

BusWrite parseBusWrite(const json& j, const std::string& where)
{
    checkKeys(j, where, {"space", "address", "data"});
    BusWrite w;
    w.space   = readSpace(j, where);
    w.address = static_cast<uint16_t>(readNumber(j, "address", where, 0xFFFF));
    w.data    = static_cast<uint8_t>(readNumber(j, "data", where, 0xFF));
    return w;
}

ChipPort parsePort(const json& j, const std::string& where)
{
    if (!j.is_object()) bad(where, "must be an object");
    const std::string type = readString(j, "type", where);
    ChipPort p;
    if (type == "latch") {
        checkKeys(j, where, {"type", "space", "address", "data",
                             "wait_after_address_us", "wait_after_data_us", "busy"});
        p.kind               = ChipPort::Kind::Latch;
        p.space              = readSpace(j, where);
        p.address            = static_cast<uint16_t>(readNumber(j, "address", where, 0xFFFF));
        p.data               = static_cast<uint16_t>(readNumber(j, "data", where, 0xFFFF));
        p.waitAfterAddressUs = static_cast<uint16_t>(readNumberOr(j, "wait_after_address_us", where, 0xFFFF, 0));
        p.waitAfterDataUs    = static_cast<uint16_t>(readNumberOr(j, "wait_after_data_us", where, 0xFFFF, 0));
    } else if (type == "window") {
        checkKeys(j, where, {"type", "space", "base", "size", "wait_us", "busy"});
        p.kind            = ChipPort::Kind::Window;
        p.space           = readSpace(j, where);
        p.address         = static_cast<uint16_t>(readNumber(j, "base", where, 0xFFFF));
        p.size            = static_cast<uint16_t>(readNumber(j, "size", where, 0x100));
        p.waitAfterDataUs = static_cast<uint16_t>(readNumberOr(j, "wait_us", where, 0xFFFF, 0));
        if (p.size == 0) bad(where + ".size", "must not be 0");
        if (static_cast<unsigned long>(p.address) + p.size > 0x10000)
            bad(where, "window runs past FFFFh");
    } else {
        bad(where + ".type", "must be \"latch\" or \"window\"");
    }
    if (j.contains("busy")) {
        const std::string bw = where + ".busy";
        const json& b = j.at("busy");
        checkKeys(b, bw, {"space", "address", "mask"});
        BusyPoll poll;
        poll.space   = readSpace(b, bw);
        poll.address = static_cast<uint16_t>(readNumber(b, "address", bw, 0xFFFF));
        poll.mask    = static_cast<uint8_t>(readNumber(b, "mask", bw, 0xFF));
        if (poll.mask == 0) bad(bw + ".mask", "must not be 0");
        p.busy = poll;
    }
    return p;
}

CartridgeChip parseChip(const json& j, const std::string& where)
{
    checkKeys(j, where, {"name", "chip", "clock", "clock_divider", "adpcm_ram_kb", "ports"});
    CartridgeChip c;
    c.chip = readString(j, "chip", where);
    c.name = j.contains("name") ? readString(j, "name", where) : c.chip;
    if (j.contains("clock") && j.at("clock").is_string() && j.at("clock").get<std::string>() == "slot") {
        c.onSlotClock  = true;
        c.clockDivider = static_cast<int>(readNumberOr(j, "clock_divider", where, 64, 1));
        if (c.clockDivider == 0) bad(where + ".clock_divider", "must not be 0");
    } else {
        c.clock = static_cast<int>(readNumber(j, "clock", where, 0x7FFFFFFF));
        if (j.contains("clock_divider")) bad(where + ".clock_divider", "needs \"clock\": \"slot\"");
    }
    if (j.contains("adpcm_ram_kb")) {
        c.adpcmRamKb = static_cast<unsigned>(readNumber(j, "adpcm_ram_kb", where, CartridgeChip::kMaxAdpcmRamKb));
        if (c.adpcmRamKb == 0) bad(where + ".adpcm_ram_kb", "must not be 0");
    }
    const json& ports = readArray(j, "ports", where);
    if (ports.empty()) bad(where + ".ports", "must not be empty");
    if (ports.size() > 0x100) bad(where + ".ports", "at most 256 ports");
    for (std::size_t i = 0; i < ports.size(); ++i)
        c.ports.push_back(parsePort(ports[i], where + ".ports[" + std::to_string(i) + "]"));
    return c;
}

CartridgeDef parseCartridge(const json& j, const std::string& where)
{
    checkKeys(j, where, {"name", "description", "power_on_wait_ms", "slot_clock", "init", "chips"});
    CartridgeDef d;
    d.name = readString(j, "name", where);
    if (j.contains("description")) d.description = readString(j, "description", where);
    d.powerOnWaitMs = static_cast<unsigned>(readNumberOr(j, "power_on_wait_ms", where, 60000, 0));
    d.slotClock     = static_cast<int>(readNumberOr(j, "slot_clock", where, 0x7FFFFFFF, 0));
    if (j.contains("slot_clock") && d.slotClock == 0) bad(where + ".slot_clock", "must not be 0");
    if (j.contains("init")) {
        const json& init = readArray(j, "init", where);
        for (std::size_t i = 0; i < init.size(); ++i)
            d.init.push_back(parseBusWrite(init[i], where + ".init[" + std::to_string(i) + "]"));
    }
    const json& chips = readArray(j, "chips", where);
    if (chips.empty()) bad(where + ".chips", "must not be empty");
    std::set<std::string> seen;
    for (std::size_t i = 0; i < chips.size(); ++i) {
        CartridgeChip c = parseChip(chips[i], where + ".chips[" + std::to_string(i) + "]");
        if (!seen.insert(c.name).second)
            bad(where + ".chips[" + std::to_string(i) + "]", "duplicate chip name \"" + c.name + "\"");
        d.chips.push_back(std::move(c));
    }
    // スロットのクロックは MGA からは正確に出ないので、使うなら定義に値が要る
    if (d.usesSlotClock() && d.slotClock == 0) bad(where + ".slot_clock", "is required by a chip on the slot clock");
    if (!d.usesSlotClock() && d.slotClock != 0) bad(where + ".slot_clock", "no chip is on the slot clock");
    return d;
}

} // namespace

bool CartridgeDef::usesSlotClock() const
{
    for (const auto& c : chips)
        if (c.onSlotClock) return true;
    return false;
}

std::size_t CartridgeDef::chipIndex(const std::string& key) const
{
    for (std::size_t i = 0; i < chips.size(); ++i)
        if (chips[i].name == key) return i;
    std::size_t found = chips.size();
    int matches = 0;
    for (std::size_t i = 0; i < chips.size(); ++i) {
        if (chips[i].chip == key) {
            found = i;
            ++matches;
        }
    }
    if (matches == 0) throw HWError("MSXGCA: \"" + name + "\" has no chip \"" + key + "\"");
    if (matches > 1)
        throw HWError("MSXGCA: \"" + name + "\" has more than one " + key + "; give the chip name");
    return found;
}

int CartridgeDef::chipClock(std::size_t index, int slotClockOverride) const
{
    const CartridgeChip& c = chips.at(index);
    if (!c.onSlotClock) return c.clock;
    return (slotClockOverride > 0 ? slotClockOverride : slotClock) / c.clockDivider;
}

CartridgeCatalog CartridgeCatalog::parse(const nlohmann::json& root)
{
    checkKeys(root, "(root)", {"cartridges"});
    const json& arr = readArray(root, "cartridges", "(root)");
    CartridgeCatalog cat;
    std::set<std::string> seen;
    for (std::size_t i = 0; i < arr.size(); ++i) {
        const std::string where = "cartridges[" + std::to_string(i) + "]";
        CartridgeDef d = parseCartridge(arr[i], where);
        if (!seen.insert(d.name).second) bad(where, "duplicate name \"" + d.name + "\"");
        cat.defs_.push_back(std::move(d));
    }
    return cat;
}

CartridgeCatalog CartridgeCatalog::load(const std::filesystem::path& path)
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

const CartridgeDef* CartridgeCatalog::find(const std::string& name) const
{
    for (const auto& d : defs_)
        if (d.name == name) return &d;
    return nullptr;
}

} // namespace hw
