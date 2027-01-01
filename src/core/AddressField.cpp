#include "AddressField.h"
#include "Address.h"
#include <algorithm>
#include <array>

namespace summit {
namespace {
constexpr size_t kMaxURL = 8192;

std::string Lower(std::string_view text)
{
    std::string lower(text);
    for (auto& c : lower) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return lower;
}

bool Web(std::string_view url) { return url.starts_with("https://") || url.starts_with("http://"); }

std::string_view WithoutWWW(std::string_view host) { return host.starts_with("www.") ? host.substr(4) : host; }

std::string Host(std::string_view url)
{
    return Web(url) ? Lower(WithoutWWW(AddressHost(url))) : std::string();
}

// Where the path starts, npos without one.
size_t PathStart(std::string_view url) { return url.find_first_of("/?#", url.find("://") + 3); }

// Host (with its port) and path, for "is this the same page".
std::string Page(std::string_view url)
{
    if (!Web(url)) return std::string(url);
    const auto start = url.find("://") + 3;
    const auto path = PathStart(url);
    std::string page(WithoutWWW(Lower(url.substr(start, path == std::string_view::npos ? path : path - start))));
    if (path == std::string_view::npos || url[path] != '/') page += '/';
    if (path != std::string_view::npos) page += url.substr(path, url.find('#', path) - path);
    return page;
}

bool FrontPage(std::string_view url)
{
    if (!Web(url)) return false;
    const auto path = PathStart(url);
    return path == std::string_view::npos || url.substr(path) == "/";
}

// Results of a search are no site that was typed.
bool OfSearchEngine(std::string_view url)
{
    for (const auto& engine : SearchEngines()) {
        const auto prefix = std::string_view(engine.urlTemplate).substr(0, engine.urlTemplate.find('{'));
        if (prefix.size() > PathStart(engine.urlTemplate) + 1 && url.size() > prefix.size() && url.starts_with(prefix)) return true;
    }
    return false;
}

// What the field shows for it: no scheme, no "www.", in lower case.
std::string Typing(std::string_view text)
{
    auto typing = Lower(Trim(text));
    for (std::string_view prefix : {"https://", "http://"})
        if (typing.starts_with(prefix)) { typing.erase(0, prefix.size()); break; }
    return std::string(WithoutWWW(typing));
}

// Puts a row first; a row of the same address that is there already moves.
void Lead(AddressMatches& matches, Suggestion row, size_t limit)
{
    auto& pages = matches.pages;
    const auto known = std::find_if(pages.begin(), pages.end(), [&](const auto& page) {
        return (page.kind == Suggestion::Kind::History || page.kind == Suggestion::Kind::Bookmark) && page.url == row.url;
    });
    if (known != pages.end()) std::rotate(pages.begin(), known, known + 1);
    else pages.insert(pages.begin(), std::move(row));
    if (pages.size() > limit) pages.resize(limit);
}

// Mail services whose addresses say nothing about where someone works.
constexpr std::array<std::string_view, 58> kMailServices = {"126.com", "163.com", "aol.com", "att.net", "bigpond.com", "bluewin.ch",
    "btinternet.com", "comcast.net", "cox.net", "duck.com", "fastmail.com", "fastmail.fm", "free.fr", "freenet.de", "gmail.com",
    "gmx.at", "gmx.ch", "gmx.com", "gmx.de", "gmx.net", "googlemail.com", "hey.com", "hotmail.co.uk", "hotmail.com", "hotmail.fr",
    "icloud.com", "laposte.net", "libero.it", "live.com", "mac.com", "mail.com", "mail.ru", "mailbox.org", "me.com", "msn.com",
    "naver.com", "orange.fr", "outlook.com", "passport.com", "pm.me", "posteo.de", "proton.me", "protonmail.com", "qq.com",
    "rocketmail.com", "sbcglobal.net", "seznam.cz", "t-online.de", "tuta.com", "tuta.io", "tutanota.com", "verizon.net", "web.de",
    "yahoo.co.jp", "yahoo.co.uk", "yahoo.com", "yandex.ru", "zoho.com"};
constexpr std::array<std::string_view, 7> kMoreMailServices = {"live.co.uk", "outlook.de", "wp.pl", "yahoo.fr", "yandex.com", "ymail.com", "o2.pl"};
// Names no public registry gives out (as ResolveAddress has them) or that
// are only for examples.
constexpr std::array<std::string_view, 15> kPrivateEndings = {"arpa", "corp", "example", "home", "internal", "intranet", "invalid",
    "lan", "local", "localdomain", "localhost", "onion", "private", "test", "alt"};

char LowerASCII(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
bool Letter(char c) { return (c >= 'a' && c <= 'z') || static_cast<unsigned char>(c) >= 0x80; }
bool Digit(char c) { return c >= '0' && c <= '9'; }

bool Same(const Suggestion& a, const Suggestion& b)
{
    return a.kind == b.kind && a.url == b.url && a.tabID == b.tabID && a.command == b.command;
}
}

void AddressUndo::Reset(std::string text)
{
    fSteps.assign(1, std::move(text));
    fAt = 0;
    fRun = 0;
}

void AddressUndo::Changed(std::string text)
{
    const std::string& last = fSteps[fAt];
    if (text == last) return;
    // One character more or less continues the run; the first one replaces
    // what was selected and starts it.
    const auto characters = [](const std::string& value) {
        return std::count_if(value.begin(), value.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xc0) != 0x80; });
    };
    const auto more = characters(text) - characters(last);
    const int run = more == 1 ? 1 : more == -1 ? -1 : characters(text) == 1 ? 1 : 0;
    fSteps.resize(fAt + 1);
    if (run && run == fRun && more == run) fSteps[fAt] = std::move(text);
    else {
        fSteps.push_back(std::move(text));
        if (fSteps.size() > 100) fSteps.erase(fSteps.begin());
        fAt = fSteps.size() - 1;
    }
    fRun = run;
}

