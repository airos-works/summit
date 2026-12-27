#include "PageTweaks.h"

#include <algorithm>
#include <cctype>

namespace summit {
namespace {
std::string Lower(std::string_view text)
{
    std::string lower(text);
    for (auto& character : lower) character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    return lower;
}

// The text as a JavaScript string literal.
std::string Quoted(std::string_view text)
{
    std::string quoted = "\"";
    for (const char character : text) {
        const auto byte = static_cast<unsigned char>(character);
        if (character == '"' || character == '\\') { quoted += '\\'; quoted += character; }
        else if (byte < 0x20 || character == '<' || character == '>') {
            static const char* digits = "0123456789abcdef";
            quoted += "\\u00";
            quoted += digits[byte >> 4];
            quoted += digits[byte & 15];
        } else quoted += character;
    }
    return quoted + "\"";
}

// Removes a CSS function (name followed by '(') with its arguments,
// balanced parentheses and quoted strings included, wherever it is (any
// case, also as part of a longer name such as -webkit-image-set).
// lower is css in lower case, kept in step.
void RemoveFunction(std::string& css, std::string& lower, std::string_view name)
{
    for (size_t from = 0;;) {
        const size_t at = lower.find(name, from);
        if (at == std::string::npos) return;
        size_t open = at + name.size();
        while (open < css.size() && (css[open] == ' ' || css[open] == '\t')) ++open;
        if (open >= css.size() || css[open] != '(') { from = at + 1; continue; }
        int depth = 0;
        char quote = 0;
        size_t end = open;
        for (; end < css.size(); ++end) {
            const char character = css[end];
            if (quote) { if (character == quote) quote = 0; continue; }
            if (character == '"' || character == '\'') quote = character;
            else if (character == '(') ++depth;
            else if (character == ')' && --depth == 0) break;
        }
        css.replace(at, std::min(end + 1, css.size()) - at, "none");
        lower.replace(at, std::min(end + 1, lower.size()) - at, "none");
        from = at + 4;
    }
}
} // namespace

std::string PageTweakHost(std::string_view url)
{
    const std::string lower = Lower(url.substr(0, std::min<size_t>(url.size(), 8)));
    size_t start;
    if (lower.starts_with("https://")) start = 8;
    else if (lower.starts_with("http://")) start = 7;
    else return { };
    const size_t end = url.find_first_of("/?#", start);
    std::string host(url.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start));
    if (const size_t at = host.rfind('@'); at != std::string::npos) host.erase(0, at + 1);
    if (!host.empty() && host.front() == '[') return { };
    if (const size_t colon = host.find(':'); colon != std::string::npos) host.erase(colon);
    host = Lower(host);
    if (host.empty() || host.size() > 253) return { };
    for (const char character : host)
        if (!std::isalnum(static_cast<unsigned char>(character)) && character != '-' && character != '.' && character != '_') return { };
    return host;
}

std::string PageTweakPatterns(const std::string& host)
{
    return host.empty() ? std::string() : "*://" + host + "/*";
}

std::string SanitizeTweakCSS(std::string_view input)
{
    // Never much more than is kept (each step below only shortens it).
    input = input.substr(0, std::min(input.size(), 2 * kMaximumTweakCSS));
    std::string css;
    css.reserve(input.size());
    for (const char character : input)
        if (character != '\\' && character != '\0') css += character;
    std::string lower = Lower(css);
    // @import rules, to their end.
    for (size_t at; (at = lower.find("@import")) != std::string::npos;) {
        const size_t end = css.find_first_of(";\n", at);
        const size_t length = end == std::string::npos ? std::string::npos : end + 1 - at;
        css.erase(at, length);
        lower.erase(at, length);
    }
    for (const char* name : { "url", "image-set", "image", "cross-fade", "element", "src", "expression" })
        RemoveFunction(css, lower, name);
    if (css.size() > kMaximumTweakCSS) {
        const size_t cut = css.rfind('\n', kMaximumTweakCSS);
        css.resize(cut == std::string::npos ? kMaximumTweakCSS : cut);
    }
    return css;
}

std::string TweakFontFamily(std::string_view font)
{
    std::string family;
    for (const char character : font) {
        const auto byte = static_cast<unsigned char>(character);
        if (std::isalnum(byte) || character == ' ' || character == '-' || character == '_') family += character;
    }
    const size_t first = family.find_first_not_of(' ');
    if (first == std::string::npos) return { };
    family = family.substr(first, family.find_last_not_of(' ') - first + 1);
    if (family.size() > 64) family.resize(64);
    return family;
}

