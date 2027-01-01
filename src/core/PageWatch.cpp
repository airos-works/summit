#include "PageWatch.h"
#include "Address.h"
#include "FileLock.h"
#include "NetworkSettings.h"
#include "OwnConnections.h"
#include "PrivacyStats.h"
#include "SiteForgetting.h"
#include "SpaceLock.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <random>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace summit::pagewatch {
namespace {
constexpr int64_t kHour = 3600, kClaimTime = 5 * 60, kLongest = 7 * 24 * kHour;
constexpr size_t kMaxTold = 8000, kMaxWords = 200, kMaxFile = 512 * 1024, kMaxValue = 1024 * 1024;
constexpr const char* kKinds[] = { "change", "appears", "disappears", "below" };

// The one lock of all processes that use these pages. Not in their folder,
// which goes when the history is cleared.
class Lock {
public:
    explicit Lock(const fs::path& pages)
    {
        auto path = pages;
        path += ".lock";
        std::error_code error;
        fs::create_directories(path.parent_path(), error);
        fFile = file::Open(path);
        if (fFile >= 0 && file::Lock(fFile, true) != 0) {
            file::Close(fFile);
            fFile = -1;
        }
    }
    ~Lock() { if (fFile >= 0) file::Close(fFile); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
    explicit operator bool() const { return fFile >= 0; }

private:
    int fFile = -1;
};

std::string Random()
{
    std::random_device device;
    char text[17];
    std::snprintf(text, sizeof text, "%08x%08x", static_cast<unsigned>(device()), static_cast<unsigned>(device()));
    return text;
}

// A name that says it is of the local network; an address is checked as such.
bool LocalHost(std::string host)
{
    if (host.starts_with('[') && host.ends_with(']')) return network::IsLocalAddress(std::string_view(host).substr(1, host.size() - 2));
    if (host.find(':') != std::string::npos || host.empty()) return true;
    if (host.find_first_not_of("0123456789.") == std::string::npos) return network::IsLocalAddress(host);
    if (host.find('.') == std::string::npos) return true;
    for (const char* end : { ".local", ".localhost", ".localdomain", ".lan", ".home", ".internal", ".intranet", ".private", ".corp", ".home.arpa" })
        if (host.ends_with(end)) return true;
    return false;
}

// What WatchScript gave.
struct Seen {
    std::string url, title;
    std::vector<uint64_t> hashes;
    bool has = false, password = false;
    std::optional<double> price;
};
std::optional<Seen> ReadValue(std::string_view value)
{
    if (value.size() > kMaxValue) return std::nullopt;
    auto item = json::parse(value, nullptr, false);
    // Some engines hand a script's string value over as a JSON string.
    if (item.is_string()) item = json::parse(item.get<std::string>(), nullptr, false);
    if (!item.is_object()) return std::nullopt;
    Seen seen;
    if (auto url = item.find("url"); url != item.end() && url->is_string()) seen.url = *url;
    if (auto title = item.find("title"); title != item.end() && title->is_string()) seen.title = DisplayText(title->get<std::string>(), 120);
    const auto flag = [&](const char* name) { auto found = item.find(name); return found != item.end() && found->is_boolean() && found->get<bool>(); };
    seen.has = flag("has");
    seen.password = flag("password");
    if (auto price = item.find("price"); price != item.end()) {
        if (price->is_number()) seen.price = price->get<double>();
        else if (price->is_string()) seen.price = ParseAmount(price->get<std::string>());
    }
    if (auto hashes = item.find("hashes"); hashes != item.end() && hashes->is_array())
        for (const auto& hash : *hashes) {
            if (!hash.is_number_unsigned() || seen.hashes.size() >= sincelastvisit::Store::kMaxHashes) continue;
            seen.hashes.push_back(hash.get<uint64_t>());
        }
    if (seen.url.empty()) return std::nullopt;
    return seen;
}

bool Holds(const Condition& condition, const Seen& seen)
{
    switch (condition.kind) {
        case Kind::Appears: return seen.has;
        case Kind::Disappears: return !seen.has;
        case Kind::Below: return seen.price && *seen.price < condition.amount;
        case Kind::Change: break;
    }
    return false;
}

// The fingerprints that the tracked page lacks and nobody was told of; they
// count as told then.
bool AddNew(Watch& watch, const std::vector<uint64_t>& hashes, const std::vector<uint32_t>& fresh)
{
    bool added = false;
    for (const auto at : fresh)
        if (at < hashes.size() && std::find(watch.told.begin(), watch.told.end(), hashes[at]) == watch.told.end()) {
            watch.told.push_back(hashes[at]);
            added = true;
        }
    if (watch.told.size() > kMaxTold) watch.told.erase(watch.told.begin(), watch.told.end() - kMaxTold);
    return added;
}

// A page of the same site to sign in, by its address.
bool SignInAddress(const std::string& url)
{
    std::string path(url);
    std::transform(path.begin(), path.end(), path.begin(), [](unsigned char c) { return std::tolower(c); });
    const auto start = path.find('/', path.find("://") + 3);
    path = start == std::string::npos ? std::string() : path.substr(start, path.find('?') - start);
    std::replace(path.begin(), path.end(), '.', '/');
    path += '/';
    for (const char* part : { "/login/", "/signin/", "/sign-in/", "/sign_in/", "/logon/", "/log-in/", "/sso/" })
        if (path.find(part) != std::string::npos) return true;
    return false;
}

json ToJson(const Watch& watch)
{
    return { { "version", 1 }, { "key", watch.key }, { "container", watch.container }, { "space", watch.space }, { "hours", watch.hours },
        { "kind", kKinds[int(watch.condition.kind)] }, { "words", watch.condition.words }, { "amount", watch.condition.amount },
        { "checked", watch.checked }, { "failures", watch.failures }, { "result", watch.result }, { "tried", watch.tried },
        { "claimed", watch.claimed }, { "claim", watch.claim }, { "met", watch.met }, { "password", watch.password }, { "told", watch.told } };
}

std::optional<Watch> FromJson(const json& item)
{
    try {
        if (!item.is_object() || item.at("version") != 1) return std::nullopt;
        Watch watch;
        watch.key = item.at("key");
        watch.container = item.at("container");
        watch.space = item.at("space");
        watch.hours = item.at("hours");
        const auto kind = std::find(std::begin(kKinds), std::end(kKinds), item.at("kind").get<std::string>());
        watch.condition = { Kind(kind - std::begin(kKinds)), item.at("words"), item.at("amount") };
        watch.checked = item.at("checked");
        watch.failures = std::clamp<int>(item.at("failures"), 0, 1000);
        watch.result = item.at("result");
        watch.tried = item.at("tried");
        watch.claimed = item.at("claimed");
        watch.claim = item.at("claim");
        watch.met = item.at("met");
        watch.password = item.at("password");
        watch.told = item.at("told").get<std::vector<uint64_t>>();
        if (kind == std::end(kKinds) || std::find(std::begin(kHours), std::end(kHours), watch.hours) == std::end(kHours)
            || LocalHost(sincelastvisit::KeyHost(watch.key))) return std::nullopt;
        return watch;
    } catch (const json::exception&) {
        return std::nullopt;
    }
}
}

std::optional<double> ParseAmount(std::string_view text)
{
    // From the first digit to the last, with what stands between them.
    const auto first = text.find_first_of("0123456789");
    if (first == text.npos) return std::nullopt;
    std::string number;
    size_t at = first;
    while (at < text.size()) {
        const char c = text[at];
        if ((c >= '0' && c <= '9') || c == '.' || c == ',') number += c;
        // Spaces (also the narrow and no-break ones) and ' group digits.
        else if (c == ' ' || c == '\'') { }
        else if (text.substr(at).starts_with("\xc2\xa0")) ++at;
        else if (text.substr(at).starts_with("\xe2\x80\xaf") || text.substr(at).starts_with("\xe2\x80\x99") || text.substr(at).starts_with("\xe2\x80\x89")) at += 2;
        else break;
        ++at;
    }
    while (!number.empty() && (number.back() == '.' || number.back() == ',')) number.pop_back();
    if (number.size() > 20) return std::nullopt;
    const auto last = number.find_last_of(".,");
    if (last != number.npos) {
        const char mark = number[last];
        const auto digits = number.size() - last - 1;
        const bool other = number.find(mark == '.' ? ',' : '.') != number.npos;
        const bool several = number.find(mark) != last;
        // "1,299" and "1.299.000" group digits, "12.5" and "1,299.95" don't.
        const bool decimal = !several && (other || digits != 3 || number[0] == '0');
        std::string plain;
        for (size_t i = 0; i < number.size(); ++i) {
            if (number[i] != '.' && number[i] != ',') plain += number[i];
            else if (i == last && decimal) plain += '.';
        }
        number = plain;
    }
    // Not strtod, which goes by the locale.
    double value = 0, unit = 1;
    bool fraction = false;
    for (const char c : number) {
        if (c == '.') { fraction = true; continue; }
        value = value * 10 + (c - '0');
        if (fraction) unit *= 10;
    }
    return value / unit;
}

bool CanWatch(const SinceLastVisitPreferences& preferences, const std::string& pageURL, bool unrecorded)
{
    if (!sincelastvisit::CanTrack(preferences, pageURL, unrecorded) || LocalHost(sincelastvisit::KeyHost(sincelastvisit::PageKey(pageURL)))) return false;
    const auto fragment = pageURL.find('#');
    return fragment == std::string::npos || (!pageURL.substr(fragment).starts_with("#/") && !pageURL.substr(fragment).starts_with("#!"));
}

std::string WatchScript(const Condition& condition)
{
    const bool words = condition.kind == Kind::Appears || condition.kind == Kind::Disappears;
    return std::string("(() => {\nconst seen = JSON.parse(") + sincelastvisit::TrackScript() + ");\nconst words = "
        + (words ? json(condition.words).dump(-1, ' ', true, json::error_handler_t::replace) : "''") + ", priced = " + (condition.kind == Kind::Below ? "true" : "false") + ";\n"
        + R"js(
const shown = element => element.getClientRects().length > 0;
seen.title = document.title.slice(0, 500);
seen.password = Array.from(document.querySelectorAll('input[type=password]')).some(shown);
const plain = text => text.normalize('NFKC').toLowerCase().replace(/\s+/g, ' ').trim();
if (words) seen.has = plain(document.body ? document.body.innerText : '').includes(plain(words));
if (priced) seen.price = (() => {
  // What the page says for machines; a point is a decimal point there.
  const number = value => {
    const text = String(value).trim();
    return /^\d+(\.\d+)?$/.test(text) ? Number(text) : null;
  };
  const offer = (value, depth) => {
    if (!value || typeof value !== 'object' || depth > 6) return null;
    if (Array.isArray(value)) {
      for (const item of value.slice(0, 50)) { const found = offer(item, depth + 1); if (found !== null) return found; }
      return null;
    }
    if (/Offer/.test(String(value['@type']))) {
      const found = number(value.price ?? value.lowPrice ?? '');
      if (found !== null) return found;
    }
    for (const name of ['offers', '@graph', 'mainEntity', 'hasVariant']) { const found = offer(value[name], depth + 1); if (found !== null) return found; }
    return null;
  };
  for (const script of document.querySelectorAll('script[type="application/ld+json"]')) {
    try { const found = offer(JSON.parse(script.textContent), 0); if (found !== null) return found; } catch {}
  }
  for (const element of document.querySelectorAll('meta[property="product:price:amount"],meta[property="og:price:amount"],[itemprop=price][content]')) {
    const found = number(element.content ?? element.getAttribute('content'));
    if (found !== null) return found;
  }
  // Else the largest price in sight that is not struck out.
  const amount = /(?:[€$£¥₹₩₺₽₴₫฿]|\b(?:EUR|USD|GBP|CHF|JPY|CAD|AUD|PLN|SEK|NOK|DKK|CZK|HUF|INR|BRL)\b|R\$)\s?\d[\d.,'’\u00a0\u202f\u2009 ]*|\d[\d.,'’\u00a0\u202f\u2009 ]*\s?(?:[€$£¥₹₩₺₽₴₫฿]|zł|kr\b|Kč|Ft\b|lei\b|(?:EUR|USD|GBP|CHF|JPY|CAD|AUD|PLN|SEK|NOK|DKK|CZK|HUF|INR|BRL)\b)/;
  let best = null, size = 0, looked = 0;
  for (const element of document.body ? document.body.querySelectorAll('*') : []) {
    if (++looked > 50000) break;
    if (element.childElementCount > 6 || element.textContent.length > 60) continue;
    const found = amount.exec(element.textContent);
    if (!found || !shown(element)) continue;
    let struck = false;
    for (let at = element, up = 0; at && up < 4; at = at.parentElement, ++up) struck ||= getComputedStyle(at).textDecorationLine.includes('line-through');
    const points = parseFloat(getComputedStyle(element).fontSize);
    if (!struck && points > size) { best = found[0]; size = points; }
  }
  return best;
})();
return JSON.stringify(seen);
})())js";
}

