#pragma once

// 定義ファイル (msxgca_cartridges.json、rebirth_modules.json、chip_waits.json) の読み込みに共通の部品。
// 誤りは「どこが・何が」だけを添えて HWError にする。ファイル名は呼び出し側の parse が前に付ける

#include "HWControllerBase.hpp"

#include <nlohmann/json.hpp>

#include <initializer_list>
#include <string>

namespace hw::catalog_json {

using json = nlohmann::json;

[[noreturn]] inline void bad(const std::string& where, const std::string& what)
{
    throw HWError(where + ": " + what);
}

// 「_」で始まるキーは注記として読み飛ばす。それ以外の知らないキーは綴りの誤りとして止める
inline void checkKeys(const json& obj, const std::string& where, std::initializer_list<const char*> known)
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
inline unsigned long readNumber(const json& obj, const char* key, const std::string& where, unsigned long max)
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

inline unsigned long readNumberOr(const json& obj, const char* key, const std::string& where,
                                  unsigned long max, unsigned long fallback)
{
    return obj.contains(key) ? readNumber(obj, key, where, max) : fallback;
}

inline std::string readString(const json& obj, const char* key, const std::string& where)
{
    const std::string at = where + "." + key;
    if (!obj.contains(key)) bad(at, "is required");
    if (!obj.at(key).is_string()) bad(at, "must be a string");
    std::string s = obj.at(key).get<std::string>();
    if (s.empty()) bad(at, "must not be empty");
    return s;
}

inline const json& readArray(const json& obj, const char* key, const std::string& where)
{
    const std::string at = where + "." + key;
    if (!obj.contains(key)) bad(at, "is required");
    if (!obj.at(key).is_array()) bad(at, "must be an array");
    return obj.at(key);
}

} // namespace hw::catalog_json