int TweakTextSize(int percent)
{
    return percent >= kMinimumTweakTextSize && percent <= kMaximumTweakTextSize ? percent : 100;
}

bool ValidTweakScript(std::string_view source)
{
    // Never truncate executable code. In particular, don't run a prefix of
    // what the person reviewed if the editor and the file use different units.
    return source.size() <= kMaximumTweakScript && source.find('\0') == source.npos;
}

std::string TweakProgram(const PageTweak& tweak, const std::string& host, bool privateWindow, bool restricted)
{
    if (restricted || !tweak.runScript || (privateWindow && !tweak.runInPrivate)
        || tweak.script.empty() || !ValidTweakScript(tweak.script) || host.empty()
        || PageTweakHost("https://" + host + "/") != host) return {};
    // Check again inside the document. A navigation can have committed
    // between the host lookup and dispatch to the web process. Quote the
    // entire body as data, so even a syntax error cannot escape the guard.
    const auto quote = [](const std::string& value) { return nlohmann::json(value).dump(-1, ' ', true); };
    return "(() => { if (self !== top || self.origin === 'null' || "
        "(location.protocol !== 'https:' && location.protocol !== 'http:') || location.hostname !== "
        + quote(host) + ") return ''; try { (new Function(" + quote(tweak.script)
        + "))(); return ''; } catch (e) { return String(e).replace(/[\\u0000-\\u001f]/g,' ').slice(0,240) || 'Script failed'; } })()";
}

PageTweak SanitizedTweak(PageTweak tweak)
{
    tweak.font = TweakFontFamily(tweak.font);
    tweak.textSize = TweakTextSize(tweak.textSize);
    tweak.css = SanitizeTweakCSS(tweak.css);
    if (!ValidTweakScript(tweak.script)) tweak.script.clear();
    if (tweak.script.empty()) tweak.runScript = false;
    if (!tweak.runScript) tweak.runInPrivate = false;
    return tweak;
}

std::string DarkPageRules(const std::string& root)
{
    return root + " { -apple-color-filter: apple-invert-lightness() !important; background-color: white; color: black; }\n"
        + root + " :any-link { color: #0000ee; }\n"
        + root + " :visited { color: #551a8b; }\n"
        + root + " dialog, " + root + " [popover] { background-color: white; color: black; }\n"
        // Fields and buttons without colours of the page are painted by
        // keyword too: they get their dark look.
        + root + " input, " + root + " textarea, " + root + " select, " + root + " button { color-scheme: dark; }\n"
        // The black beside a film and the shade behind a dialog stay.
        + root + " video, " + root + " ::backdrop { -apple-color-filter: none !important; }\n";
}

std::string PageTweakStyleSheet(const PageTweak& tweak)
{
    std::string sheet;
    if (tweak.dark) {
        // Colours are inverted in lightness when painted (hues stay;
        // pictures, video and canvas are not touched). A page that says
        // it is dark (<meta name="color-scheme"> naming dark only, or dark
        // too while the system is dark) is left as it is. Where the page
        // gives the root no background (a user-level rule loses to the
        // page's own), the root gets white, which the filter turns dark:
        // the window's plain background would stay white. Colours named
        // by keyword (the initial CanvasText, the user agent's link
        // colours) are painted without the filter, so the root's text and
        // the links get plain colours too, which the page's own rules
        // still override.
        sheet += "@media (prefers-color-scheme: dark) {\n"
            + DarkPageRules(":root:not(:has(meta[name=\"color-scheme\" i][content*=\"dark\" i]))") + "}\n"
            + "@media not (prefers-color-scheme: dark) {\n"
            + DarkPageRules(":root:not(:has(meta[name=\"color-scheme\" i][content*=\"dark\" i]:not([content*=\"light\" i])))") + "}\n";
    }
    if (const auto family = TweakFontFamily(tweak.font); !family.empty()) {
        // Not code, maths or icon fonts (Font Awesome, Material Symbols...).
        sheet += "body, body :not(pre, code, kbd, samp, tt, var, math, math *, i, svg, svg *, [class*=\"icon\" i], "
                 "[class*=\"fa-\"], [class^=\"fa\"], [class*=\" fa\"], [class*=\"material\" i], [class*=\"symbol\" i], "
                 "[class*=\"glyph\" i], [aria-hidden=\"true\"]) { font-family: \"" + family + "\" !important; }\n";
    }
    if (tweak.allowCopy)
        sheet += "*, *::before, *::after { -webkit-user-select: auto !important; user-select: auto !important;"
                 " -webkit-touch-callout: default !important; }\n";
    if (const auto css = SanitizeTweakCSS(tweak.css); !css.empty()) sheet += "/* custom */\n" + css + "\n";
    return sheet;
}