std::optional<std::string> AddressUndo::Undo()
{
    if (!CanUndo()) return std::nullopt;
    fRun = 0;
    return fSteps[--fAt];
}

std::optional<std::string> AddressUndo::Redo()
{
    if (!CanRedo()) return std::nullopt;
    fRun = 0;
    return fSteps[++fAt];
}

bool LeavesSite(std::string_view url, std::string_view target)
{
    const auto from = Host(url), to = Host(target);
    return !from.empty() && !to.empty() && from != to;
}

void TypedRedirectWatch::Typed(int64_t tab, std::string_view url, int64_t now)
{
    fTabs.erase(tab);
    std::erase_if(fTabs, [&](const auto& entry) { return entry.second.until < now; });
    const auto path = Web(url) ? PathStart(url) : 0;
    const auto authority = Web(url) ? url.substr(0, path) : std::string_view();
    if (url.size() > kMaxURL || Host(url).empty() || authority.find('@') != std::string_view::npos
        || url.find('?') != std::string_view::npos || OfSearchEngine(url)) return;
    std::string typed(url.substr(0, url.find('#')));
    if (path == std::string_view::npos || typed.size() <= path) typed += '/';
    fTabs[tab] = {std::move(typed), {}, now + kTypedIntentTime};
}

std::optional<TypedRedirect> TypedRedirectWatch::Committed(int64_t tab, std::string_view url, std::string_view title, int64_t now)
{
    const auto entry = fTabs.find(tab);
    if (entry == fTabs.end()) return std::nullopt;
    auto& watched = entry->second;
    // An empty page before the real one is not where it led.
    if (watched.target.empty() && !Web(url) && watched.until >= now) return std::nullopt;
    if (!watched.target.empty() || watched.until < now || url.size() > kMaxURL) {
        fTabs.erase(entry);
        return std::nullopt;
    }
    TypedRedirect redirect;
    redirect.url = watched.typed;
    if (!LeavesSite(watched.typed, url)) {
        fTabs.erase(entry);
        return redirect;
    }
    redirect.target = url;
    redirect.title = title;
    redirect.visits = 1;
    watched.target = url;
    watched.until = now + kTypedTitleTime;
    return redirect;
}

std::optional<TypedRedirect> TypedRedirectWatch::Titled(int64_t tab, std::string_view url, std::string_view title, int64_t now)
{
    const auto entry = fTabs.find(tab);
    if (entry == fTabs.end() || entry->second.target.empty() || title.empty()) return std::nullopt;
    if (entry->second.until < now) {
        fTabs.erase(entry);
        return std::nullopt;
    }
    if (url != entry->second.target) return std::nullopt;
    return TypedRedirect{entry->second.typed, entry->second.target, std::string(title), 0, 0};
}

