#include "InternalPages.h"
#include "SpaceLock.h"
#include "TimeCompat.h"
#include "BookmarkQueries.h"
#include "Address.h"
#include "Favicon.h"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <ctime>
#include <map>
#include <random>

namespace summit {
static std::tm LocalTime(int64_t seconds)
{
    std::time_t time = static_cast<std::time_t>(seconds);
    std::tm result { };
    localtime_r(&time, &result);
    return result;
}
static int DayKey(const std::tm& time) { return (time.tm_year + 1900) * 1000 + time.tm_yday; }

static std::string DateLabel(const std::tm& time)
{
    static const char* days[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
    static const char* months[] = { "January", "February", "March", "April", "May", "June", "July",
        "August", "September", "October", "November", "December" };
    return std::string(days[time.tm_wday % 7]) + ", " + std::to_string(time.tm_mday) + " "
        + months[time.tm_mon % 12] + " " + std::to_string(time.tm_year + 1900);
}

std::vector<HistoryDay> GroupHistoryByDay(const std::vector<PageRecord>& history, int64_t now)
{
    const std::tm today = LocalTime(now);
    // Step back a calendar day at noon, so daylight saving changes cannot skip one.
    std::tm previous = today;
    previous.tm_mday -= 1;
    previous.tm_hour = 12;
    previous.tm_min = previous.tm_sec = 0;
    previous.tm_isdst = -1;
    const std::tm yesterday = LocalTime(static_cast<int64_t>(std::mktime(&previous)));
    std::vector<HistoryVisit> visits;
    for (const auto& page : history) {
        visits.push_back({&page, page.visited});
        for (int64_t time : page.earlier) visits.push_back({&page, time});
    }
    // Untimed visits (0) last, in history's order.
    std::stable_sort(visits.begin(), visits.end(), [](const HistoryVisit& a, const HistoryVisit& b) { return a.time > b.time; });
    std::vector<HistoryDay> days;
    std::map<int, size_t> byKey;
    for (const auto& visit : visits) {
        int key = -1;
        std::string label = "Earlier";
        if (visit.time > 0) {
            const std::tm visited = LocalTime(visit.time);
            key = DayKey(visited);
            label = key == DayKey(today) ? "Today" : key == DayKey(yesterday) ? "Yesterday" : DateLabel(visited);
        }
        auto [found, inserted] = byKey.try_emplace(key, days.size());
        if (inserted) days.push_back({label, { }});
        days[found->second].visits.push_back(visit);
    }
    return days;
}

static const char* kStyle = R"(<style>
*{box-sizing:border-box}[hidden]{display:none!important}
body{margin:0;color:#243f36;font:14px/1.45 system-ui,sans-serif;background:#f9fbf8}
main{max-width:880px;margin:auto;padding:36px 40px 48px}
header{display:flex;align-items:center;gap:16px;margin-bottom:22px}
h1{font-size:30px;letter-spacing:-.5px;margin:0;flex:1}
input{font:inherit;width:280px;padding:7px 11px;border:1px solid #d5e0d6;border-radius:8px;background:white;color:inherit}
input:focus{outline:2px solid #9cc3ac;border-color:#9cc3ac}
section{margin-bottom:22px}
h2{font-size:12px;letter-spacing:1.5px;text-transform:uppercase;color:#71877b;margin:0 0 6px;padding:0 10px}
.list{background:white;border:1px solid #e2e9e1;border-radius:10px;overflow:hidden}
.row{display:flex;align-items:center;gap:12px;padding:8px 12px;color:inherit;text-decoration:none;border-top:1px solid #eef2ed}
.row:first-child{border-top:0}a.row:hover{background:#eef5ed}
.icon{flex:none;width:16px;height:16px;background:center/16px 16px no-repeat}
.letter{border-radius:4px;background:#dfeade;color:#456c51;font-size:10px;font-weight:700;display:grid;place-items:center}
.text{flex:1;min-width:0;display:flex;gap:10px;align-items:baseline}
.title{white-space:nowrap;overflow:hidden;text-overflow:ellipsis;max-width:60%}
.url{flex:1;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;color:#7b897f;font-size:12px}
.time{flex:none;color:#7b897f;font-size:12px;font-variant-numeric:tabular-nums}
.empty{color:#63766b;padding:28px 12px;text-align:center}
</style>
)";

static const char* kFilterScript = R"(<script>
const filter = document.getElementById('filter');
filter.addEventListener('input', () => {
  const query = filter.value.trim().toLowerCase();
  let any = false;
  for (const section of document.querySelectorAll('section')) {
    let shown = 0;
    for (const row of section.querySelectorAll('.row')) {
      const match = !query || (row.textContent + ' ' + (row.href || '')).toLowerCase().includes(query);
      row.hidden = !match;
      if (match) ++shown;
    }
    section.hidden = !shown;
    any = any || shown > 0;
  }
  const none = document.getElementById('none');
  if (none) none.hidden = any;
});
</script>
)";

namespace {
class PageWriter {
public:
    PageWriter(const IconSource& icons) : fIcons(icons) { }

    // from: the container whose own history it is in, or null.
    void Row(const PageRecord& page, const std::string& trailing, const HistorySource* from = nullptr)
    {
        const bool link = page.url.rfind("https://", 0) == 0 || page.url.rfind("http://", 0) == 0
            || page.url.rfind("file://", 0) == 0;
        fBody += link ? "<a class=\"row\" href=\"" + EscapeHTML(page.url) + "\">" : std::string("<div class=\"row\">");
        fBody += Icon(page.url);
        auto shown = page.url;
        if (auto scheme = shown.find("://"); scheme != std::string::npos) shown.erase(0, scheme + 3);
        fBody += "<span class=\"text\"><span class=\"title\">" + EscapeHTML(page.title.empty() ? page.url : page.title)
            + "</span><span class=\"url\">" + EscapeHTML(shown) + "</span></span>";
        if (from) {
            const auto& color = from->color;
            const bool hex = color.size() == 7 && color[0] == '#' && color.find_first_not_of("0123456789abcdefABCDEF", 1) == color.npos;
            fBody += "<span class=\"from\"><span class=\"dot\" style=\"background:" + (hex ? color : "currentColor") + "\"></span><span class=\"name\">"
                + EscapeHTML(from->name) + "</span></span>";
        }
        if (!trailing.empty()) fBody += "<span class=\"time\">" + EscapeHTML(trailing) + "</span>";
        fBody += link ? "</a>\n" : "</div>\n";
    }
    void Raw(const std::string& html) { fBody += html; }
    const std::string& Body() const { return fBody; }
    const std::string& IconStyles() const { return fIconStyles; }

    std::string Icon(const std::string& url)
    {
        std::string image = fIcons ? fIcons(url) : std::string();
        // Only data: images are emitted, so a page cannot be made to load anything.
        // Data URLs are often several KiB. Scan for each of these few
        // delimiters with memchr instead of searching the set per byte.
        constexpr std::string_view delimiters = "\"'()\\<>";
        if (image.rfind("data:image/", 0) == 0 && std::none_of(delimiters.begin(), delimiters.end(),
            [&](char c) { return image.find(c) != std::string::npos; })) {
            auto [found, inserted] = fIconClasses.try_emplace(std::move(image), fIconClasses.size());
            if (inserted) {
                fIconStyles += ".i" + std::to_string(found->second) + "{background-image:url(";
                fIconStyles += found->first;
                fIconStyles += ")}\n";
            }
            return "<span class=\"icon i" + std::to_string(found->second) + "\"></span>";
        }
        auto host = FaviconHost(url);
        if (host.rfind("www.", 0) == 0) host.erase(0, 4);
        char letter = '*';
        for (char c : host) if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) { letter = c; break; }
        if (letter >= 'a' && letter <= 'z') letter = char(letter - 'a' + 'A');
        return std::string("<span class=\"icon letter\">") + letter + "</span>";
    }

private:
    const IconSource& fIcons;
    std::map<std::string, size_t> fIconClasses;
    std::string fIconStyles;
    std::string fBody;
};
}

std::string WithPagePolicy(std::string page, std::initializer_list<const char*> scripts)
{
    static constexpr char digits[] = "0123456789abcdef";
    std::random_device random;
    std::string nonce;
    for (int i = 0; i < 24; ++i) nonce += digits[random() % 16];
    for (const char* script : scripts) {
        const std::string_view text(script);
        const size_t at = page.find(text);
        if (!text.starts_with("<script>") || at == std::string::npos) continue;
        page.replace(at, 8, "<script nonce=\"" + nonce + "\">");
    }
    const std::string policy = "<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; script-src 'nonce-" + nonce
        + "'; style-src 'unsafe-inline'; img-src data:; form-action http: https:; base-uri 'none'; object-src 'none'\">\n";
    constexpr std::string_view charset = "<meta charset=\"utf-8\">";
    if (const size_t at = page.find(charset); at != std::string::npos) page.insert(at + charset.size(), "\n" + policy);
    else page.insert(0, policy);
    return page;
}

std::optional<HistoryPageQuery> ParseHistoryPageQuery(std::string_view message)
{
    const auto end = message.find('\n');
    if (!end || end == std::string_view::npos || message.size() - end - 1 > 65536) return std::nullopt;
    HistoryPageQuery query;
    // "START" or "START CONTAINER", and the filter on the next line.
    const auto last = message.data() + end;
    auto result = std::from_chars(message.data(), last, query.start);
    if (result.ec == std::errc() && result.ptr != last && *result.ptr == ' ')
        result = std::from_chars(result.ptr + 1, last, query.container.emplace());
    if (result.ec != std::errc() || result.ptr != last || query.start % kHistoryPageSize)
        return std::nullopt;
    query.filter = message.substr(end + 1);
    return query;
}

static std::string VisitTime(int64_t seconds)
{
    if (seconds <= 0) return {};
    const auto visited = LocalTime(seconds);
    char text[8];
    std::snprintf(text, sizeof text, "%02d:%02d", visited.tm_hour, visited.tm_min);
    return text;
}

HistoryPage SelectHistoryPage(const std::vector<PageRecord>& history, const HistoryPageQuery& query, HistoryLowercase lowercase)
{
    return SelectHistoryOf(std::vector<HistorySource> { { 0, {}, {}, &history } }, query, lowercase);
}

HistoryPage SelectHistoryOf(const std::vector<HistorySource>& sources, const HistoryPageQuery& query, HistoryLowercase lowercase)
{
    const auto lower = [lowercase](std::string& text) {
        if (lowercase) {
            text = lowercase(text);
            return;
        }
        for (char& c : text)
            if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    };
    std::string filter = query.filter;
    lower(filter);
    std::string text;
    const auto matches = [&](const PageRecord& page) {
        if (filter.empty()) return true;
        text = page.title;
        text += ' ';
        text += page.url;
        lower(text);
        return text.find(filter) != std::string::npos;
    };
    // Test each title and address once, including for pages visited on many
    // days. Only a potential clock match needs local time before pagination.
    const bool clock = !filter.empty() && filter.size() <= 5 && filter.find_first_not_of("0123456789:") == std::string::npos;
    // Nearby URLs often share a visit minute. Keep a bounded cache,
    // with a size coprime to the 1,440 minutes between daily visits.
    struct Minute {
        int64_t value = -1;
        bool matches = false;
    };
    constexpr size_t cacheSize = 257;
    std::vector<Minute> minutes(clock ? cacheSize : 0);
    HistoryPage result;
    // One that is gone meanwhile: all.
    std::vector<const HistorySource*> chosen;
    for (const auto& source : sources) if (query.container == source.container) chosen.push_back(&source);
    if (chosen.empty()) for (const auto& source : sources) chosen.push_back(&source);
    else result.container = query.container;
    if (sources.size() > 1) for (const auto& source : sources) result.sources.push_back({ source.container, source.name, source.color });
    struct Visit {
        const PageRecord* page;
        int64_t time;
        const HistorySource* source;
    };
    // Break ties in profile order, including untimed visits.
    const auto newer = [](const Visit& a, const Visit& b) {
        return a.time != b.time ? a.time > b.time : a.source != b.source ? a.source < b.source : a.page < b.page;
    };
    // Keep the newest visits through the requested page. Partition in
    // batches so a late match can displace an older visit without a heap
    // update for every row. Never size an allocation from the offset alone.
    std::vector<Visit> visits;
    // Clamp before rounding up so even SIZE_MAX cannot wrap the limit.
    const size_t pageIndex = std::min(query.start, visits.max_size()) / kHistoryPageSize;
    const size_t keep = (pageIndex + 1) * kHistoryPageSize;
    size_t capacity = 0;
    for (const auto* source : chosen) {
        capacity += source->history->size();
        if (capacity < 2 * keep && filter.empty()) {
            for (const auto& page : *source->history) {
                capacity += page.earlier.size();
                if (capacity >= 2 * keep) break;
            }
        }
        if (capacity >= 2 * keep) break;
    }
    visits.reserve(std::min(capacity, 2 * keep));
    int64_t cutoff = INT64_MIN;
    for (const auto* source : chosen) for (const auto& page : *source->history) {
        const bool match = matches(page);
        if (!match && !clock) continue;
        const auto add = [&](int64_t time) {
            if (!match) {
                if (time <= 0) return;
                const auto minute = time / 60;
                auto& entry = minutes[minute % cacheSize];
                if (entry.value != minute) entry = { minute, VisitTime(time).find(filter) != std::string::npos };
                if (!entry.matches) return;
            }
            ++result.total;
            if (time < cutoff) return;
            visits.push_back({ &page, time, source });
            if (visits.size() == 2 * keep) {
                std::nth_element(visits.begin(), visits.begin() + keep - 1, visits.end(), newer);
                visits.resize(keep);
                cutoff = visits.back().time;
            }
        };
        add(page.visited);
        // All these visits match the text. Count them together if none
        // can enter the requested page. Equal times lose to earlier rows.
        if (match && cutoff != INT64_MIN
            && std::none_of(page.earlier.begin(), page.earlier.end(), [&](int64_t time) { return time > cutoff; }))
            result.total += page.earlier.size();
        else
            for (auto time : page.earlier) add(time);
    }

    if (!result.total) return result;
    // Clamp if the user cleared some visits since asking for this page.
    result.start = std::min(query.start, result.total - 1) / kHistoryPageSize * kHistoryPageSize;
    const size_t count = std::min(kHistoryPageSize, result.total - result.start);
    auto first = visits.begin() + result.start;
    if (first != visits.begin()) std::nth_element(visits.begin(), first, visits.end(), newer);
    std::partial_sort(first, first + count, visits.end(), newer);
    result.rows.reserve(count);
    for (auto it = first; it != first + count; ++it) {
        result.rows.push_back({it->page->url, it->page->title, it->time});
        if (sources.size() > 1) result.containers.push_back(it->source->container);
    }
    return result;
}

std::string RenderHistoryResults(const HistoryPage& page, int64_t now, const IconSource& icons)
{
    PageWriter writer(icons);
    for (const auto& day : GroupHistoryByDay(page.rows, now)) {
        writer.Raw("<section><h2>" + EscapeHTML(day.label) + "</h2><div class=\"list\">\n");
        for (const auto& visit : day.visits) {
            const HistorySource* from = nullptr;
            if (const size_t row = visit.page - page.rows.data(); row < page.containers.size() && page.containers[row])
                for (const auto& source : page.sources) if (source.container == page.containers[row]) from = &source;
            writer.Row(*visit.page, VisitTime(visit.time), from);
        }
        writer.Raw("</div></section>\n");
    }
    std::string html = "<div id=\"results\" data-start=\"" + std::to_string(page.start)
        + "\" data-total=\"" + std::to_string(page.total) + "\">\n";
    if (!writer.IconStyles().empty()) {
        html.reserve(html.size() + writer.IconStyles().size() + writer.Body().size() + 1024);
        html += "<style>\n";
        html += writer.IconStyles();
        html += "</style>\n";
    }
    const auto end = page.start + page.rows.size();
    std::string controls;
    if (page.total > kHistoryPageSize) {
        controls = "<nav aria-label=\"History pages\"><button type=\"button\" ";
        controls += page.start ? "data-start=\"" + std::to_string(page.start - kHistoryPageSize) + "\"" : "disabled";
        controls += ">Newer</button><span>" + std::to_string(page.start + 1) + "–" + std::to_string(end)
            + " of " + std::to_string(page.total) + "</span><button type=\"button\" ";
        controls += end < page.total ? "data-start=\"" + std::to_string(end) + "\"" : "disabled";
        controls += ">Older</button></nav>\n";
    }
    html += controls;
    if (!page.total) html += "<p class=\"empty\" id=\"none\">Nothing matches your search.</p>\n";
    html += writer.Body();
    html += controls;
    html += "</div>\n";
    return html;
}

std::string RenderHistoryDocument(const HistoryPage& page, int64_t now, const IconSource& icons)
{
    std::string html = "<!doctype html>\n<html lang=\"en\">\n<meta charset=\"utf-8\">\n<title>History</title>\n";
    html += kStyle;
    html += R"(<style>
header{flex-wrap:wrap;margin-bottom:16px}input{max-width:100%}
#count{position:absolute;clip-path:inset(100%);width:1px;height:1px;overflow:hidden}
nav{display:flex;align-items:center;justify-content:space-between;gap:8px;margin:12px 0 18px}
nav span{color:#526d60;font-variant-numeric:tabular-nums}
button{font:inherit;color:inherit;background:white;border:1px solid #d5e0d6;border-radius:8px;padding:6px 14px}
button:enabled:hover,button:focus-visible{background:#eef5ed;border-color:#7ba48e}
button:disabled{opacity:.5}
select{font:inherit;color:inherit;background:white;border:1px solid #d5e0d6;border-radius:8px;padding:7px 9px;max-width:100%}
select:focus{outline:2px solid #9cc3ac;border-color:#9cc3ac}
.from{flex:none;display:flex;align-items:center;gap:6px;max-width:130px;color:#526d60;font-size:12px}
.dot{flex:none;width:9px;height:9px;border-radius:50%}.name{white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
@media(max-width:560px){main{padding:22px 14px}button{padding:6px 9px}nav span{font-size:12px}}
</style>
<main><header><h1>History</h1>)";
    if (page.total) {
        if (!page.sources.empty()) {
            html += "<select id=\"source\" aria-label=\"Show the history of\" autocomplete=\"off\"><option value=\"\">All</option>";
            for (const auto& source : page.sources)
                html += "<option value=\"" + std::to_string(source.container) + "\">"
                    + (source.container ? EscapeHTML(source.name) : std::string("Shared history")) + "</option>";
            html += "</select>";
        }
        html += R"(<input id="filter" type="search" aria-label="Search History" placeholder="Search History" autocomplete="off" autofocus></header>
<span id="count" role="status"></span><div id="history" aria-busy="false">)";
        html += RenderHistoryResults(page, now, icons);
        html += "</div>\n";
    } else html += "</header><p class=\"empty\">Pages you visit will be listed here.</p>\n";
    html += "</main></html>\n";
    return WithPagePolicy(std::move(html));
}

std::string RenderHistoryPage(const std::vector<PageRecord>& history, int64_t now, const IconSource& icons)
{
    return RenderHistoryDocument(SelectHistoryPage(history), now, icons);
}

// Only the isolated browser world has this handler. The reply is the same
// escaped HTML fragment that formed the first page. No history data or
// search text travels in a URL.
const char kHistoryPageScript[] = R"JS((() => {
  if (window !== window.top || (location.href !== 'summit:history'
      && location.href !== 'summit-page:///history.html')) return;
  const filter = document.getElementById('filter');
  const list = document.getElementById('history');
  if (!filter || !list) return;
  const handler = window.webkit.messageHandlers.summitHistory;
  // Only with containers that have a history of their own.
  const source = document.getElementById('source');
  const results = () => document.getElementById('results');
  let sequence = 0, scheduled;
  function show(start, focus, text = filter.value) {
    const id = ++sequence;
    list.setAttribute('aria-busy', 'true');
    cancelAnimationFrame(scheduled);
    scheduled = requestAnimationFrame(async () => {
      try {
        const from = source ? source.value : '';
        const html = await handler.postMessage(start + (from && ' ' + from) + '\n' + text.trim());
        if (id !== sequence) return;
        if (!html) throw new Error();
        // WebKit may restore form controls after pageshow on Back/Forward.
        // Keep the field in sync with the most recent completed query.
        if (filter.value !== text) filter.value = text;
        list.innerHTML = html;
        const page = results();
        const total = Number(page.dataset.total);
        document.getElementById('count').textContent = total === 1 ? '1 visit' : total + ' visits';
        if (focus) {
          window.scrollTo(0, 0);
          (page.querySelector('a.row') || filter).focus({preventScroll:true});
        }
        // A burst of edits can hit the engine's History API rate limit.
        // Keep the search usable even if the state cannot be saved.
        try { history.replaceState({start:Number(page.dataset.start), filter:text, source:from}, ''); } catch {}
      } catch {
        if (id === sequence) list.textContent = 'Could not load History. Reload the page to try again.';
      } finally {
        if (id === sequence) list.setAttribute('aria-busy', 'false');
      }
    });
  }
  filter.addEventListener('input', () => show(0, false));
  if (source) source.addEventListener('change', () => show(0, false));
  filter.addEventListener('keydown', e => {
    if (e.key === 'Enter' && !e.isComposing) {
      e.preventDefault();
      if (list.getAttribute('aria-busy') !== 'true') list.querySelector('a.row')?.focus();
    }
  });
  list.addEventListener('click', e => {
    const button = e.target.closest('button[data-start]');
    if (button && list.getAttribute('aria-busy') !== 'true') show(Number(button.dataset.start), true);
  });
  window.addEventListener('pageshow', e => {
    const saved = history.state;
    const text = typeof saved?.filter === 'string' ? saved.filter : filter.value;
    if (source && typeof saved?.source === 'string'
        && Array.from(source.options).some(option => option.value === saved.source)) source.value = saved.source;
    if (e.persisted || text || saved?.start || source?.value) show(saved?.start || 0, false, text);
  });
})();)JS";

namespace {
const char* kBookmarksStyle = R"(<style>
nav.actions{display:flex;gap:8px;align-items:center;margin:-8px 0 20px}
.button{font:inherit;font-size:13px;color:inherit;text-decoration:none;padding:5px 12px;border:1px solid #d5e0d6;border-radius:7px;background:white;cursor:pointer}
.button:hover{background:#eef5ed}.hint{color:#7b897f;font-size:12px;margin-left:auto}
.item{position:relative}.item>.list{margin-left:28px;border:0;border-radius:0;background:none;overflow:visible}
.item+.item>.row,.item+.item>form,.item>.list>.item:first-child>.row{border-top:1px solid #eef2ed}
.list .placeholder{padding:10px 12px;color:#9aa69f;font-size:13px}
.row{gap:10px;padding:0 8px 0 12px;-webkit-user-select:none;user-select:none}
.row:hover{background:#eef5ed}
.link,.toggle{flex:1;min-width:0;display:flex;align-items:center;gap:12px;padding:8px 0;color:inherit;text-decoration:none;
font:inherit;background:none;border:0;text-align:left;cursor:default;-webkit-user-drag:none}
a.link,.toggle{cursor:pointer}
.chevron{flex:none;width:10px;height:10px;position:relative}
.chevron:before{content:"";position:absolute;left:1px;top:1px;width:5px;height:5px;border:solid #71877b;border-width:0 1.6px 1.6px 0;transform:rotate(-45deg)}
.toggle[aria-expanded=true] .chevron:before{transform:rotate(45deg);top:0}
.foldericon{border-radius:2px;background:#9cc3ac;position:relative;height:12px;margin-top:2px}
.foldericon:before{content:"";position:absolute;left:0;top:-3px;width:7px;height:4px;border-radius:2px 2px 0 0;background:#9cc3ac}
.tools{flex:none;display:flex;gap:2px;opacity:.55}.row:hover .tools{opacity:1}
.tool{font:inherit;font-size:12px;color:#456c51;text-decoration:none;padding:3px 7px;border-radius:5px;border:0;background:none;cursor:pointer}
.tool:hover{background:#dfeade}
.separator .row{min-height:32px}.separator-line{flex:1;display:flex;align-items:center;gap:10px;color:#7b897f;font-size:12px}
.separator-line:before,.separator-line:after{content:"";flex:1;border-top:1px solid #9aa69f}
.metadata{display:block;font-size:12px;color:#63776a;white-space:pre-wrap;max-height:4.5em;overflow:hidden}
form.editor{display:flex;flex-wrap:wrap;gap:8px 14px;align-items:center;padding:10px 12px;background:#f3f8f2}
form.editor label{display:flex;gap:6px;align-items:center;font-size:13px;color:#4c6357}
form.editor input{width:220px;padding:5px 8px}form.editor input.address{width:300px}
form.editor textarea{font:inherit;width:300px;min-height:64px;padding:5px 8px;resize:vertical}
form.editor select{font:inherit;font-size:13px;padding:4px 6px;border:1px solid #d5e0d6;border-radius:6px;background:white;color:inherit;max-width:260px}
form.editor .buttons{display:flex;gap:6px;margin-left:auto}
.moving,.moving *{cursor:grabbing!important}.dragging>.row{opacity:.45}
.drop-into{background:#dbeedf!important;outline:2px solid #9cc3ac;outline-offset:-2px}
.marker{position:absolute;height:2px;background:#2c7d68;border-radius:1px;pointer-events:none;z-index:2}
</style>
)";

const char* kBookmarksScript = R"(<script>
(() => {
const main = document.querySelector('main');
const token = main.dataset.token;
const filter = document.getElementById('filter');
const none = document.getElementById('none');
const folderOptions = document.getElementById('folder-options');
const store = (() => { try { return window.sessionStorage; } catch (e) { return null; } })();
const read = (key, fallback) => { try { const value = store && store.getItem(key); return value === null ? fallback : value; } catch (e) { return fallback; } };
const write = (key, value) => { try { if (store) store.setItem(key, value); } catch (e) { } };
let open;
try { open = new Set(JSON.parse(read('summit-open-folders', '[]'))); } catch (e) { open = new Set(); }
const ownList = item => item.querySelector(':scope > .list');
const ownRow = item => item.querySelector(':scope > .row');
const items = list => [...list.children].filter(child => child.classList.contains('item'));
function showFolder(item, shown) {
  ownList(item).hidden = !shown;
  ownRow(item).querySelector('.toggle').setAttribute('aria-expanded', shown ? 'true' : 'false');
}
function setOpen(item, shown) {
  showFolder(item, shown);
  if (shown) open.add(item.dataset.id); else open.delete(item.dataset.id);
  write('summit-open-folders', JSON.stringify([...open]));
}
for (const item of document.querySelectorAll('.item.folder')) showFolder(item, open.has(item.dataset.id));

function visit(item, query) {
  const row = ownRow(item);
  const own = !query || [row.dataset.title, row.dataset.url, row.dataset.tags, row.dataset.description, row.dataset.keywords]
    .filter(Boolean).join(' ').toLowerCase().includes(query);
  if (!item.classList.contains('folder')) { item.hidden = !own; return own; }
  let inside = false;
  for (const child of items(ownList(item))) inside = visit(child, query) || inside;
  // A folder whose name matches shows everything in it.
  if (query && own) for (const child of item.querySelectorAll('.item')) child.hidden = false;
  item.hidden = !(own || inside);
  showFolder(item, query ? own || inside : open.has(item.dataset.id));
  return own || inside;
}
function applyFilter() {
  if (!filter) return;
  const query = filter.value.trim().toLowerCase();
  write('summit-bookmarks-filter', filter.value);
  let any = false;
  for (const section of document.querySelectorAll('section.root')) {
    let shown = false;
    for (const item of items(section.querySelector(':scope > .list'))) shown = visit(item, query) || shown;
    section.hidden = !!query && !shown;
    any = any || shown;
  }
  if (none) none.hidden = !query || any;
}
if (filter) {
  filter.value = read('summit-bookmarks-filter', '');
  filter.addEventListener('input', applyFilter);
  if (filter.value) applyFilter();
}

// Changes go to the browser as summit-bookmarks: links; it changes the
// bookmarks and this page is written again.
const go = (action, fields) => {
  let url = 'summit-bookmarks:' + action + '?token=' + token;
  for (const [name, value] of Object.entries(fields)) url += '&' + name + '=' + encodeURIComponent(value);
  location.href = url;
};
function field(label, name, value, wide, multiline) {
  const wrapper = document.createElement('label');
  wrapper.textContent = label + ' ';
  const input = document.createElement(multiline ? 'textarea' : 'input');
  input.dataset.field = name;
  input.value = value;
  input.spellcheck = false;
  if (wide) input.className = 'address';
  wrapper.appendChild(input);
  return wrapper;
}
// The folders it can go in: not itself, nor a folder inside it.
function folderChooser(item, selected) {
  const wrapper = document.createElement('label');
  wrapper.textContent = 'Folder ';
  const select = document.createElement('select');
  select.dataset.field = 'folder';
  for (const option of folderOptions.content.querySelectorAll('option')) {
    if (item && item.classList.contains('folder')
      && (option.value === item.dataset.id || item.querySelector('.item.folder[data-id="' + option.value + '"]'))) continue;
    select.appendChild(option.cloneNode(true));
  }
  select.value = selected;
  wrapper.appendChild(select);
  return wrapper;
}
function editor(fields, submitLabel, onSubmit, onCancel) {
  const form = document.createElement('form');
  form.className = 'editor';
  for (const element of fields) form.appendChild(element);
  const buttons = document.createElement('span');
  buttons.className = 'buttons';
  const cancel = document.createElement('button');
  cancel.type = 'button';
  cancel.className = 'button';
  cancel.textContent = 'Cancel';
  cancel.addEventListener('click', () => { form.remove(); onCancel(); });
  const submit = document.createElement('button');
  submit.type = 'submit';
  submit.className = 'button';
  submit.textContent = submitLabel;
  buttons.append(cancel, submit);
  form.appendChild(buttons);
  form.addEventListener('submit', event => {
    event.preventDefault();
    const values = {};
    for (const input of form.querySelectorAll('[data-field]')) values[input.dataset.field] = input.value;
    onSubmit(values);
  });
  form.addEventListener('keydown', event => { if (event.key === 'Escape') { form.remove(); onCancel(); } });
  return form;
}
function edit(item) {
  if (item.querySelector(':scope > form')) return;
  const row = ownRow(item);
  const folder = item.classList.contains('folder');
  const fields = [field('Name', 'title', row.dataset.title)];
  if (!folder) fields.push(field('Address', 'url', row.dataset.url, true));
  fields.push(folderChooser(item, item.parentElement.dataset.folder));
  fields.push(field('Tags', 'tags', row.dataset.tags || ''));
  if (!folder) fields.push(field('Keywords', 'keywords', row.dataset.keywords || ''));
  fields.push(field('Description', 'description', row.dataset.description || '', false, true));
  const form = editor(fields, 'Save', values => go('save', Object.assign({ id: item.dataset.id }, values)),
    () => { row.hidden = false; });
  row.hidden = true;
  item.insertBefore(form, row.nextSibling);
  const name = form.querySelector('input');
  name.focus();
  name.select();
}
const newFolder = document.getElementById('new-folder');
if (newFolder) newFolder.addEventListener('click', () => {
  if (document.getElementById('new-folder-form')) return;
  const form = editor([field('Name', 'title', 'New Folder'), folderChooser(null, newFolder.dataset.folder)], 'Create',
    values => go('new-folder', values), () => { });
  form.id = 'new-folder-form';
  newFolder.parentElement.insertAdjacentElement('afterend', form);
  const name = form.querySelector('input');
  name.focus();
  name.select();
});

// Moving: press on a row and drag it before or after another, or onto a folder.
const marker = document.createElement('div');
marker.className = 'marker';
marker.hidden = true;
document.body.appendChild(marker);
let drag = null, swallowClick = false, highlighted = null;
function highlight(row) {
  if (highlighted === row) return;
  if (highlighted) highlighted.classList.remove('drop-into');
  highlighted = row;
  if (row) row.classList.add('drop-into');
}
function target(x, y) {
  const element = document.elementFromPoint(x, y);
  if (!element) return null;
  const row = element.closest('.row');
  if (row) {
    const item = row.parentElement;
    if (item === drag.item || drag.item.contains(item)) return null;
    const rect = row.getBoundingClientRect();
    if (item.classList.contains('folder') && y > rect.top + rect.height / 4 && y < rect.bottom - rect.height / 4)
      return { folder: item.dataset.id, index: -1, into: row };
    const list = item.parentElement;
    const after = y > rect.top + rect.height / 2;
    return { folder: list.dataset.folder, index: items(list).indexOf(item) + (after ? 1 : 0),
      line: after ? rect.bottom : rect.top, left: rect.left, width: rect.width };
  }
  const section = element.closest('section.root');
  if (!section) return null;
  const list = section.querySelector(':scope > .list');
  const rect = list.getBoundingClientRect();
  return { folder: section.dataset.folder, index: -1, line: rect.bottom, left: rect.left, width: rect.width };
}
document.addEventListener('mousedown', event => {
  if (event.button !== 0 || event.target.closest('.tools, form')) return;
  const row = event.target.closest('.row');
  if (!row) return;
  drag = { item: row.parentElement, x: event.clientX, y: event.clientY, active: false, to: null };
  // No text selection, and no link drag (which this port cannot carry out).
  event.preventDefault();
});
document.addEventListener('mousemove', event => {
  if (!drag) return;
  if (!drag.active) {
    if (Math.abs(event.clientX - drag.x) + Math.abs(event.clientY - drag.y) < 5) return;
    drag.active = true;
    drag.item.classList.add('dragging');
    document.body.classList.add('moving');
  }
  drag.to = target(event.clientX, event.clientY);
  highlight(drag.to && drag.to.into ? drag.to.into : null);
  if (drag.to && !drag.to.into) {
    marker.style.top = (drag.to.line + window.scrollY - 1) + 'px';
    marker.style.left = (drag.to.left + window.scrollX) + 'px';
    marker.style.width = drag.to.width + 'px';
    marker.hidden = false;
  } else marker.hidden = true;
});
document.addEventListener('mouseup', () => {
  if (!drag) return;
  const { item, active, to } = drag;
  drag = null;
  marker.hidden = true;
  highlight(null);
  item.classList.remove('dragging');
  document.body.classList.remove('moving');
  if (!active) return;
  swallowClick = true;
  setTimeout(() => { swallowClick = false; }, 0);
  if (to) go('move', to.index >= 0 ? { id: item.dataset.id, folder: to.folder, index: to.index } : { id: item.dataset.id, folder: to.folder });
});
document.addEventListener('click', event => {
  if (swallowClick) { event.preventDefault(); event.stopPropagation(); swallowClick = false; return; }
  const tool = event.target.closest('.tool[data-action]');
  if (tool) {
    event.preventDefault();
    const item = tool.closest('.item');
    if (tool.dataset.action === 'edit') edit(item);
    else go('delete', { id: item.dataset.id });
    return;
  }
  const toggle = event.target.closest('.toggle');
  if (toggle) {
    const item = toggle.closest('.item');
    setOpen(item, ownList(item).hidden);
  }
}, true);
})();
</script>
)";

const char* kBookmarkTools = "<span class=\"tools\"><button class=\"tool\" type=\"button\" data-action=\"edit\">Edit</button>"
    "<button class=\"tool\" type=\"button\" data-action=\"delete\">Delete</button></span>";

std::string MetadataAttributes(const BookmarkNode& node)
{
    return " data-tags=\"" + EscapeHTML(BookmarkTagsText(node.metadata.tags)) + "\" data-description=\""
        + EscapeHTML(node.metadata.description) + "\" data-keywords=\"" + EscapeHTML(BookmarkKeywordsText(node.metadata.keywords)) + "\"";
}

std::string MetadataSummary(const BookmarkNode& node)
{
    if (node.metadata.Empty()) return {};
    std::string text = BookmarkTagsText(node.metadata.tags);
    if (!node.metadata.description.empty()) text += (text.empty() ? "" : "\n") + node.metadata.description;
    if (!node.metadata.keywords.empty()) text += (text.empty() ? "" : "\n") + std::string("Keywords: ") + BookmarkKeywordsText(node.metadata.keywords);
    return "<span class=\"metadata\">" + EscapeHTML(text) + "</span>";
}

void BookmarkItems(PageWriter& writer, const std::vector<BookmarkNode>& nodes, const std::string& token)
{
    for (const auto& node : nodes) {
        const std::string id = std::to_string(node.id);
        if (node.separator) {
            const auto label = EscapeHTML(node.title.empty() ? "Separator" : node.title);
            writer.Raw("<div class=\"item separator\" data-id=\"" + id + "\"><div class=\"row\" data-title=\"" + label
                + "\"><span class=\"separator-line\" role=\"separator\" aria-label=\"" + label + "\">" + label
                + "</span><span class=\"tools\"><button class=\"tool\" type=\"button\" data-action=\"delete\">Delete</button>"
                "</span></div></div>\n");
            continue;
        }
        if (node.folder) {
            const size_t count = CountBookmarks(node);
            writer.Raw("<div class=\"item folder\" data-id=\"" + id + "\"><div class=\"row\" data-title=\"" + EscapeHTML(node.title)
                + "\"" + MetadataAttributes(node) + "><button class=\"toggle\" type=\"button\" aria-expanded=\"false\"><span class=\"chevron\"></span>"
                "<span class=\"icon foldericon\"></span><span class=\"text\"><span class=\"title\">" + EscapeHTML(node.title)
                + "</span><span class=\"url\">" + std::to_string(count) + (count == 1 ? " bookmark" : " bookmarks")
                + "</span>" + MetadataSummary(node) + "</span></button>" + kBookmarkTools + "</div>\n<div class=\"list\" data-folder=\"" + id + "\" hidden>\n");
            BookmarkItems(writer, node.children, token);
            if (node.children.empty()) writer.Raw("<div class=\"placeholder\">Empty</div>\n");
            writer.Raw("</div></div>\n");
            continue;
        }
        const bool bookmarklet = IsBookmarkletURL(node.url);
        const bool query = IsBookmarkQueryURL(node.url);
        const bool link = IsBookmarkableURL(node.url) && !bookmarklet;
        const std::string href = query ? "summit-bookmarks:query?token=" + token + "&id=" + id : node.url;
        auto shown = bookmarklet ? std::string("Bookmarklet — run on a webpage from the Bookmarks menu or bar.")
            : query ? "Smart folder · " + node.url : node.url;
        if (auto scheme = shown.find("://"); scheme != std::string::npos) shown.erase(0, scheme + 3);
        writer.Raw("<div class=\"item\" data-id=\"" + id + "\"><div class=\"row\" data-title=\"" + EscapeHTML(node.title)
            + "\" data-url=\"" + EscapeHTML(node.url) + "\"" + MetadataAttributes(node) + ">");
        writer.Raw(link ? "<a class=\"link\" draggable=\"false\" href=\"" + EscapeHTML(href) + "\">" : std::string("<span class=\"link\">"));
        writer.Raw(writer.Icon(node.url) + "<span class=\"text\"><span class=\"title\">"
            + EscapeHTML(node.title.empty() ? node.url : node.title) + "</span><span class=\"url\">" + EscapeHTML(shown)
            + "</span>" + MetadataSummary(node) + "</span>" + (link ? "</a>" : "</span>") + kBookmarkTools + "</div></div>\n");
    }
}

std::string PercentDecode(std::string_view text)
{
    std::string result;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size() && std::isxdigit(static_cast<unsigned char>(text[i + 1]))
            && std::isxdigit(static_cast<unsigned char>(text[i + 2]))) {
            result += static_cast<char>(std::stoi(std::string(text.substr(i + 1, 2)), nullptr, 16));
            i += 2;
        } else result += text[i];
    }
    return result;
}
}

std::string BookmarkPageToken(const std::string& token)
{
    std::string clean;
    for (char c : token) if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')) clean += c;
    return clean.substr(0, 64);
}

std::optional<BookmarkPageLink> ParseBookmarkPageLink(std::string_view url)
{
    const std::string prefix = std::string(kBookmarksPageScheme) + ":";
    if (url.size() > 300000 || url.size() < prefix.size()) return std::nullopt;
    for (size_t i = 0; i < prefix.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(url[i])) != prefix[i]) return std::nullopt;
    url.remove_prefix(prefix.size());
    BookmarkPageLink link;
    const size_t query = url.find('?');
    link.action = std::string(url.substr(0, query));
    if (link.action.empty() || link.action.find_first_not_of("abcdefghijklmnopqrstuvwxyz-") != std::string::npos)
        return std::nullopt;
    std::string_view rest = query == std::string_view::npos ? std::string_view() : url.substr(query + 1);
    auto number = [](std::string_view text, int64_t& value) {
        if (text.empty() || text.size() > 18 || text.find_first_not_of("0123456789") != std::string_view::npos) return false;
        value = std::stoll(std::string(text));
        return true;
    };
    while (!rest.empty()) {
        const size_t end = rest.find('&');
        const auto field = rest.substr(0, end);
        rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
        const size_t equals = field.find('=');
        if (equals == std::string_view::npos) continue;
        const auto name = field.substr(0, equals), value = field.substr(equals + 1);
        int64_t parsed = 0;
        if (name == "token") link.token = std::string(value);
        else if (name == "id" && number(value, parsed)) link.id = parsed;
        else if (name == "section") {
            if (!number(value, parsed) || parsed > 4) return std::nullopt;
            link.section = static_cast<unsigned>(parsed);
        }
        else if (name == "folder" && number(value, parsed)) link.folder = parsed;
        else if (name == "index" && number(value, parsed)) link.index = static_cast<size_t>(parsed);
        else if (name == "title") { link.title = PercentDecode(value); link.hasTitle = true; }
        else if (name == "url") { link.url = PercentDecode(value); link.hasURL = true; }
        else if (name == "description") { link.description = PercentDecode(value); link.hasDescription = true; }
        else if (name == "tags") { link.tags = PercentDecode(value); link.hasTags = true; }
        else if (name == "keywords") { link.keywords = PercentDecode(value); link.hasKeywords = true; }
    }
    if (link.token.empty() || link.token != BookmarkPageToken(link.token)) return std::nullopt;
    if (link.section && (link.action != "query" || !link.id)) return std::nullopt;
    return link;
}

std::string BookmarkQueryPageName(int64_t id, unsigned section)
{
    return "bookmarks-query-" + std::to_string(id) + (section ? "-" + std::to_string(section) : "") + ".html";
}

std::optional<BookmarkQueryPageLocation> ParseBookmarkQueryPageName(std::string_view name)
{
    constexpr std::string_view prefix = "bookmarks-query-", suffix = ".html";
    if (name.size() < prefix.size() + suffix.size() || name.substr(0, prefix.size()) != prefix
        || name.substr(name.size() - suffix.size()) != suffix) return std::nullopt;
    name.remove_prefix(prefix.size()); name.remove_suffix(suffix.size());
    BookmarkQueryPageLocation location;
    const auto split = name.find('-');
    const auto id = name.substr(0, split);
    if (id.empty() || id.size() > 18 || id.find_first_not_of("0123456789") != std::string_view::npos) return std::nullopt;
    const auto parsed = std::from_chars(id.data(), id.data() + id.size(), location.id);
    if (parsed.ec != std::errc() || !location.id) return std::nullopt;
    if (split != std::string_view::npos) {
        const auto section = name.substr(split + 1);
        if (section.size() != 1 || section[0] < '1' || section[0] > '4') return std::nullopt;
        location.section = section[0] - '0';
    }
    return location;
}

std::string RenderBookmarksPage(const Bookmarks& bookmarks, const IconSource& icons, const std::string& pageToken)
{
    const std::string token = BookmarkPageToken(pageToken);
    PageWriter writer(icons);
    const bool empty = bookmarks.Empty();
    for (const auto* root : {&bookmarks.Bar(), &bookmarks.Other()}) {
        if (empty) break;
        const std::string id = std::to_string(root->id);
        writer.Raw("<section class=\"root\" data-folder=\"" + id + "\"><h2>" + EscapeHTML(root->title)
            + "</h2><div class=\"list\" data-folder=\"" + id + "\">\n");
        BookmarkItems(writer, root->children, token);
        if (root->children.empty())
            writer.Raw(std::string("<div class=\"placeholder\">") + (root->id == kBookmarksBarFolder
                ? "Drag bookmarks here to show them on the bookmarks bar." : "Drag bookmarks here.") + "</div>\n");
        writer.Raw("</div></section>\n");
    }
    std::string options;
    for (const auto& folder : bookmarks.Folders()) {
        std::string indent;
        for (size_t i = 0; i < folder.depth; ++i) indent += "\xC2\xA0\xC2\xA0\xC2\xA0\xC2\xA0";
        options += "<option value=\"" + std::to_string(folder.id) + "\">" + indent + EscapeHTML(folder.title) + "</option>";
    }
    std::string page = "<!doctype html>\n<html lang=\"en\">\n<meta charset=\"utf-8\">\n<title>Bookmarks</title>\n";
    page += kStyle;
    page += kBookmarksStyle;
    if (!writer.IconStyles().empty()) page += "<style>\n" + writer.IconStyles() + "</style>\n";
    page += "<main data-token=\"" + token + "\">\n<header><h1>Bookmarks</h1>";
    if (!empty) page += "<input id=\"filter\" type=\"search\" placeholder=\"Search Bookmarks\" autofocus>";
    page += "</header>\n<nav class=\"actions\">";
    page += "<button class=\"button\" type=\"button\" id=\"new-folder\" data-folder=\"" + std::to_string(kOtherBookmarksFolder)
        + "\">New Folder…</button>";
    page += "<a class=\"button\" href=\"" + EscapeHTML(std::string(kBookmarksPageScheme) + ":import?token=" + token) + "\">Import…</a>";
    if (!empty) page += "<a class=\"button\" href=\"" + EscapeHTML(std::string(kBookmarksPageScheme) + ":export?token=" + token)
        + "\">Export…</a><span class=\"hint\">Drag bookmarks to move them.</span>";
    page += "</nav>\n<template id=\"folder-options\">" + options + "</template>\n";
    if (empty)
        page += "<p class=\"empty\">No bookmarks yet. Use Bookmarks › Bookmark This Page, or the star in the toolbar, "
            "or import them from another browser.</p>\n";
    else {
        page += writer.Body();
        page += "<p class=\"empty\" id=\"none\" hidden>Nothing matches your search.</p>\n";
    }
    page += "</main>\n";
    page += kBookmarksScript;
    page += "</html>\n";
    return WithPagePolicy(std::move(page), {kBookmarksScript});
}

std::string RenderBookmarkQueryPage(const Bookmarks& bookmarks, const std::vector<PageRecord>& history, int64_t id,
    const IconSource& icons, const std::string& pageToken, unsigned section)
{
    const auto token = BookmarkPageToken(pageToken);
    const auto* saved = bookmarks.Find(id);
    const auto target = ResolveBookmarkQueryTarget(bookmarks, history, id, section);
    const bool available = target.error.empty();
    const auto title = available ? target.node.title : std::string("Smart folder unavailable");
    auto result = available ? QueryBookmarks(target.node.url, bookmarks, history, target.node.origin) : BookmarkQueryResult{{}, target.error};
    PageWriter writer(icons);
    std::function<void(const std::vector<BookmarkNode>&, unsigned)> rows = [&](const auto& nodes, unsigned depth) {
        for (size_t index = 0; index < nodes.size(); ++index) {
            const auto& node = nodes[index];
            if (node.separator) { writer.Raw("<hr>\n"); continue; }
            if (node.folder) {
                const auto heading = std::to_string(std::min(2u + depth, 6u));
                writer.Raw("<section class=\"query-group\"><h" + heading + ">" + EscapeHTML(node.title) + "</h" + heading + ">\n");
                rows(node.children, depth + 1); writer.Raw("</section>\n"); continue;
            }
            const bool script = IsBookmarkletURL(node.url), query = IsBookmarkQueryURL(node.url);
            const auto child = !node.id ? BookmarkQuerySectionForURL(node.url) : 0;
            const auto href = query ? "summit-bookmarks:query?token=" + token + "&id=" + std::to_string(child ? id : node.id)
                + (child ? "&section=" + std::to_string(child) : "") : node.url;
            writer.Raw("<div class=\"query-result\">");
            writer.Raw(script ? "<span class=\"link\">" : "<a class=\"link\" href=\"" + EscapeHTML(href) + "\">");
            writer.Raw(writer.Icon(node.url) + "<span class=\"text\"><span class=\"title\">"
                + EscapeHTML(node.title.empty() ? node.url : node.title) + "</span><span class=\"url\">"
                + EscapeHTML(script ? "Bookmarklet · Run from the Bookmarks menu or bar" : node.url)
                + "</span>");
            if (!depth && result.visitTimes.size() == nodes.size())
                writer.Raw("<span class=\"visit-time\">Visited " + EscapeHTML(FormatBookmarkVisitTime(result.visitTimes[index])) + "</span>");
            writer.Raw("</span>" + std::string(script ? "</span>" : "</a>") + "</div>\n");
        }
    };
    rows(result.items, 0);
    std::string page = "<!doctype html><html lang=\"en\"><meta charset=\"utf-8\"><title>" + EscapeHTML(title) + " — Bookmarks</title>\n";
    page += kStyle; page += kBookmarksStyle;
    page += "<style>.query-result{padding:10px 0;border-bottom:1px solid #8884}.query-group .query-group{margin-left:24px}.visit-time{display:block;font-size:13px;font-variant-numeric:tabular-nums}" + writer.IconStyles() + "</style>\n";
    page += "<main><header><h1>" + EscapeHTML(title) + "</h1></header><nav class=\"actions\"><a class=\"button\" href=\"summit-bookmarks:query?token="
        + token + "&amp;id=0\">All Bookmarks</a>";
    if (saved && IsBookmarkQueryURL(saved->url)) {
        if (section) page += "<a class=\"button\" href=\"summit-bookmarks:query?token=" + token + "&amp;id=" + std::to_string(id)
            + "\">Back to " + EscapeHTML(saved->title) + "</a>";
        page += "<a class=\"button\" href=\"summit-bookmarks:edit?token=" + token + "&amp;id=" + std::to_string(id) + "\">Edit Smart Folder…</a>";
    }
    page += "</nav><p class=\"hint\">Results follow your saved bookmarks and history.</p>\n";
    if (!result.error.empty()) page += "<p class=\"empty\">" + EscapeHTML(result.error) + "</p>\n";
    else if (result.items.empty()) page += "<p class=\"empty\">No matching pages.</p>\n";
    else page += writer.Body();
    if (available) page += "<p class=\"hint\">" + EscapeHTML(target.node.url) + "</p>\n";
    return WithPagePolicy(page + "</main></html>\n");
}

namespace {
const char* kReadingListStyle = R"(<style>
nav.actions{display:flex;gap:8px;align-items:center;margin:-8px 0 20px;color:#63766b;font-size:13px}
.button{font:inherit;font-size:13px;color:#243f36;text-decoration:none;padding:5px 12px;border:1px solid #d5e0d6;border-radius:7px;background:white;cursor:pointer}
.button:hover{background:#eef5ed}.hint{color:#7b897f;font-size:12px;margin-left:auto}
.row{padding:0 8px 0 12px}.row:hover{background:#eef5ed}
.link{flex:1;min-width:0;display:flex;align-items:center;gap:12px;padding:8px 0;color:inherit;text-decoration:none}
.dot{flex:none;width:8px;height:8px;border-radius:50%;background:#2c7d68}.read .dot{background:none}
.read .title{color:#5d7166}
.badge{flex:none;font-size:11px;color:#456c51;background:#dfeade;border-radius:4px;padding:1px 6px}
.tools{flex:none;display:flex;gap:2px;opacity:.55}.row:hover .tools{opacity:1}
.tool{font-size:12px;color:#456c51;text-decoration:none;padding:3px 7px;border-radius:5px}
.tool:hover{background:#dfeade}
</style>
)";

std::string ShortDate(int64_t seconds, int64_t now)
{
    if (seconds <= 0) return {};
    static const char* months[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    const std::tm time = LocalTime(seconds), today = LocalTime(now);
    char text[32];
    if (DayKey(time) == DayKey(today)) std::snprintf(text, sizeof text, "%02d:%02d", time.tm_hour, time.tm_min);
    else if (time.tm_year == today.tm_year) std::snprintf(text, sizeof text, "%d %s", time.tm_mday, months[time.tm_mon % 12]);
    else std::snprintf(text, sizeof text, "%d %s %d", time.tm_mday, months[time.tm_mon % 12], time.tm_year + 1900);
    return text;
}
}

std::string RenderReadingListPage(const std::vector<ReadingListItem>& list, int64_t now, const IconSource& icons,
    const std::string& pageToken)
{
    const auto token = BookmarkPageToken(pageToken);
    PageWriter writer(icons);
    auto link = [&](const char* action, const std::string& id) {
        return EscapeHTML(std::string(kReadingListPageScheme) + ":" + action + "?token=" + token + (id.empty() ? "" : "&id=" + id));
    };
    size_t read = 0;
    for (bool unread : { true, false }) {
        bool any = false;
        for (const auto& item : list) {
            if ((item.read == 0) != unread) continue;
            if (!any) writer.Raw(std::string("<section><h2>") + (unread ? "Unread" : "Read") + "</h2><div class=\"list\">\n");
            any = true;
            if (!unread) ++read;
            auto shown = item.url;
            if (auto scheme = shown.find("://"); scheme != std::string::npos) shown.erase(0, scheme + 3);
            // Opening goes through the browser (summit-reading-list:open), which
            // marks the item read; the row's title shows the address.
            writer.Raw("<div class=\"row" + std::string(unread ? "" : " read") + "\" title=\"" + EscapeHTML(item.url) + "\">"
                + "<a class=\"link\" href=\"" + link("open", item.id) + "\"><span class=\"dot\"></span>" + writer.Icon(item.url)
                + "<span class=\"text\"><span class=\"title\">" + EscapeHTML(item.title.empty() ? item.url : item.title)
                + "</span><span class=\"url\">" + EscapeHTML(shown) + "</span></span>"
                + (item.archived ? "<span class=\"badge\" title=\"Saved for reading offline\">Offline</span>" : "")
                + "<span class=\"time\">" + EscapeHTML(ShortDate(item.added, now)) + "</span></a><span class=\"tools\">"
                + "<a class=\"tool\" href=\"" + link(unread ? "read" : "unread", item.id) + "\">"
                + (unread ? "Mark as Read" : "Mark as Unread") + "</a>"
                + (item.archived ? "<a class=\"tool\" href=\"" + link("offline", item.id) + "\">Saved Copy</a>" : "")
                + "<a class=\"tool\" href=\"" + link("remove", item.id) + "\">Remove</a></span></div>\n");
        }
        if (any) writer.Raw("</div></section>\n");
    }
    const bool empty = list.empty();
    std::string page = "<!doctype html>\n<html lang=\"en\">\n<meta charset=\"utf-8\">\n<title>Reading List</title>\n";
    page += kStyle;
    page += kReadingListStyle;
    if (!writer.IconStyles().empty()) page += "<style>\n" + writer.IconStyles() + "</style>\n";
    page += "<main>\n<header><h1>Reading List</h1>";
    if (!empty) page += "<input id=\"filter\" type=\"search\" placeholder=\"Search Reading List\" autofocus>";
    page += "</header>\n";
    if (empty)
        page += "<p class=\"empty\">Pages you add to your Reading List are kept here to read later, with a copy saved for "
            "reading offline. Use Bookmarks › Add to Reading List, or right-click a link.</p>\n";
    else {
        page += "<nav class=\"actions\"><span>" + std::to_string(list.size() - read) + " unread</span>";
        if (read) page += "<a class=\"button\" href=\"" + link("clear-read", "") + "\">Clear Read Items</a>";
        page += "<span class=\"hint\">Opening a page marks it read.</span></nav>\n";
        page += writer.Body();
        page += "<p class=\"empty\" id=\"none\" hidden>Nothing matches your search.</p>\n";
    }
    page += "</main>\n";
    if (!empty) page += kFilterScript;
    page += "</html>\n";
    return WithPagePolicy(std::move(page), {kFilterScript});
}

// all: the one action without an id.
static std::optional<ReadingListPageLink> ParsePageLink(std::string_view url, const char* scheme, std::initializer_list<const char*> actions,
    std::string_view all, bool (*validID)(const std::string&))
{
    const std::string prefix = std::string(scheme) + ":";
    if (url.size() > 4096 || url.size() < prefix.size()) return std::nullopt;
    for (size_t i = 0; i < prefix.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(url[i])) != prefix[i]) return std::nullopt;
    url.remove_prefix(prefix.size());
    ReadingListPageLink link;
    const size_t query = url.find('?');
    link.action = std::string(url.substr(0, query));
    if (std::none_of(actions.begin(), actions.end(), [&](const char* known) { return link.action == known; }))
        return std::nullopt;
    std::string_view rest = query == std::string_view::npos ? std::string_view() : url.substr(query + 1);
    while (!rest.empty()) {
        const size_t end = rest.find('&');
        const auto field = rest.substr(0, end);
        rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
        const size_t equals = field.find('=');
        if (equals == std::string_view::npos) continue;
        const auto name = field.substr(0, equals), value = field.substr(equals + 1);
        if (name == "token") link.token = std::string(value);
        else if (name == "id") link.id = std::string(value);
    }
    if (link.token.empty() || link.token != BookmarkPageToken(link.token)) return std::nullopt;
    if ((link.action == all) != link.id.empty() || (!link.id.empty() && !validID(link.id)))
        return std::nullopt;
    return link;
}

std::optional<ReadingListPageLink> ParseReadingListPageLink(std::string_view url)
{
    return ParsePageLink(url, kReadingListPageScheme, { "open", "offline", "read", "unread", "remove", "clear-read" }, "clear-read",
        [](const std::string& id) { return IsReadingListID(id); });
}

ArchivePage SelectArchivePage(const Profile& profile)
{
    ArchivePage page { {}, OrderedSpaces(profile.spaces, {}) };
    for (auto tab = profile.recentlyCleaned.rbegin(); tab != profile.recentlyCleaned.rend(); ++tab) {
        if (spacelock::MayShow(profile, *tab)) page.tabs.push_back(*tab);
        else page.locked = true;
    }
    return page;
}

std::string RenderArchivePage(const ArchivePage& archive, int64_t now, const IconSource& icons, const std::string& pageToken)
{
    const auto token = BookmarkPageToken(pageToken);
    PageWriter writer(icons);
    const auto link = [&](const char* action, const std::string& id) {
        return EscapeHTML(std::string(kArchivePageScheme) + ":" + action + "?token=" + token + (id.empty() ? "" : "&id=" + id));
    };
    for (const auto& day : GroupHistoryByDay(archive.tabs, now)) {
        writer.Raw("<section><h2>" + EscapeHTML(day.label) + "</h2><div class=\"list\">\n");
        for (const auto& visit : day.visits) {
            const auto& tab = *visit.page;
            const auto id = ArchiveID(tab);
            auto shown = tab.url;
            if (auto scheme = shown.find("://"); scheme != std::string::npos) shown.erase(0, scheme + 3);
            const std::string space = tab.closedPlace ? tab.closedPlace->space : "";
            writer.Raw("<div class=\"row\" title=\"" + EscapeHTML(tab.url) + "\"><a class=\"link\" href=\"" + link("open", id) + "\">" + writer.Icon(tab.url)
                + "<span class=\"text\"><span class=\"title\">" + EscapeHTML(tab.title.empty() ? tab.url : tab.title) + "</span><span class=\"url\">" + EscapeHTML(shown)
                + "</span></span>"
                + (archive.spaces.size() > 1 && HasSpace(archive.spaces, space) ? "<span class=\"badge\">" + EscapeHTML(ResolveSpace(archive.spaces, space).space.name) + "</span>" : "")
                + "<span class=\"time\">" + EscapeHTML(VisitTime(visit.time)) + "</span></a><span class=\"tools\"><a class=\"tool\" href=\"" + link("remove", id)
                + "\">Remove</a></span></div>\n");
        }
        writer.Raw("</div></section>\n");
    }
    const bool empty = archive.tabs.empty();
    std::string page = "<!doctype html>\n<html lang=\"en\">\n<meta charset=\"utf-8\">\n<title>Recently Cleaned</title>\n";
    page += kStyle;
    page += kReadingListStyle;
    if (!writer.IconStyles().empty()) page += "<style>\n" + writer.IconStyles() + "</style>\n";
    page += "<main>\n<header><h1>Recently Cleaned</h1>";
    if (!empty) page += "<input id=\"filter\" type=\"search\" placeholder=\"Search closed tabs\" autofocus>";
    page += "</header>\n";
    const std::string locked = archive.locked ? "<p class=\"empty\">Tabs of locked spaces are not shown.</p>\n" : "";
    if (empty) {
        page += locked.empty() ? "<p class=\"empty\">Tabs that Summit closes because they were not used for a while are listed here.</p>\n" : locked;
    } else {
        page += "<nav class=\"actions\"><span>" + std::to_string(archive.tabs.size()) + (archive.tabs.size() == 1 ? " tab" : " tabs")
            + "</span><a class=\"button\" href=\"" + link("clear", "") + "\">Clear</a></nav>\n" + writer.Body()
            + "<p class=\"empty\" id=\"none\" hidden>Nothing matches your search.</p>\n" + locked;
    }
    page += "</main>\n";
    if (!empty) page += kFilterScript;
    page += "</html>\n";
    return WithPagePolicy(std::move(page), {kFilterScript});
}

std::optional<ArchivePageLink> ParseArchivePageLink(std::string_view url)
{
    return ParsePageLink(url, kArchivePageScheme, { "open", "remove", "clear" }, "clear",
        [](const std::string& id) { return id.size() == 16 && id.find_first_not_of("0123456789abcdef") == std::string::npos; });
}

std::string RenderPrivateStartPage(const std::string& searchEngineName, const std::string& searchTemplate)
{
    const auto query = searchTemplate.find('?');
    const auto action = searchTemplate.substr(0, query);
    const auto equals = searchTemplate.find('=', query);
    const bool simple = equals != std::string::npos && searchTemplate.substr(equals + 1) == "{searchTerms}"
        && searchTemplate.find_first_of("&#", query) == std::string::npos;
    const auto parameter = simple ? searchTemplate.substr(query + 1, equals - query - 1) : std::string("q");
    static constexpr const char* templateScript = R"(<script>
const form = document.querySelector("form");
form.elements.terms.disabled = false;
form.addEventListener("submit", event => {
  event.preventDefault();
  const terms = encodeURIComponent(form.elements.terms.value.trim()).replace(/[!'()*]/g,
    c => "%" + c.charCodeAt(0).toString(16).toUpperCase());
  location.assign(form.dataset.template.replaceAll("{searchTerms}", terms));
});
</script>)";
    std::string page = R"(<!doctype html>
<html lang="en">
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>New Private Tab</title>
<style>
*{box-sizing:border-box}html{background:#2a1a45}body{margin:0;color:#f1ebfb;font:16px/1.55 system-ui,sans-serif;
background:linear-gradient(160deg,#3b2566 0%,#2a1a45 55%,#20133a 100%);min-height:100vh}
main{max-width:720px;margin:auto;padding:64px 40px 40px}
.mask{display:block;margin-bottom:26px}
h1{font-size:38px;line-height:1.15;margin:0 0 14px;letter-spacing:-.5px}
p{margin:0 0 12px;color:#d6caec}
form{display:flex;margin:30px 0 34px;background:#fff;border-radius:10px;overflow:hidden;box-shadow:0 6px 24px rgba(0,0,0,.28)}
input{flex:1;border:0;padding:14px 16px;font:inherit;color:#1e1530;outline:none;min-width:0}
button{border:0;background:#8460c4;color:#fff;font:inherit;font-weight:600;padding:0 20px;cursor:pointer}
button:hover{background:#9670d6}
.cards{display:grid;grid-template-columns:1fr 1fr;gap:16px}
.card{background:rgba(255,255,255,.07);border:1px solid rgba(255,255,255,.12);border-radius:10px;padding:16px 18px}
.card h2{font-size:14px;margin:0 0 6px;color:#fff;letter-spacing:.3px}.card p{font-size:14px;margin:0}
@media(max-width:620px){main{padding:40px 22px}.cards{grid-template-columns:1fr}h1{font-size:30px}}
</style>
<main>
<svg class="mask" width="80" height="44" viewBox="0 0 80 44" aria-hidden="true" focusable="false">
  <path fill="#eee5ff" fill-rule="evenodd" d="M2 5 Q12 5 24 9 Q34 13 40 12 Q46 13 56 9 Q68 5 78 5
    C76 24 70 38 57 38 C48 38 45 29 40 29 C35 29 32 38 23 38 C10 38 4 24 2 5 Z
    M12 16 Q22 15 32 22 Q28 28 21 26 Q15 25 12 16 Z
    M68 16 Q58 15 48 22 Q52 28 59 26 Q65 25 68 16 Z"/>
  <path fill="#bfa1ee" d="M2 5 Q12 5 24 9 Q34 13 40 12 Q46 13 56 9 Q68 5 78 5
    Q60 10 49 16 L40 22 L31 16 Q20 10 2 5 Z"/>
</svg>
<h1>Private Browsing</h1>
<p>Pages you open in private windows are not added to your history. Their cookies, site data and cache
are kept apart from your other windows and forgotten when you close the last private window.
Translation runs on this computer: no page text leaves it, and the Translate window keeps no history here.</p>
<form action=")" + EscapeHTML(action) + R"(" method="get" data-template=")" + EscapeHTML(searchTemplate) + R"(">
<input id="terms" name=")" + EscapeHTML(parameter) + (simple ? "\"" : "\" disabled") + R"( type="search" placeholder="Search with )" + EscapeHTML(searchEngineName) + R"(" aria-label="Search" autofocus>
<button type="submit">Search</button>
</form>
<div class="cards">
<div class="card"><h2>SUMMIT FORGETS</h2><p>The pages you visit, what you search for, cookies, site data, cached files and zoom levels you set here.</p></div>
<div class="card"><h2>SUMMIT KEEPS</h2><p>Files you download and bookmarks you create. An extension can run here if you turn on “Allow in private windows” for it.</p></div>
</div>
</main>
</html>
)";
    if (!simple) {
        page.insert(page.find("</main>"), templateScript);
        return WithPagePolicy(std::move(page), {templateScript});
    }
    return WithPagePolicy(std::move(page));
}

std::string RenderSourcePage(const std::string& url, const std::string* source)
{
    std::string html = "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\">\n<title>";
    html += !source ? std::string("Page Source") : "Source of " + EscapeHTML(url);
    html += "</title>\n<style>\n"
        ":root{color-scheme:light dark}\n"
        "body{margin:0;font:13px/1.5 ui-monospace,\"DejaVu Sans Mono\",\"Cascadia Mono\",Consolas,monospace;background:#fff;color:#1d2420}\n"
        "header{position:sticky;top:0;display:flex;gap:16px;align-items:center;padding:7px 14px;"
        "font:13px system-ui,sans-serif;background:#f3f6f4;border-bottom:1px solid #d9e0dc;z-index:1}\n"
        "header .url{flex:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;color:#4a5a52}\n"
        "header a{color:inherit}\n"
        "ol{margin:0;padding:8px 0;list-style:none;counter-reset:line}\n"
        "li{counter-increment:line;white-space:pre;padding:0 14px 0 6em;position:relative;min-height:1.5em}\n"
        "li::before{content:counter(line);position:absolute;left:0;width:4.6em;text-align:right;color:#8a968f;user-select:none}\n"
        "body:has(#wrap:checked) li{white-space:pre-wrap;overflow-wrap:anywhere}\n"
        ".note{font:15px system-ui,sans-serif;padding:40px;max-width:40em;margin:auto;color:#4a5a52}\n"
        "@media (prefers-color-scheme:dark){body{background:#17201c;color:#dfe7e2}"
        "header{background:#1f2a25;border-color:#2e3a34}header .url{color:#a8b5ae}li::before{color:#66756d}.note{color:#a8b5ae}}\n"
        "</style></head><body>\n";
    if (!source) {
        html += "<p class=\"note\">This page's source is no longer kept. Open the page and choose View Page Source "
            "again.</p>\n</body></html>\n";
        return WithPagePolicy(std::move(html));
    }
    const bool web = url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0;
    html += "<header><span class=\"url\">";
    html += web ? "<a href=\"" + EscapeHTML(url) + "\">" + EscapeHTML(url) + "</a>" : EscapeHTML(url);
    size_t lines = source->empty() ? 0 : 1 + std::count(source->begin(), source->end(), '\n');
    if (lines && source->back() == '\n')
        --lines;
    html += "</span><span>" + std::to_string(lines) + (lines == 1 ? " line" : " lines") + "</span>"
        "<label><input type=\"checkbox\" id=\"wrap\"> Wrap Lines</label></header>\n<ol>";
    html.reserve(html.size() + source->size() * 11 / 10 + lines * 10);
    size_t start = 0;
    for (size_t line = 0; line < lines; ++line) {
        size_t end = source->find('\n', start);
        if (end == std::string::npos)
            end = source->size();
        std::string_view text(source->data() + start, end - start);
        if (!text.empty() && text.back() == '\r')
            text.remove_suffix(1);
        html += "<li>";
        html += EscapeHTML(text);
        html += "</li>\n";
        start = end + 1;
    }
    html += "</ol>\n</body></html>\n";
    return WithPagePolicy(std::move(html));
}
}