int64_t DueAt(const Watch& watch)
{
    auto wait = watch.hours * kHour;
    for (int i = 0; i < std::min(watch.failures, 8); ++i) wait = std::min(wait * 2, kLongest);
    return std::max(watch.checked + wait, watch.tried + kHour);
}

Watches::Watches(sincelastvisit::Store& pages) : fPages(pages) {}

fs::path Watches::File(const std::string& key) const { return sincelastvisit::WatchFile(fPages.Directory(), key); }

// With the lock held.
std::vector<Watch> Watches::Read() const
{
    std::vector<Watch> watches;
    std::error_code error;
    for (fs::directory_iterator it(fPages.Directory() / "watch", error), end; !error && it != end; it.increment(error)) {
        const auto path = it->path();
        std::optional<Watch> watch;
        if (std::error_code odd; path.extension() == ".json" && fs::file_size(path, odd) <= kMaxFile && !odd) {
            std::ifstream file(path, std::ios::binary);
            watch = FromJson(json::parse(file, nullptr, false));
        }
        std::error_code tracked;
        if (watch && File(watch->key) == path && fs::exists(sincelastvisit::PageFile(fPages.Directory(), watch->key), tracked)) {
            watches.push_back(std::move(*watch));
            continue;
        }
        // Its page isn't tracked any more, or this is no watch.
        std::error_code removal;
        fs::remove(path, removal);
    }
    std::sort(watches.begin(), watches.end(), [](const Watch& a, const Watch& b) { return a.key < b.key; });
    return watches;
}