void AddTypedRedirects(AddressMatches& matches, const std::vector<TypedRedirect>& redirects, std::string_view typed, size_t limit, bool complete,
    const std::set<std::string>& never)
{
    const auto text = Typing(typed);
    if (text.size() < 2 || text.find_first_of(" \t") != std::string::npos) return;
    std::vector<const TypedRedirect*> found;
    for (const auto& redirect : redirects) {
        if (NeverSuggested(never, AddressHost(redirect.url)) || NeverSuggested(never, AddressHost(redirect.target))) continue;
        const auto shown = Page(redirect.url);
        if (shown.starts_with(text) || shown == text + "/") found.push_back(&redirect);
    }
    if (found.empty()) return;
    // The list is newest first; the ones used more come before.
    std::stable_sort(found.begin(), found.end(), [](const auto* a, const auto* b) { return a->visits > b->visits; });
    if (complete && matches.fill.Empty() && Trim(typed) == typed) {
        const auto shown = Page(found.front()->url);
        const auto host = shown.substr(0, shown.find('/') + 1);
        if (host.size() > text.size() && host.starts_with(text))
            matches.fill = {std::string(typed) + host.substr(text.size()), found.front()->url.substr(0, PathStart(found.front()->url)) + "/"};
    }
    if (!limit) return;
    if (found.size() > 2) found.resize(2);
    for (auto it = found.rbegin(); it != found.rend(); ++it)
        Lead(matches, {(*it)->Opens(), (*it)->title.empty() ? ShortAddress((*it)->target) : (*it)->title, Suggestion::Kind::History}, limit);
}

std::string EmailSite(std::string_view typed)
{
    auto text = Trim(typed);
    if (text.starts_with("mailto:")) return {};
    if (text.size() > 2 && text.front() == '<' && text.back() == '>') text = text.substr(1, text.size() - 2);
    const auto at = text.find('@');
    if (at == std::string::npos || !at || at > 64 || text.find('@', at + 1) != std::string::npos) return {};
    const auto name = std::string_view(text).substr(0, at);
    if (name.front() == '.' || name.back() == '.' || name.find("..") != std::string_view::npos
        || !std::all_of(name.begin(), name.end(), [](char c) {
            return Letter(LowerASCII(c)) || Digit(c) || std::string_view("!#$%&'*+-/=?^_`{|}~.").find(c) != std::string_view::npos;
        })) return {};
    const auto host = Lower(std::string_view(text).substr(at + 1));
    // Hidden or direction-changing characters are not part of a name.
    if (host.size() > 253 || DisplayText(host, 253) != host) return {};
    size_t labels = 0;
    std::string_view last;
    for (size_t start = 0; start <= host.size();) {
        const auto end = std::min(host.find('.', start), host.size());
        last = std::string_view(host).substr(start, end - start);
        if (last.empty() || last.size() > 63 || last.front() == '-' || last.back() == '-'
            || !std::all_of(last.begin(), last.end(), [](char c) { return Letter(c) || Digit(c) || c == '-'; })) return {};
        ++labels;
        start = end + 1;
    }
    if (labels < 2 || last.size() < 2 || !(last.starts_with("xn--") || std::all_of(last.begin(), last.end(), Letter))) return {};
    const auto in = [](const auto& list, std::string_view name) { return std::find(list.begin(), list.end(), name) != list.end(); };
    if (in(kPrivateEndings, last) || in(kMailServices, host) || in(kMoreMailServices, host)) return {};
    return "https://" + host + "/";
}

void AddEmailSite(AddressMatches& matches, std::string_view typed, size_t limit)
{
    if (!limit) return;
    auto site = EmailSite(typed);
    if (site.empty()) return;
    auto name = ShortAddress(site);
    Lead(matches, {std::move(site), std::move(name), Suggestion::Kind::Site}, limit);
}

