#pragma once
#include <algorithm>
#include <charconv>
#include <string_view>

namespace summit::printing {

// Ask the CSSOM in an isolated world, before opening a print dialog. WebKit
// parses the declarations, including invalid ones. Sheets inaccessible to
// CSSOM (such as cross-origin sheets without CORS) cannot supply a hint.
inline constexpr char kPaperScript[] = R"JS((() => {
    let size = "", important = false;
    const seen = new Set();
    function applies(media) {
        if (!media || !media.mediaText) return true;
        // The view is still displaying screen media.
        return matchMedia(media.mediaText.replace(/\b(print|screen)\b/gi,
            type => type.toLowerCase() === "print" ? "all" : "not all")).matches;
    }
    function sheet(s) {
        if (!s || s.disabled || seen.has(s) || !applies(s.media)) return;
        seen.add(s);
        try { rules(s.cssRules); } catch { }
    }
    function rules(list) {
        for (const r of list) {
            if (r instanceof CSSPageRule) {
                // The printer has one default sheet. Named pages, :left
                // and :right do not prescribe one for the whole document.
                if (r.selectorText) continue;
                const value = r.style.getPropertyValue("size");
                const strong = r.style.getPropertyPriority("size") === "important";
                if (value && (strong || !important)) {
                    size = value.toLowerCase();
                    important = strong;
                }
            } else if (r instanceof CSSImportRule) sheet(r.styleSheet);
            else if (r instanceof CSSMediaRule) {
                if (applies(r.media)) rules(r.cssRules);
            } else if (r instanceof CSSSupportsRule) {
                if (CSS.supports(r.conditionText)) rules(r.cssRules);
            } else if (typeof CSSLayerBlockRule !== "undefined" && r instanceof CSSLayerBlockRule)
                rules(r.cssRules);
        }
    }
    for (const s of document.styleSheets) sheet(s);
    for (const s of document.adoptedStyleSheets || []) sheet(s);
    if (!size || size === "auto") return "";
    if (size === "landscape" || size === "portrait") return size;
    const mm = 72 / 25.4;
    const papers = { a3:[297,420], a4:[210,297], a5:[148,210], b4:[250,353], b5:[176,250],
        "jis-b4":[257,364], "jis-b5":[182,257], letter:[215.9,279.4], legal:[215.9,355.6], ledger:[279.4,431.8] };
    const parts = size.split(/\s+/);
    const name = parts.find(word => Object.hasOwn(papers, word));
    let dimensions;
    if (name) {
        dimensions = papers[name].map(n => n * mm);
        if (parts.includes("landscape")) dimensions.reverse();
    } else {
        const units = {mm, cm:10*mm, in:72, pt:1, pc:12, px:0.75, q:mm/4};
        dimensions = parts.map(word => {
            const m = /^([0-9.]+)(mm|cm|in|pt|pc|px|q)$/.exec(word);
            return m && Number(m[1]) * units[m[2]];
        });
        if (dimensions.length === 1) dimensions.push(dimensions[0]);
    }
    if (dimensions.length !== 2 || !dimensions.every(n => n >= 72 && n <= 14400)) return "";
    return dimensions.map(n => Math.round(n * 100)).join(",");
})())JS";

// The only numerical results are two integer hundredths of a point.
// Leave the printer defaults alone if there is no usable suggestion.
template<class Paper> bool ApplySize(std::string_view hint, Paper& paper)
{
    if (hint == "portrait" || hint == "landscape") {
        if ((hint == "landscape") != (paper.width > paper.height)) std::swap(paper.width, paper.height);
        return true;
    }
    const auto comma = hint.find(',');
    if (comma == std::string_view::npos) return false;
    auto points = [](std::string_view text) {
        int n = 0;
        auto end = text.data() + text.size();
        auto result = std::from_chars(text.data(), end, n);
        if (result.ec != std::errc() || result.ptr != end || n < 7200 || n > 1440000) return 0.0;
        return n / 100.0;
    };
    const double width = points(hint.substr(0, comma)), height = points(hint.substr(comma + 1));
    if (!width || !height) return false;
    paper.width = width;
    paper.height = height;
    return true;
}
}