PageTweakScriptParts PageTweakScripts(const PageTweak& tweak)
{
    PageTweakScriptParts scripts;
    if (tweak.allowCopy) {
        // The page's listeners still hear of these events (its editors
        // keep working, as do the browser's own), but cannot cancel them:
        // preventDefault() and returnValue = false do nothing for them,
        // handler properties' "return false" is dropped, and inline
        // handlers (oncopy="return false") are taken off at load.
        scripts.page = "(() => {\n"
                  "const types = new Set(['copy', 'cut', 'paste', 'contextmenu', 'selectstart', 'dragstart']);\n"
                  "const prevent = Event.prototype.preventDefault;\n"
                  "Event.prototype.preventDefault = function() { if (!types.has(this.type)) prevent.call(this); };\n"
                  "const returnValue = Object.getOwnPropertyDescriptor(Event.prototype, 'returnValue');\n"
                  "if (returnValue) Object.defineProperty(Event.prototype, 'returnValue', { configurable: true, get: returnValue.get,\n"
                  "  set(value) { if (value !== false || !types.has(this.type)) returnValue.set.call(this, value); } });\n"
                  "for (const prototype of [HTMLElement.prototype, Document.prototype, Window.prototype])\n"
                  "  for (const type of types) {\n"
                  "    const property = Object.getOwnPropertyDescriptor(prototype, 'on' + type);\n"
                  "    if (!property || !property.set) continue;\n"
                  "    Object.defineProperty(prototype, 'on' + type, { configurable: true, get: property.get,\n"
                  "      set(handler) { property.set.call(this, typeof handler === 'function'\n"
                  "        ? function(event) { handler.call(this, event); } : handler); } });\n"
                  "  }\n"
                  "const inline = () => { for (const type of types) for (const element of document.querySelectorAll('[on' + type + ']'))\n"
                  "  element.removeAttribute('on' + type); };\n"
                  "document.addEventListener('DOMContentLoaded', inline);\n"
                  "addEventListener('load', inline);\n"
                  "})();\n";
    }
    if (tweak.hideSticky) {
        // Looks at what is at the top of the window (a few points, their
        // ancestors) a moment after loading, scrolling or resizing, rather
        // than at every element of the page.
        scripts.own = "(() => {\n"
                  "let timer = 0;\n"
                  "const unstick = () => {\n"
                  "  timer = 0;\n"
                  "  const root = document.documentElement;\n"
                  "  if (!root || !document.body) return;\n"
                  "  const seen = new Set();\n"
                  "  const width = root.clientWidth || innerWidth;\n"
                  "  for (const x of [0.05, 0.5, 0.95]) for (const y of [2, 40, 90]) {\n"
                  "    for (let element = document.elementFromPoint(width * x, y); element && element !== document.body && element !== root;\n"
                  "         element = element.parentElement) {\n"
                  "      if (seen.has(element)) break;\n"
                  "      seen.add(element);\n"
                  "      const position = getComputedStyle(element).position;\n"
                  "      if ((position === 'fixed' || position === 'sticky') && element.getBoundingClientRect().top < 120)\n"
                  "        element.style.setProperty('position', 'static', 'important');\n"
                  "    }\n"
                  "  }\n"
                  "};\n"
                  "const later = () => { if (!timer) timer = setTimeout(unstick, 250); };\n"
                  "addEventListener('scroll', later, { passive: true });\n"
                  "addEventListener('resize', later);\n"
                  "addEventListener('load', later);\n"
                  "if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', later); else later();\n"
                  "})();\n";
    }
    return scripts;
}

std::string PageTweakScript(const PageTweak& tweak)
{
    auto scripts = PageTweakScripts(tweak);
    return scripts.page + scripts.own;
}