bool Watches::Write(const Watch& watch) const
{
    const auto path = File(watch.key);
    std::error_code error;
    fs::create_directories(path.parent_path(), error);
    auto temporary = path;
    temporary += ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << ToJson(watch).dump(-1, ' ', false, json::error_handler_t::replace);
        file.close();
        if (!file) return false;
    }
    fs::permissions(temporary, fs::perms::owner_read | fs::perms::owner_write, error);
    fs::rename(temporary, path, error);
    return !error;
}

// As the file has it now, if it is still this starter's to check.
std::optional<Watch> Watches::Current(const Watch& taken) const
{
    for (auto& watch : Read())
        if (watch.key == taken.key && !taken.claim.empty() && watch.claim == taken.claim) return watch;
    return std::nullopt;
}

Started Watches::Start(const SinceLastVisitPreferences& preferences, const std::string& pageURL, uint32_t container, const std::string& space, int hours,
    const Condition& wanted, std::string_view value, int64_t now, bool unrecorded)
{
    const auto seen = ReadValue(value);
    if (!CanWatch(preferences, pageURL, unrecorded) || !seen || std::find(std::begin(kHours), std::end(kHours), hours) == std::end(kHours)) return Started::No;
    Watch watch;
    const auto page = sincelastvisit::PageKey(pageURL);
    if (sincelastvisit::PageKey(seen->url) != page) return Started::No;
    watch.key = sincelastvisit::StoreKey(sincelastvisit::ContainerPartition(container), page);
    watch.container = container;
    watch.space = space;
    watch.hours = hours;
    watch.condition.kind = wanted.kind;
    if (wanted.kind == Kind::Appears || wanted.kind == Kind::Disappears) {
        watch.condition.words = Trim(wanted.words);
        if (watch.condition.words.empty() || watch.condition.words.size() > kMaxWords) return Started::No;
    } else if (wanted.kind == Kind::Below) {
        watch.condition.amount = wanted.amount;
        if (!(wanted.amount > 0) || !std::isfinite(wanted.amount)) return Started::No;
        if (!seen->price) return Started::NoPrice;
    }
    watch.checked = watch.tried = now;
    watch.password = seen->password;
    watch.met = Holds(watch.condition, *seen);

    std::lock_guard guard(fMutex);
    Lock lock(fPages.Directory());
    if (!lock) return Started::No;
    const auto known = Read();
    if (known.size() >= kMaxWatches && std::none_of(known.begin(), known.end(), [&](const auto& other) { return other.key == watch.key; })) return Started::No;
    if (!fPages.Tracked(watch.key) && !fPages.Track(watch.key, seen->hashes, now * 1000)) return Started::No;
    // A page that is tracked already can have changes: they are seen now.
    AddNew(watch, seen->hashes, fPages.Record(watch.key, seen->hashes, false, now * 1000).fresh);
    return !Write(watch) ? Started::No : watch.met ? Started::AlreadySo : Started::Yes;
}

