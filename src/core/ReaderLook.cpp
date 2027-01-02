#include "ReaderLook.h"
#include <algorithm>
#include <iterator>

namespace summit {
namespace {
template<size_t N> bool Known(const ReaderChoice (&choices)[N], const std::string& id)
{
    return std::any_of(std::begin(choices), std::end(choices), [&](const auto& choice) { return id == choice.id; });
}

struct Colors {
    const char* theme;
    const char* scheme;
    const char *page, *text, *link, *quiet, *code;
};
constexpr Colors kColors[] = {
    { "light", "light", "#faf8f3", "#292925", "#286949", "#5c6057", "#eaeae4" },
    { "sepia", "light", "#f3e9d2", "#45361f", "#7a4312", "#6b5a3c", "#e7dabb" },
    { "gray", "dark", "#47494b", "#ebebe8", "#b5d9ff", "#cfd1cc", "#38393b" },
    { "dark", "dark", "#232621", "#e4e6dc", "#a7d7b0", "#b6bdaf", "#32372f" },
};
constexpr const char* kStyleID = "summit-reader-look";
}

int ReaderSizeStep(int size, bool larger)
{
    if (larger) {
        const auto next = std::upper_bound(std::begin(kReaderSizes), std::end(kReaderSizes), size);
        return next == std::end(kReaderSizes) ? size : *next;
    }
    const auto here = std::lower_bound(std::begin(kReaderSizes), std::end(kReaderSizes), size);
    return here == std::begin(kReaderSizes) ? size : *std::prev(here);
}

ReaderLook CleanReaderLook(ReaderLook look)
{
    const ReaderLook standard;
    if (!Known(kReaderThemes, look.theme)) look.theme = standard.theme;
    if (!Known(kReaderFonts, look.font)) look.font = standard.font;
    if (!Known(kReaderWidths, look.width)) look.width = standard.width;
    if (std::find(std::begin(kReaderSizes), std::end(kReaderSizes), look.size) == std::end(kReaderSizes)) look.size = standard.size;
    return look;
}

std::string ReaderLookCSS(const ReaderLook& wanted)
{
    const auto look = CleanReaderLook(wanted);
    std::string css;
    for (const auto& colors : kColors)
        if (look.theme == colors.theme)
            css += std::string("html{color-scheme:") + colors.scheme + "}body{background:" + colors.page + ";color:" + colors.text + "}a{color:" + colors.link
                + "}.source,.meta,figcaption{color:" + colors.quiet + "}pre{background:" + colors.code + "}";
    if (look.font != "serif")
        css += std::string("body{font-family:") + (look.font == "system" ? "system-ui,sans-serif" : "Helvetica,Arial,sans-serif") + "}";
    if (look.size != 100) {
        // The document's 20px, and 18px on a narrow screen.
        const auto size = [&](int pixels) { return std::to_string(pixels * look.size / 100) + "." + std::to_string(pixels * look.size % 100 / 10) + "px"; };
        css += "body{font-size:" + size(20) + "}@media(max-width:520px){body{font-size:" + size(18) + "}}";
    }
    if (look.width != "normal") css += std::string("main{max-width:") + (look.width == "narrow" ? "560px" : "1080px") + "}";
    return css;
}

std::string WithReaderLook(std::string html, const ReaderLook& look)
{
    const auto head = html.find("</head>");
    if (const auto css = ReaderLookCSS(look); head != std::string::npos && !css.empty())
        html.insert(head, std::string("<style id=\"") + kStyleID + "\">" + css + "</style>");
    return html;
}

std::string ReaderLookScript(const ReaderLook& look)
{
    const auto text = [](const std::string& value) { return nlohmann::json(value).dump(); };
    return "(() => { if (!document.querySelector('body > main > a.source')) return; let style = document.getElementById(" + text(kStyleID)
        + "); if (!style) { style = document.createElement('style'); style.id = " + text(kStyleID)
        + "; document.head.append(style); } style.textContent = " + text(ReaderLookCSS(look)) + "; })()";
}

nlohmann::json ReaderLookJson(const ReaderLook& look)
{
    return { { "theme", look.theme }, { "font", look.font }, { "size", look.size }, { "width", look.width } };
}

ReaderLook ReaderLookFromJson(const nlohmann::json& item)
{
    ReaderLook look;
    if (!item.is_object()) return look;
    const auto text = [&](const char* name, std::string& field) {
        if (auto value = item.find(name); value != item.end() && value->is_string()) field = value->get<std::string>();
    };
    text("theme", look.theme);
    text("font", look.font);
    text("width", look.width);
    if (auto size = item.find("size"); size != item.end() && size->is_number_integer())
        look.size = static_cast<int>(std::clamp<int64_t>(size->get<int64_t>(), 0, 1000));
    return CleanReaderLook(look);
}
}
