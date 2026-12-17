#include "PageLinks.h"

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

std::string MarkdownLink(std::string_view title, std::string_view url)
{
    std::string text, address;
    bool space = false;
    for (const char c : title) {
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            space = !text.empty();
            continue;
        }
        if (space) text += ' ';
        space = false;
        if (c == '[' || c == ']' || c == '\\') text += '\\';
        text += c;
    }
    for (const char c : url) {
        switch (c) {
        case ' ': address += "%20"; break;
        case '(': address += "%28"; break;
        case ')': address += "%29"; break;
        case '<': address += "%3C"; break;
        case '>': address += "%3E"; break;
        default: address += c;
        }
    }
    if (text.empty()) {
        for (const char c : address) {
            if (c == '[' || c == ']' || c == '\\') text += '\\';
            text += c;
        }
    }
    return "[" + text + "](" + address + ")";
}
}
