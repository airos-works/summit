#include "PageLinks.h"
#include "Address.h"

namespace summit {
std::optional<std::string> WithTextDirective(std::string_view url, std::string_view directive)
{
    if (!directive.starts_with("text=") || directive.size() <= 5 || directive.size() > 8192) return std::nullopt;
    for (const char c : directive) {
        const bool safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
            || std::string_view("%-_.!~*'(),=").find(c) != std::string_view::npos;
        if (!safe) return std::nullopt;
    }
    std::string link(url);
    const auto hash = link.find('#');
    if (hash == std::string::npos) return link + "#:~:" + std::string(directive);
    // The fragment directive (":~:" on) is the browser's; the page's own
    // fragment before it stays.
    if (const auto directives = link.find(":~:", hash); directives != std::string::npos) link.resize(directives);
    return link + ":~:" + std::string(directive);
}

namespace {
// CommonMark interprets character references in both parts of a link.
// Escape only a possible reference, leaving ordinary query separators alone.
bool LooksLikeReference(std::string_view tail)
{
    tail = tail.substr(0, 32);
    if (tail.starts_with('#')) tail.remove_prefix(1);
    const auto end = tail.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789");
    return end != 0 && end != tail.npos && tail[end] == ';';
}

size_t LineSeparator(std::string_view text)
{
    if (text.starts_with("\u2028") || text.starts_with("\u2029")) return 3;
    if (text.starts_with("\u0085")) return 2;
    return 0;
}

std::string OneLine(std::string_view title)
{
    std::string line;
    bool space = false;
    while (!title.empty()) {
        const size_t separator = LineSeparator(title);
        if (separator || static_cast<unsigned char>(title.front()) <= ' ' || title.front() == 127) {
            title.remove_prefix(separator ? separator : 1);
            space = !line.empty();
            continue;
        }
        if (space) line += ' ';
        space = false;
        line += title.front();
        title.remove_prefix(1);
    }
    return line;
}

std::string EscapeMarkdown(std::string_view text, bool label)
{
    constexpr std::string_view formatting = "\\[]*_`<>~|";
    std::string result;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if ((label && formatting.find(c) != formatting.npos) || (c == '&' && LooksLikeReference(text.substr(i + 1))))
            result += '\\';
        result += c;
    }
    return result;
}

bool AddressTitle(std::string_view title, std::string_view original)
{
    if (title.ends_with('/')) title.remove_suffix(1);
    if (original.ends_with('/')) original.remove_suffix(1);
    if (title == original) return true;
    if (original.starts_with("https://")) original.remove_prefix(8);
    else if (original.starts_with("http://")) original.remove_prefix(7);
    else return false;
    return title == original || (original.starts_with("www.") && title == original.substr(4));
}
}

std::string MarkdownLink(std::string_view title, std::string_view url, std::string_view originalURL)
{
    auto line = OneLine(title);
    if (!line.empty() && !originalURL.empty() && url != originalURL
        && (AddressTitle(line, originalURL) || AddressTitle(line, DisplayAddress(originalURL))))
        line.clear();
    constexpr char hex[] = "0123456789ABCDEF";
    std::string address;
    while (!url.empty()) {
        const auto c = static_cast<unsigned char>(url.front());
        const size_t separator = LineSeparator(url);
        if (separator || c <= ' ' || c == 127 || c == '(' || c == ')' || c == '<' || c == '>' || c == '\\') {
            for (unsigned char byte : url.substr(0, separator ? separator : 1)) {
                address += '%';
                address += hex[byte >> 4];
                address += hex[byte & 15];
            }
        } else address += url.front();
        url.remove_prefix(separator ? separator : 1);
    }
    return "[" + EscapeMarkdown(line.empty() ? address : line, true) + "](" + EscapeMarkdown(address, false) + ")";
}
}