const char* const kPageTweakEditTextScript =
    "(() => { document.designMode = document.designMode === 'on' ? 'off' : 'on'; return document.designMode; })()";

nlohmann::json PageTweakJson(const PageTweak& tweak)
{
    nlohmann::json item = nlohmann::json::object();
    if (tweak.dark) item["dark"] = true;
    if (!tweak.font.empty()) item["font"] = tweak.font;
    if (tweak.textSize != 100) item["textSize"] = tweak.textSize;
    if (tweak.hideSticky) item["hideSticky"] = true;
    if (tweak.allowCopy) item["allowCopy"] = true;
    if (!tweak.css.empty()) item["css"] = tweak.css;
    if (!tweak.script.empty() && ValidTweakScript(tweak.script)) item["script"] = tweak.script;
    return item;
}

std::optional<PageTweak> PageTweakFromJson(const nlohmann::json& item)
{
    if (!item.is_object()) return std::nullopt;
    PageTweak tweak;
    auto flag = [&](const char* key, bool& field) {
        if (auto value = item.find(key); value != item.end() && value->is_boolean()) field = value->get<bool>();
    };
    flag("dark", tweak.dark);
    flag("hideSticky", tweak.hideSticky);
    flag("allowCopy", tweak.allowCopy);
    if (auto font = item.find("font"); font != item.end() && font->is_string()) tweak.font = TweakFontFamily(font->get<std::string>());
    if (auto size = item.find("textSize"); size != item.end() && size->is_number_integer())
        tweak.textSize = TweakTextSize(static_cast<int>(std::clamp<int64_t>(size->get<int64_t>(), -1, 1000)));
    if (auto script = item.find("script"); script != item.end() && script->is_string()
        && ValidTweakScript(script->get_ref<const std::string&>())) tweak.script = script->get<std::string>();
    if (auto css = item.find("css"); css != item.end() && css->is_string()) tweak.css = SanitizeTweakCSS(css->get<std::string>());
    return tweak;
}

std::vector<HiddenElementRule> HiddenElementRules(std::string_view filters, const std::string& host)
{
    std::vector<HiddenElementRule> rules;
    if (host.empty()) return rules;
    size_t number = 0;
    for (size_t start = 0; start <= filters.size();) {
        size_t end = filters.find('\n', start);
        if (end == std::string_view::npos) end = filters.size();
        std::string line(filters.substr(start, end - start));
        start = end + 1;
        ++number;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t marker = line.find("##");
        if (marker == std::string::npos || marker == 0 || line.starts_with("!")) {
            if (end == filters.size()) break;
            continue;
        }
        const std::string selector = line.substr(marker + 2);
        bool applies = false;
        // "a.com,b.com##sel": any of the domains, without negations.
        std::string domains = Lower(line.substr(0, marker));
        for (size_t from = 0; from <= domains.size();) {
            size_t comma = domains.find(',', from);
            if (comma == std::string::npos) comma = domains.size();
            const std::string domain = domains.substr(from, comma - from);
            from = comma + 1;
            if (domain.empty() || domain.front() == '~') continue;
            if (host == domain || (host.size() > domain.size() && host.ends_with(domain) && host[host.size() - domain.size() - 1] == '.'))
                applies = true;
        }
        if (applies && !selector.empty() && selector.front() != '+' && selector.front() != '#')
            rules.push_back({ number, line, selector });
        if (end == filters.size()) break;
    }
    return rules;
}

std::string RemoveFilterLine(std::string_view filters, size_t line)
{
    std::string kept;
    size_t number = 0;
    for (size_t start = 0; start <= filters.size();) {
        size_t end = filters.find('\n', start);
        const bool last = end == std::string_view::npos;
        if (last) end = filters.size();
        if (++number != line) {
            kept.append(filters.substr(start, end - start));
            if (!last) kept += '\n';
        }
        if (last) break;
        start = end + 1;
    }
    return kept;
}

std::string HiddenElementCountScript(const std::vector<std::string>& selectors)
{
    std::string list = "[";
    for (size_t i = 0; i < selectors.size(); ++i) list += (i ? ", " : "") + Quoted(selectors[i]);
    return list + "].map(selector => { try { return document.querySelectorAll(selector).length; } catch (e) { return -1; } })"
                  ".join(',')";
}

} // namespace summit
