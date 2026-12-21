#pragma once
// Text for scripts the browser writes into pages (docs/browser-ui.md, "Page
// tools"): every value that comes from a person or a page goes through here.
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

namespace summit::pagescript {

// JSON that is also safe as JavaScript source anywhere in a script: no '<'
// (which could end a script element), and U+2028 and U+2029 as escapes.
// Invalid UTF-8 becomes U+FFFD.
inline std::string Literal(const nlohmann::json& value)
{
    const std::string json = value.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    std::string text;
    text.reserve(json.size());
    for (size_t i = 0; i < json.size(); ++i) {
        if (json[i] == '<') text += "\\u003c";
        else if (json.compare(i, 3, "\xe2\x80\xa8") == 0) { text += "\\u2028"; i += 2; }
        else if (json.compare(i, 3, "\xe2\x80\xa9") == 0) { text += "\\u2029"; i += 2; }
        else text += json[i];
    }
    return text;
}

// A cut that does not split a UTF-8 character.
inline std::string Clipped(std::string_view text, size_t limit)
{
    if (text.size() <= limit) return std::string(text);
    while (limit && (static_cast<unsigned char>(text[limit]) & 0xc0) == 0x80) --limit;
    return std::string(text.substr(0, limit));
}

inline int Integer(const nlohmann::json& object, const char* key, int fallback = 0)
{
    const auto value = object.find(key);
    if (value == object.end() || !value->is_number()) return fallback;
    const double number = value->get<double>();
    return number > -2e9 && number < 2e9 ? static_cast<int>(number) : fallback;
}

inline double Number(const nlohmann::json& object, const char* key, double fallback = 0)
{
    const auto value = object.find(key);
    return value != object.end() && value->is_number() ? value->get<double>() : fallback;
}

inline bool Flag(const nlohmann::json& object, const char* key)
{
    const auto value = object.find(key);
    return value != object.end() && value->is_boolean() && value->get<bool>();
}

inline std::string Text(const nlohmann::json& object, const char* key, size_t limit)
{
    const auto value = object.find(key);
    return value != object.end() && value->is_string() ? Clipped(value->get_ref<const std::string&>(), limit) : std::string();
}

} // namespace summit::pagescript
