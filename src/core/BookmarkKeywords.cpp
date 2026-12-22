#include "Bookmarks.h"
#include "BookmarkQueries.h"
#include "Address.h"
#include <algorithm>
#include <cerrno>
#ifdef _WIN32
#include <unicode/ucnv.h>
#else
#include <dlfcn.h>
#endif
#include <functional>
#include <iterator>
#include <optional>

namespace summit {
namespace {
void UTF8(std::string& into, uint32_t value)
{
    if (value >= 0xd800 && value <= 0xdfff) value = 0xfffd;
    if (value < 0x80) into += char(value);
    else if (value < 0x800) { into += char(0xc0 | (value >> 6)); into += char(0x80 | (value & 63)); }
    else if (value < 0x10000) {
        into += char(0xe0 | (value >> 12)); into += char(0x80 | ((value >> 6) & 63)); into += char(0x80 | (value & 63));
    } else {
        into += char(0xf0 | (value >> 18)); into += char(0x80 | ((value >> 12) & 63));
        into += char(0x80 | ((value >> 6) & 63)); into += char(0x80 | (value & 63));
    }
}

// Firefox stores escaped POST templates and applies JavaScript unescape()
// before binding them. %XX denotes a Latin-1 code point, %uXXXX UTF-16.
std::string Unescape(std::string_view text)
{
    auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    auto code = [&](size_t start, size_t count) -> int {
        if (start + count > text.size()) return -1;
        int value = 0;
        for (size_t i = start; i < start + count; ++i) {
            if (hex(text[i]) < 0) return -1;
            value = value * 16 + hex(text[i]);
        }
        return value;
    };
    std::string result;
    for (size_t i = 0; i < text.size();) {
        if (text[i] == '%') {
            const bool unicode = i + 1 < text.size() && text[i + 1] == 'u';
            int value = code(i + (unicode ? 2 : 1), unicode ? 4 : 2);
            if (value >= 0) {
                i += unicode ? 6 : 3;
                if (unicode && value >= 0xd800 && value <= 0xdbff && text.substr(i, 2) == "%u") {
                    const int low = code(i + 2, 4);
                    if (low >= 0xdc00 && low <= 0xdfff) { value = 0x10000 + ((value - 0xd800) << 10) + low - 0xdc00; i += 6; }
                }
                UTF8(result, value);
                continue;
            }
        }
        result += text[i++];
    }
    return result;
}

#ifdef __ANDROID__
// Android's iconv only knows the Unicode encodings, and its native ICU has no
// converters. The Western encodings are the ones old search forms use most.
// Nothing if the charset is another one or a character is not in it.
std::optional<std::string> InWesternCharset(std::string_view input, std::string charset)
{
    std::transform(charset.begin(), charset.end(), charset.begin(), [](unsigned char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : char(c); });
    const bool latin1 = charset == "iso-8859-1" || charset == "iso8859-1" || charset == "latin1";
    const bool windows = charset == "windows-1252" || charset == "cp1252";
    if (!latin1 && !windows) return std::nullopt;
    // 0x80 to 0x9f of windows-1252; 0 where it has no character.
    static constexpr uint16_t kWindows[32] = {
        0x20ac, 0, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021, 0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017d, 0,
        0, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0, 0x017e, 0x0178 };
    std::string output;
    for (size_t i = 0; i < input.size();) {
        const auto first = static_cast<unsigned char>(input[i++]);
        if (first < 0x80) { output += char(first); continue; }
        const int more = first >= 0xc2 && first < 0xe0 ? 1 : first >= 0xe0 && first < 0xf0 ? 2 : -1;
        if (more < 0 || input.size() - i < size_t(more)) return std::nullopt;
        uint32_t value = first & (more == 1 ? 0x1f : 0x0f);
        for (int n = 0; n < more; ++n) {
            const auto next = static_cast<unsigned char>(input[i++]);
            if ((next & 0xc0) != 0x80) return std::nullopt;
            value = value << 6 | (next & 0x3f);
        }
        if (value >= 0xa0 && value <= 0xff) { output += char(value); continue; }
        if (latin1 && value >= 0x80 && value < 0xa0) { output += char(value); continue; }
        const auto found = windows ? std::find(std::begin(kWindows), std::end(kWindows), value) : std::end(kWindows);
        if (found == std::end(kWindows)) return std::nullopt;
        output += char(0x80 + (found - std::begin(kWindows)));
    }
    return output;
}
#endif

std::string InCharset(const std::string& input, const std::string& charset)
{
    if (charset.empty() || charset == "UTF-8" || charset == "utf-8") return input;
#ifdef __ANDROID__
    if (auto western = InWesternCharset(input, charset)) return *western;
#endif
#ifdef _WIN32
    // ICU ships with the Windows engine. Like iconv, reject characters that
    // cannot be represented, so the template falls back to the UTF-8 input.
    UErrorCode status = U_ZERO_ERROR;
    UConverter* converter = ucnv_open(charset.c_str(), &status);
    if (U_FAILURE(status)) return input;
    ucnv_setFromUCallBack(converter, UCNV_FROM_U_CALLBACK_STOP, nullptr, nullptr, nullptr, &status);
    std::string output(input.size() * 8 + 64, '\0');
    const auto size = ucnv_fromAlgorithmic(converter, UCNV_UTF8, output.data(), static_cast<int32_t>(output.size()),
        input.data(), static_cast<int32_t>(input.size()), &status);
    ucnv_close(converter);
    if (U_FAILURE(status)) return input;
    output.resize(size);
#else
    struct Converter {
#ifdef __HAIKU__
        void* library = dlopen("libiconv.so.2", RTLD_LAZY | RTLD_LOCAL);
        const char* prefix = "libiconv";
#elif defined(__APPLE__)
        // Not part of the C library, on macOS and iOS.
        void* library = dlopen("/usr/lib/libiconv.2.dylib", RTLD_LAZY | RTLD_LOCAL);
        const char* prefix = "iconv";
#else
        void* library = dlopen(nullptr, RTLD_LAZY | RTLD_LOCAL);
        const char* prefix = "iconv";
#endif
        using Open = void* (*)(const char*, const char*);
        using Convert = size_t (*)(void*, char**, size_t*, char**, size_t*);
        using Close = int (*)(void*);
        Open open = library ? reinterpret_cast<Open>(dlsym(library, (std::string(prefix) + "_open").c_str())) : nullptr;
        Convert convert = library ? reinterpret_cast<Convert>(dlsym(library, prefix)) : nullptr;
        Close close = library ? reinterpret_cast<Close>(dlsym(library, (std::string(prefix) + "_close").c_str())) : nullptr;
        ~Converter() { if (library) dlclose(library); }
    };
    static const Converter converter;
    if (!converter.open || !converter.convert || !converter.close) return input;
    void* state = converter.open(charset.c_str(), "UTF-8");
    if (state == reinterpret_cast<void*>(-1)) return input;
    std::string output(input.size() * 8 + 64, '\0');
    char* from = const_cast<char*>(input.data());
    char* to = output.data();
    size_t fromSize = input.size(), toSize = output.size();
    const bool converted = converter.convert(state, &from, &fromSize, &to, &toSize) != size_t(-1)
        && converter.convert(state, nullptr, nullptr, &to, &toSize) != size_t(-1);
    converter.close(state);
    // Firefox also falls back to UTF-8 for unavailable/failed conversions.
    if (!converted) return input;
    output.resize(output.size() - toSize);
#endif
    return output;
}

std::string EncodedParameter(const std::string& input, const std::string& charset)
{
    constexpr char hex[] = "0123456789ABCDEF";
    std::string result;
    for (unsigned char c : InCharset(input, charset)) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
            || std::string_view("-_.!~*'()").find(c) != std::string_view::npos) result += char(c);
        else { result += '%'; result += hex[c >> 4]; result += hex[c & 15]; }
    }
    return result;
}