bool PreferOpenTab(AddressMatches& matches, const std::vector<OpenTab>& tabs, std::string_view typed, size_t limit)
{
    if (!limit || tabs.empty()) return false;
    std::string url = matches.fill.url;
    if (url.empty()) {
        const auto address = ResolveAddress(typed);
        if (address.search || !address.error.empty() || !address.bang.empty() || Trim(typed).empty()) return false;
        url = address.url;
    }
    const auto page = Page(url);
    auto tab = std::find_if(tabs.begin(), tabs.end(), [&](const auto& open) { return !open.elsewhere && Page(open.url) == page; });
    if (tab == tabs.end() && FrontPage(url)) {
        const auto site = page.substr(0, page.find('/') + 1);
        tab = std::find_if(tabs.begin(), tabs.end(), [&](const auto& open) { return !open.elsewhere && Web(open.url) && Page(open.url).starts_with(site); });
    }
    if (tab == tabs.end()) return false;
    auto& rows = matches.pages;
    std::erase_if(rows, [&](const auto& row) { return row.kind == Suggestion::Kind::Tab && row.tabID == tab->id; });
    Suggestion row{DisplayAddress(tab->url), tab->title, Suggestion::Kind::Tab, 0, tab->id, tab->label};
    row.preferred = true;
    rows.insert(rows.begin(), std::move(row));
    if (rows.size() > limit) rows.resize(limit);
    return true;
}

std::vector<Suggestion> HoldRows(const std::vector<Suggestion>& shown, std::vector<Suggestion> next, const std::vector<size_t>& held, size_t limit)
{
    std::map<size_t, const Suggestion*> kept;
    for (const auto index : held)
        if (index < shown.size() && index < limit) kept.emplace(index, &shown[index]);
    if (kept.empty()) {
        if (next.size() > limit) next.resize(limit);
        return next;
    }
    const auto isKept = [&](const Suggestion& row) {
        return std::any_of(kept.begin(), kept.end(), [&](const auto& entry) { return Same(*entry.second, row); });
    };
    // Its newer title or label is welcome; its place is what holds.
    std::vector<Suggestion> others, rows;
    std::map<size_t, Suggestion> fresh;
    for (auto& row : next) {
        const auto entry = std::find_if(kept.begin(), kept.end(), [&](const auto& entry) { return Same(*entry.second, row); });
        if (entry == kept.end()) others.push_back(std::move(row));
        else fresh.emplace(entry->first, std::move(row));
    }
    // Too few new rows to reach a held one: older ones fill the gap.
    const size_t needed = kept.rbegin()->first + 1 - kept.size();
    for (const auto& row : shown) {
        if (others.size() >= needed) break;
        if (!isKept(row) && std::none_of(others.begin(), others.end(), [&](const auto& other) { return Same(other, row); })) others.push_back(row);
    }
    auto other = others.begin();
    while (rows.size() < limit) {
        if (const auto entry = kept.find(rows.size()); entry != kept.end()) {
            const auto newer = fresh.find(entry->first);
            rows.push_back(newer != fresh.end() ? newer->second : *entry->second);
        } else if (other != others.end()) rows.push_back(std::move(*other++));
        else break;
    }
    return rows;
}

namespace {
bool SamePlace(const std::string& a, const std::string& b)
{
    return a == b || (!a.empty() && !b.empty() && Page(a) == Page(b));
}

// A word of the name begins with the text ("site" in "Forget This Site").
bool NameBegins(std::string_view name, std::string_view typed)
{
    for (size_t at = 0; at < name.size(); ++at) {
        if (at && name[at - 1] != ' ') continue;
        if (name.size() - at >= typed.size() && Lower(name.substr(at, typed.size())) == typed) return true;
    }
    return false;
}
}

