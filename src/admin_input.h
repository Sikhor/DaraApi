#pragma once
#include <boost/locale/utf.hpp>
#include <charconv>
#include <cstring>
#include <json-c/json.h>
#include <string>
#include <string_view>

namespace admin_input {
inline bool decode(std::string_view raw, std::string& value)
{
    while (!raw.empty()) {
        char c = raw.front();
        raw.remove_prefix(1);
        if (c == '%') {
            if (raw.size() < 2) return false;
            unsigned byte;
            auto end = raw.data() + 2;
            if (std::from_chars(raw.data(), end, byte, 16).ptr != end) return false;
            c = static_cast<char>(byte);
            raw.remove_prefix(2);
        } else if (c == '+') {
            c = ' ';
        }
        if (c == '\0') return false;
        value += c;
    }
    return true;
}

inline bool validText(const std::string& value, unsigned limit)
{
    namespace utf = boost::locale::utf;
    auto it = value.begin();
    while (it != value.end()) {
        auto cp = utf::utf_traits<char>::decode(it, value.end());
        if (cp == utf::illegal || cp == utf::incomplete || limit-- == 0) return false;
    }
    return true;
}

// json-c keeps only the last occurrence of a key. Reject ambiguous publications
// before removing audit fields or applying the default progress policy.
inline size_t memberCount(std::string_view json)
{
    bool quoted = false;
    size_t count = 0;
    for (size_t i = 0; i < json.size(); ++i) {
        if (quoted && json[i] == '\\') ++i;
        else if (json[i] == '"') quoted = !quoted;
        else if (!quoted && json[i] == ':') ++count;
    }
    return count;
}

inline bool textField(json_object* value, unsigned limit)
{
    return json_object_is_type(value, json_type_string) &&
           std::strlen(json_object_get_string(value)) == size_t(json_object_get_string_len(value)) &&
           validText(json_object_get_string(value), limit);
}

// After syntax validation, reject strings json-c can change silently:
// truncated NUL keys, unpaired UTF-16 surrogates and unescaped controls.
inline bool validStrings(std::string_view body)
{
    bool quoted = false, highSurrogate = false;
    for (size_t i = 0; i < body.size(); ++i) {
        if (highSurrogate && body.substr(i, 2) != "\\u") return false;
        if (body[i] == '"') quoted = !quoted;
        if (quoted && static_cast<unsigned char>(body[i]) < 0x20) return false;
        if (body[i] != '\\') continue;
        if (++i == body.size()) return false;
        if (body[i] != 'u') continue;
        unsigned cp;
        const auto digits = body.substr(i + 1, 4);
        if (digits.size() != 4 || std::from_chars(digits.begin(), digits.end(), cp, 16).ptr != digits.end() ||
            cp == 0 || highSurrogate != (cp >= 0xdc00 && cp <= 0xdfff)) return false;
        highSurrogate = cp >= 0xd800 && cp <= 0xdbff;
        i += 4;
    }
    return !highSurrogate;
}
} // namespace admin_input