bool Watches::Stop(const std::string& key)
{
    std::lock_guard guard(fMutex);
    Lock lock(fPages.Directory());
    std::error_code error;
    return fs::remove(File(key), error);
}

std::optional<Watch> Watches::Find(const std::string& pageURL, uint32_t container) const
{
    const auto key = sincelastvisit::StoreKey(sincelastvisit::ContainerPartition(container), sincelastvisit::PageKey(pageURL));
    for (auto& watch : List())
        if (watch.key == key) return watch;
    return std::nullopt;
}

std::vector<Watch> Watches::List() const
{
    std::lock_guard guard(fMutex);
    // Without a watched page this makes no file.
    std::error_code error;
    if (!fs::exists(fPages.Directory() / "watch", error)) return {};
    Lock lock(fPages.Directory());
    return lock ? Read() : std::vector<Watch>();
}

int64_t Watches::NextDue() const
{
    int64_t next = 0;
    for (const auto& watch : List())
        if (const auto due = DueAt(watch); !next || due < next) next = due;
    return next;
}

std::optional<Watch> Watches::Take(int64_t now, const Around& around)
{
    if (!around.preferences.enabled || around.metered || around.saving || !OwnConnectionAllowed(kConnection) || ScheduledConnectionsWait()) return std::nullopt;
    std::lock_guard guard(fMutex);
    std::error_code error;
    if (!fs::exists(fPages.Directory() / "watch", error)) return std::nullopt;
    Lock lock(fPages.Directory());
    if (!lock) return std::nullopt;
    std::optional<Watch> due;
    for (auto& watch : Read()) {
        if (watch.container && around.hasContainer && !around.hasContainer(watch.container)) {
            fs::remove(File(watch.key), error);
            continue;
        }
        // Somebody checks a page now. Not for ever: it can have crashed.
        if (!watch.claim.empty() && now >= watch.claimed && now - watch.claimed < kClaimTime) return std::nullopt;
        // After the clock was set back.
        if (watch.tried > now) watch.tried = now;
        if (watch.checked > now) watch.checked = now;
        if (DueAt(watch) <= now && (!due || DueAt(watch) < DueAt(*due))) due = std::move(watch);
    }
    if (!due) return std::nullopt;
    due->claim = Random();
    due->claimed = due->tried = now;
    if (!Write(*due)) return std::nullopt;
    return due;
}