std::vector<AddressRow> AddressRows(AddressListParts parts)
{
    using What = AddressRow::What;
    using Kind = Suggestion::Kind;
    std::vector<AddressRow> rows;
    const auto typed = Trim(parts.typed);
    if (typed.empty()) return rows;
    auto& pages = parts.matches.pages;
    auto& commands = parts.commands;
    const auto take = [&](std::vector<Suggestion>& from, What what, auto wanted) {
        const auto found = std::find_if(from.begin(), from.end(), wanted);
        if (found == from.end()) return false;
        rows.push_back({ what, std::move(*found) });
        from.erase(found);
        return true;
    };
    const auto go = [&](const std::string& url) {
        // The page itself, with its title, if it is one of those found.
        const auto known = std::find_if(pages.begin(), pages.end(), [&](const auto& page) { return !page.tabID && page.kind != Kind::Search && SamePlace(page.url, url); });
        Suggestion row { url, known == pages.end() ? std::string() : known->title, known == pages.end() ? Kind::Site : known->kind };
        rows.push_back({ What::Go, std::move(row) });
    };
    const Suggestion search { {}, typed, Kind::Search };

    // 1. Enter.
    bool searches = false;
    if (parts.keyword) rows.push_back({ What::Keyword, *parts.keyword });
    else if (take(pages, What::Page, [](const auto& row) { return row.tabID && row.preferred; })) { }
    else if (!parts.matches.fill.Empty()) go(parts.matches.fill.url);
    else if (take(commands, What::Command, [](const auto& row) { return row.kind == Kind::Calculator; })) { }
    else if (take(commands, What::Command, [](const auto& row) { return row.preferred; })) { }
    else if (!parts.address.bang.empty()) rows.push_back({ What::Bang, { parts.address.url, parts.address.bang, Kind::Search } , parts.provider });
    else if (parts.address.search) {
        rows.push_back({ What::Search, search, parts.provider });
        // "word terms" of an engine with a word of its own.
        if (const auto& terms = parts.address.terms; !terms.empty())
            for (auto& engine : SearchEngines())
                if (parts.address.url == engine.URL(terms) && parts.address.url != parts.provider.URL(terms)) {
                    rows.back().item.title = terms;
                    rows.back().engine = std::move(engine);
                    break;
                }
        searches = rows.back().engine.id == parts.provider.id;
    } else if (parts.address.error.empty() && !parts.address.url.empty()) go(parts.address.url);
    if (!rows.empty()) rows.front().enter = true;
    // The field was completed: the search for what was typed is next.
    if (!parts.keyword && !parts.matches.fill.Empty() && !rows.empty()) {
        rows.push_back({ What::Search, search, parts.provider });
        searches = true;
    }
    for (auto& bang : parts.bangs) rows.push_back({ What::BangHint, std::move(bang) });

    const auto first = rows.empty() || rows.front().what == What::Command || rows.front().item.tabID ? std::string() : rows.front().item.url;
    std::vector<Suggestion> places, suggested;
    for (auto& row : pages) {
        if (row.kind == Kind::Search) {
            if (Lower(row.title) != Lower(typed)) suggested.push_back(std::move(row));
        } else if (row.tabID || first.empty() || !SamePlace(row.url, first)) places.push_back(std::move(row));
    }
    const auto lower = Lower(typed);
    const auto begins = [&](const Suggestion& row) {
        return Lower(ShortAddress(row.url)).starts_with(lower) || Lower(row.url).starts_with(lower) || Lower(row.title).starts_with(lower);
    };
    // The first row can be such a page as well.
    const bool pageBegins = std::any_of(places.begin(), places.end(), begins)
        || (!rows.empty() && rows.front().what == What::Go && begins(rows.front().item)) || (!rows.empty() && rows.front().item.tabID && begins(rows.front().item));
    const auto addCommands = [&](bool early) {
        for (auto& row : commands) {
            if (row.title.empty() || (early && (pageBegins || lower.size() < 3 || !NameBegins(row.title, lower)))) continue;
            rows.push_back({ What::Command, std::move(row) });
            row.title.clear();
        }
    };

    // 5. is counted first: the pages leave it room.
    std::vector<AddressRow> last;
    if (!parts.siteSearch.empty()) last.push_back({ What::SiteSearch, { {}, parts.siteSearch, Kind::Search } });
    if (!searches && !parts.keyword) last.push_back({ What::Search, search, parts.provider });
    for (auto& engine : parts.engines)
        if (engine.id != parts.provider.id) last.push_back({ What::Engine, search, std::move(engine) });

    addCommands(true);
    const auto left = size_t(std::count_if(commands.begin(), commands.end(), [](const auto& row) { return !row.title.empty(); }));
    const auto rest = rows.size() + suggested.size() + left + last.size();
    const auto room = std::max<size_t>(4, parts.limit > rest ? parts.limit - rest : 0);
    if (places.size() > room) places.resize(room);
    for (auto& row : places) rows.push_back({ What::Page, std::move(row) });
    for (auto& row : suggested) rows.push_back({ What::Suggested, std::move(row), parts.provider });
    addCommands(false);
    for (auto& row : last) rows.push_back(std::move(row));
    return rows;
}

size_t LateSearchPlace(const std::vector<AddressRow>& rows, int held)
{
    size_t place = std::min<size_t>(1, rows.size());
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows[i].what == AddressRow::What::Page || rows[i].what == AddressRow::What::Suggested || rows[i].what == AddressRow::What::BangHint) place = i + 1;
    return held >= 0 && size_t(held) >= place ? rows.size() : place;
}
}