bool Parameterized(const std::string& text) { return text.find("%s") != std::string::npos || text.find("%S") != std::string::npos; }
std::string Bind(const std::string& text, const std::string& encoded, const std::string& raw)
{
    std::string result;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 1 < text.size() && (text[i + 1] == 's' || text[i + 1] == 'S')) {
            const auto& value = text[++i] == 's' ? encoded : raw;
            if (result.size() + value.size() > 1024 * 1024) return std::string(1024 * 1024 + 1, 'x');
            result += value;
        } else result += text[i];
    }
    return result;
}
}

std::optional<BookmarkNavigation> Bookmarks::ResolveKeyword(std::string_view input) const
{
    const auto text = Trim(input);
    if (text.empty() || text.size() > 65536
        || std::any_of(text.begin(), text.end(), [](unsigned char c) { return c < 32 || c == 127; })) return std::nullopt;
    const auto end = text.find(' ');
    auto name = text.substr(0, end);
    if (name.find_first_of(":/") != std::string::npos) return std::nullopt;
    for (char& c : name) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    const auto parameter = end == std::string::npos ? std::string() : Trim(text.substr(end + 1));
    const BookmarkNode* bookmark = nullptr;
    const BookmarkKeyword* keyword = nullptr;
    bool ambiguous = false;
    std::function<void(const BookmarkNode&)> visit = [&](const BookmarkNode& folder) {
        for (const auto& child : folder.children) {
            if (child.folder) { visit(child); continue; }
            if (child.separator) continue;
            for (const auto& candidate : child.metadata.keywords) if (candidate.name == name) {
                if (keyword && (bookmark->url != child.url || !(*keyword == candidate)
                    || (IsBookmarkQueryURL(child.url) && bookmark->origin.scope != child.origin.scope))) ambiguous = true;
                else { bookmark = &child; keyword = &candidate; }
            }
        }
    };
    visit(Bar()); visit(Other());
    if (!keyword) return std::nullopt;
    BookmarkNavigation result;
    if (ambiguous) {
        result.error = "More than one bookmark uses the shortcut “" + name + "”. Edit their keywords in Bookmarks.";
        return result;
    }
    result.url = bookmark->url;
    result.bookmarkID = bookmark->id;
    result.title = bookmark->title;
    result.post = !keyword->postData.empty();
    const auto decoded = Unescape(keyword->postData);
    const bool urlParameter = Parameterized(result.url), postParameter = Parameterized(decoded);
    if (!urlParameter && !postParameter && !parameter.empty()) return std::nullopt;
    auto charset = keyword->charset;
    if (urlParameter || postParameter) {
        const auto suffix = result.url.rfind("&mozcharset=");
        if (suffix != std::string::npos) {
            const auto value = result.url.substr(suffix + 12);
            if (!value.empty() && value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string::npos) {
                charset = value;
                result.url.resize(suffix);
            }
        }
        const auto encoded = EncodedParameter(parameter, charset);
        result.url = Bind(result.url, encoded, parameter);
        result.postData = postParameter ? Bind(decoded, encoded, parameter) : keyword->postData;
    } else result.postData = keyword->postData;
    // Only a resolved, saved keyword can enter the bookmarklet route; raw
    // javascript typed/pasted into the address field is still rejected.
    const auto address = IsBookmarkletURL(result.url) || IsBookmarkQueryURL(result.url)
        ? Address{result.url, {}, false} : ResolveAddress(result.url);
    if (!address.error.empty() || !IsBookmarkableURL(result.url)
        || result.postData.size() > 1024 * 1024 || result.postData.find('\0') != std::string::npos)
        result.error = "The bookmark shortcut produces an invalid or oversized request.";
    else if (result.post && address.url.rfind("http://", 0) != 0 && address.url.rfind("https://", 0) != 0)
        result.error = "A bookmark with POST search data needs an HTTP or HTTPS address.";
    else result.url = address.url;
    return result;
}
}