void Watches::Interrupted(const Watch& taken)
{
    std::lock_guard guard(fMutex);
    Lock lock(fPages.Directory());
    if (!lock) return;
    if (auto watch = Current(taken)) {
        watch->claim.clear();
        Write(*watch);
    }
}

std::optional<News> Watches::Finish(const Watch& taken, const Answer& answer, int64_t now)
{
    std::lock_guard guard(fMutex);
    Lock lock(fPages.Directory());
    if (!lock) return std::nullopt;
    auto watch = Current(taken);
    if (!watch) return std::nullopt;
    watch->claim.clear();
    watch->checked = now;
    const auto seen = ReadValue(answer.value);
    const auto host = [](const std::string& url) { return sincelastvisit::KeyHost(sincelastvisit::PageKey(url)); };
    std::string wrong;
    if (!answer.loaded || answer.status >= 400 || !seen || seen->hashes.empty()) wrong = "failed";
    else if (LocalHost(host(seen->url)) || RegistrableDomain(host(seen->url)) != RegistrableDomain(host(watch->Address()))) wrong = "moved";
    else if ((seen->password && !watch->password) || (SignInAddress(seen->url) && !SignInAddress(watch->Address()))) wrong = "sign-in";
    else if (watch->condition.kind == Kind::Below && !seen->price) wrong = "no-price";
    std::optional<News> news;
    if (!wrong.empty()) {
        watch->result = wrong;
        if (++watch->failures == kFailuresToTell) news = News { News::What::Failing, *watch, {} };
    } else {
        watch->failures = 0;
        const bool changed = AddNew(*watch, seen->hashes, fPages.Record(watch->key, seen->hashes, false, now * 1000).fresh);
        const bool met = Holds(watch->condition, *seen);
        const bool tell = watch->condition.kind == Kind::Change ? changed : met && !watch->met;
        watch->met = met;
        watch->result = watch->condition.kind == Kind::Change ? (changed ? "changed" : "same") : met ? "met" : "not-met";
        if (tell) news = News { watch->condition.kind == Kind::Change ? News::What::Changed : News::What::Met, *watch, seen->title };
    }
    // What can't be kept as told isn't told: it would be told again and again.
    if (!Write(*watch)) return std::nullopt;
    return news;
}

bool MayShow(const Profile& profile, const Watch& watch) { return spacelock::MayShow(profile, watch.space, true); }

std::string HoursLabel(int hours)
{
    return hours == 1 ? "Every hour" : hours == 24 ? "Every day" : hours == 7 * 24 ? "Every week" : "Every " + std::to_string(hours) + " hours";
}

static std::string AmountText(double amount)
{
    char text[40];
    std::snprintf(text, sizeof text, "%.2f", amount);
    for (char* c = text; *c; ++c) if (*c == ',') *c = '.';
    std::string result(text);
    if (result.ends_with(".00")) result.resize(result.size() - 3);
    return result;
}

std::string ConditionLabel(const Condition& condition)
{
    switch (condition.kind) {
        case Kind::Appears: return "When “" + condition.words + "” appears";
        case Kind::Disappears: return "When “" + condition.words + "” disappears";
        case Kind::Below: return "When the price is below " + AmountText(condition.amount);
        case Kind::Change: break;
    }
    return "When anything changes";
}

std::string ResultText(const Watch& watch)
{
    const auto& result = watch.result;
    return result.empty() ? "Not checked yet" : result == "same" ? "No change" : result == "changed" ? "Changed" : result == "met" ? "It is so"
        : result == "not-met" ? "Not yet" : result == "sign-in" ? "The site asks to sign in" : result == "moved" ? "The address leads to another site"
        : result == "no-price" ? "No price found" : "The page didn’t load";
}

NoticeText Notice(const Profile& profile, const News& news)
{
    const bool failing = news.what == News::What::Failing;
    if (!MayShow(profile, news.watch))
        return { failing ? "Summit can’t check a page that you watch" : "A page that you watch has changed", "Unlock its space to see which.", true };
    const auto host = sincelastvisit::KeyHost(news.watch.key);
    if (failing) return { "Summit can’t check " + host, ResultText(news.watch) + ", " + std::to_string(news.watch.failures) + " times in a row." };
    const auto page = news.title.empty() ? news.watch.Address() : news.title;
    const auto& condition = news.watch.condition;
    switch (condition.kind) {
        case Kind::Appears: return { "“" + condition.words + "” is on " + host, page };
        case Kind::Disappears: return { "“" + condition.words + "” is no longer on " + host, page };
        case Kind::Below: return { "The price on " + host + " is below " + AmountText(condition.amount), page };
        case Kind::Change: break;
    }
    return { host + " has changed", page };
}
}
