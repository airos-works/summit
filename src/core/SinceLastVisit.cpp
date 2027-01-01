#include "SinceLastVisit.h"
#include "LinkPrivacy.h"
#include "Protocol.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <iterator>
#include <limits>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <system_error>

namespace summit::sincelastvisit {
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {
// Campaign and click parameters: the same page with or without them.
const std::vector<std::string>& CampaignParameters()
{
    static const std::vector<std::string> names = { "utm_*", "fbclid", "gclid", "dclid", "gbraid", "wbraid", "msclkid", "mc_cid",
        "mc_eid", "_ga", "_gl", "igshid", "yclid", "twclid", "ttclid", "li_fat_id", "mkt_tok", "_hsenc", "_hsmi", "oly_anon_id",
        "oly_enc_id", "vero_id", "rb_clickid", "s_cid" };
    return names;
}

std::string Lower(std::string_view text)
{
    std::string lower(text);
    for (auto& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return lower;
}

uint64_t Fnv1a(std::string_view text)
{
    uint64_t hash = 0xcbf29ce484222325ull;
    for (unsigned char c : text) { hash ^= c; hash *= 0x100000001b3ull; }
    return hash;
}

// SLV1 files (the first version) were kept for every page visited: they are
// removed when the folder is read.
constexpr char kMagic[4] = { 'S', 'L', 'V', '2' };
constexpr uint64_t kHashMask = (uint64_t(1) << 53) - 1;
constexpr size_t kMaxKey = 2048;

void Put64(std::string& out, uint64_t value)
{
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<char>((value >> (8 * i)) & 0xff));
}
void Put32(std::string& out, uint32_t value)
{
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>((value >> (8 * i)) & 0xff));
}
uint64_t Get64(const unsigned char* data)
{
    uint64_t value = 0;
    for (int i = 0; i < 8; ++i) value |= uint64_t(data[i]) << (8 * i);
    return value;
}
uint32_t Get32(const unsigned char* data)
{
    uint32_t value = 0;
    for (int i = 0; i < 4; ++i) value |= uint32_t(data[i]) << (8 * i);
    return value;
}
// magic, base time, last time, key length, base count.
constexpr size_t kHeader = 4 + 8 + 8 + 4 + 4;

// The hashes a message carries: whole numbers in 0..2^53, at most
// Store::kMaxHashes * 2 of them.
std::vector<uint64_t> HashesOf(const json& message)
{
    std::vector<uint64_t> hashes;
    auto list = message.find("hashes");
    if (list == message.end() || !list->is_array()) return hashes;
    hashes.reserve(std::min<size_t>(list->size(), Store::kMaxHashes * 2));
    for (const auto& value : *list) {
        if (hashes.size() >= Store::kMaxHashes * 2) break;
        if (value.is_number_unsigned()) hashes.push_back(value.get<uint64_t>() & kHashMask);
        else if (value.is_number_integer() && value.get<int64_t>() >= 0) hashes.push_back(uint64_t(value.get<int64_t>()) & kHashMask);
        else if (value.is_number_float() && value.get<double>() >= 0 && value.get<double>() < 9007199254740992.0)
            hashes.push_back(uint64_t(value.get<double>()) & kHashMask);
        else hashes.push_back(0);
    }
    return hashes;
}

std::vector<uint64_t> Unique(std::vector<uint64_t> hashes)
{
    std::sort(hashes.begin(), hashes.end());
    hashes.erase(std::unique(hashes.begin(), hashes.end()), hashes.end());
    if (hashes.size() > Store::kMaxHashes) hashes.resize(Store::kMaxHashes);
    return hashes;
}
} // namespace

std::string KeepLabel(int days)
{
    if (days <= 0) return "Never";
    if (days == 7) return "1 week";
    if (days == 365) return "1 year";
    if (days % 30 == 0) return std::to_string(days / 30) + (days == 30 ? " month" : " months");
    return std::to_string(days) + " days";
}

int64_t Now()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string PageKey(std::string_view url)
{
    if (url.size() > kMaxKey * 2) return {};
    const auto colon = url.find("://");
    if (colon == std::string_view::npos) return {};
    const std::string scheme = Lower(url.substr(0, colon));
    if (scheme != "http" && scheme != "https") return {};
    std::string_view rest = url.substr(colon + 3);
    if (const auto hash = rest.find('#'); hash != std::string_view::npos) rest = rest.substr(0, hash);
    const auto end = rest.find_first_of("/?");
    std::string_view authority = rest.substr(0, end);
    std::string_view tail = end == std::string_view::npos ? std::string_view() : rest.substr(end);
    if (authority.empty() || authority.find('@') != std::string_view::npos) return {};
    std::string host = Lower(authority);
    // A default port names the same page.
    if (scheme == "http" && host.size() > 3 && host.ends_with(":80")) host.resize(host.size() - 3);
    if (scheme == "https" && host.size() > 4 && host.ends_with(":443")) host.resize(host.size() - 4);
    if (host.ends_with(".")) host.pop_back();
    for (char c : host)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == ':' || c == '[' || c == ']' || c == '_'))
            return {};
    std::string key = scheme + "://" + host + (tail.empty() || tail.front() == '?' ? "/" : "") + std::string(tail);
    linkprivacy::RemoveParameters(key, CampaignParameters());
    if (key.ends_with("?")) key.pop_back();
    if (key.size() > kMaxKey) return {};
    return key;
}

std::string KeyHost(std::string_view key)
{
    const auto colon = key.find("://");
    if (colon == std::string_view::npos) return {};
    auto host = key.substr(colon + 3);
    host = host.substr(0, host.find('/'));
    if (!host.empty() && host.front() == '[') return std::string(host.substr(0, host.find(']') + 1));
    return std::string(host.substr(0, host.find(':')));
}

std::string StoreKey(std::string_view partition, const std::string& pageKey)
{
    if (partition.empty() || pageKey.empty()) return pageKey;
    return std::string(partition) + " " + pageKey;
}

std::string_view KeyPage(std::string_view key)
{
    if (key.starts_with("http")) return key;
    const auto space = key.find(' ');
    return space == std::string_view::npos ? key : key.substr(space + 1);
}

std::string ContainerPartition(uint64_t container)
{
    return container ? "container-" + std::to_string(container) : std::string();
}

Store::Store(fs::path directory)
    : fDirectory(std::move(directory))
{
}

static std::string FileName(const std::string& key)
{
    char name[17];
    std::snprintf(name, sizeof name, "%016llx", static_cast<unsigned long long>(Fnv1a(key)));
    return name;
}

fs::path PageFile(const fs::path& directory, const std::string& key)
{
    const auto name = FileName(key);
    return directory / name.substr(0, 2) / (name + ".slv");
}

fs::path WatchFile(const fs::path& directory, const std::string& key) { return directory / "watch" / (FileName(key) + ".json"); }

fs::path Store::PathOf(const std::string& key) const { return PageFile(fDirectory, key); }

bool Store::Read(const fs::path& path, Entry& entry, bool headerOnly) const
{
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    unsigned char header[kHeader];
    if (!file.read(reinterpret_cast<char*>(header), kHeader) || !std::equal(kMagic, kMagic + 4, reinterpret_cast<const char*>(header)))
        return false;
    entry.baseTime = static_cast<int64_t>(Get64(header + 4));
    entry.lastTime = static_cast<int64_t>(Get64(header + 12));
    const uint32_t keyLength = Get32(header + 20), baseCount = Get32(header + 24);
    if (keyLength == 0 || keyLength > kMaxKey || baseCount > kMaxHashes) return false;
    entry.key.resize(keyLength);
    if (!file.read(entry.key.data(), keyLength)) return false;
    if (headerOnly) return true;
    std::string data(baseCount * size_t(8), '\0');
    if (!file.read(data.data(), static_cast<std::streamsize>(data.size()))) return false;
    const auto* bytes = reinterpret_cast<const unsigned char*>(data.data());
    entry.base.resize(baseCount);
    for (uint32_t i = 0; i < baseCount; ++i) entry.base[i] = Get64(bytes + 8 * i);
    return true;
}

bool Store::Write(const fs::path& path, const Entry& entry) const
{
    std::string out(kMagic, 4);
    Put64(out, static_cast<uint64_t>(entry.baseTime));
    Put64(out, static_cast<uint64_t>(entry.lastTime));
    Put32(out, static_cast<uint32_t>(entry.key.size()));
    Put32(out, static_cast<uint32_t>(entry.base.size()));
    out += entry.key;
    for (auto hash : entry.base) Put64(out, hash);
    std::error_code error;
    fs::create_directories(path.parent_path(), error);
    auto temporary = path;
    temporary += ".new";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file || !file.write(out.data(), static_cast<std::streamsize>(out.size()))) return false;
    }
    fs::rename(temporary, path, error);
    if (error) fs::remove(temporary, error);
    return !error;
}

void Store::ScanLocked(const std::function<bool(const Entry&)>& remove, size_t* removed) const
{
    fTracked.clear();
    fLoaded = true;
    std::error_code error;
    if (!fs::is_directory(fDirectory, error)) return;
    for (fs::recursive_directory_iterator it(fDirectory, error), end; !error && it != end; it.increment(error)) {
        if (!it->is_regular_file(error)) continue;
        const auto& path = it->path();
        std::error_code removal;
        if (path.extension() == ".new") { fs::remove(path, removal); continue; }
        if (path.extension() != ".slv") continue;
        Entry entry;
        // An unreadable file (or one of the first version's) is no tracked page's.
        if (!Read(path, entry, true) || (remove && remove(entry))) {
            if (fs::remove(path, removal) && removed) ++*removed;
            // Its watch has the address and the words that were typed: not left
            // for the next time the watches are read.
            if (!entry.key.empty()) fs::remove(WatchFile(fDirectory, entry.key), removal);
            continue;
        }
        fTracked.insert(entry.key);
    }
}

void Store::LoadLocked() const
{
    if (!fLoaded) ScanLocked({});
}

void Store::Load() const
{
    std::lock_guard lock(fLock);
    LoadLocked();
}

bool Store::Tracked(const std::string& key) const
{
    if (key.empty()) return false;
    std::lock_guard lock(fLock);
    LoadLocked();
    return fTracked.contains(key);
}

bool Store::Track(const std::string& key, const std::vector<uint64_t>& hashes, int64_t now)
{
    if (key.empty() || key.size() > kMaxKey) return false;
    std::lock_guard lock(fLock);
    LoadLocked();
    const auto base = Unique(hashes);
    // No hashes (a page with no text yet): the next visit's are the base.
    Entry entry { key, base.empty() ? 0 : now, now, base };
    if (!Write(PathOf(key), entry)) return false;
    fTracked.insert(key);
    return true;
}

bool Store::Untrack(const std::string& key)
{
    std::lock_guard lock(fLock);
    LoadLocked();
    std::error_code error;
    const bool removed = fs::remove(PathOf(key), error);
    if (std::error_code none; removed) fs::remove(WatchFile(fDirectory, key), none);
    return fTracked.erase(key) > 0 || removed;
}

Store::Visit Store::Record(const std::string& key, const std::vector<uint64_t>& reported, bool first, int64_t now)
{
    Visit visit;
    if (key.empty() || key.size() > kMaxKey) return visit;
    std::lock_guard lock(fLock);
    LoadLocked();
    if (!fTracked.contains(key)) return visit;
    const auto path = PathOf(key);
    Entry entry;
    if (!Read(path, entry) || entry.key != key) {
        fTracked.erase(key);
        return visit;
    }
    visit.tracked = true;
    if (!entry.baseTime) {
        // Tracked with nothing to compare with: this is it.
        entry.base = Unique(reported);
        entry.baseTime = entry.lastTime = now;
        if (!entry.base.empty()) Write(path, entry);
        return visit;
    }
    if (first) {
        entry.lastTime = now;
        Write(path, entry);
    }
    visit.since = entry.baseTime;
    visit.known = entry.base.size();
    for (size_t i = 0; i < reported.size(); ++i) {
        const auto hash = reported[i] & kHashMask;
        if (!std::binary_search(entry.base.begin(), entry.base.end(), hash)) visit.fresh.push_back(static_cast<uint32_t>(i));
    }
    return visit;
}

bool Store::MarkSeen(const std::string& key, const std::vector<uint64_t>& reported, int64_t now)
{
    if (key.empty() || key.size() > kMaxKey) return false;
    std::lock_guard lock(fLock);
    LoadLocked();
    if (!fTracked.contains(key)) return false;
    Entry entry { key, now, now, Unique(reported) };
    return Write(PathOf(key), entry);
}

std::vector<Store::Page> Store::Pages() const
{
    std::vector<Page> pages;
    std::lock_guard lock(fLock);
    ScanLocked([&](const Entry& entry) {
        pages.push_back({ entry.key, entry.baseTime, entry.lastTime });
        return false;
    });
    std::sort(pages.begin(), pages.end(), [](const Page& a, const Page& b) { return a.lastVisit > b.lastVisit; });
    return pages;
}

template<class Match> size_t Store::ForgetIf(Match match)
{
    std::lock_guard lock(fLock);
    size_t removed = 0;
    ScanLocked([&](const Entry& entry) { return match(entry); }, &removed);
    return removed;
}

void Store::ForgetAll()
{
    std::lock_guard lock(fLock);
    std::error_code error;
    fs::remove_all(fDirectory, error);
    fTracked.clear();
    fLoaded = true;
}

namespace {
// Whether host is site or under it.
bool InSite(const std::string& host, std::string_view site)
{
    return !site.empty() && (host == site || (host.size() > site.size() && host.ends_with(site) && host[host.size() - site.size() - 1] == '.'));
}
} // namespace

size_t Store::ForgetSite(const std::string& site)
{
    if (site.empty()) return 0;
    return ForgetIf([&](const Entry& entry) { return InSite(KeyHost(entry.key), site); });
}

size_t Store::ForgetSiteData(const std::vector<std::string>& sites, int64_t since, const std::vector<std::string>& kept)
{
    auto listed = [](const std::string& host, const std::vector<std::string>& list) {
        return std::any_of(list.begin(), list.end(), [&](const std::string& site) { return InSite(host, site); });
    };
    return ForgetIf([&](const Entry& entry) {
        const auto host = KeyHost(entry.key);
        if (listed(host, kept)) return false;
        if (!sites.empty()) return listed(host, sites);
        return since <= 0 || entry.lastTime >= since || entry.baseTime >= since;
    });
}

size_t Store::ForgetContainer(uint64_t container)
{
    const auto partition = ContainerPartition(container);
    return partition.empty() ? 0 : ForgetIf([&](const Entry& entry) { return entry.key != KeyPage(entry.key) && entry.key == StoreKey(partition, std::string(KeyPage(entry.key))); });
}

std::optional<ContainerList> ReadContainerList(const fs::path& file)
{
    for (const auto* aside : { ".bad", ".unreadable" })
        if (std::error_code error; fs::exists(fs::symlink_status(fs::path(file) += aside, error)) || (error && error != std::errc::no_such_file_or_directory)) return std::nullopt;
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    // Unlike an iterator, << does not throw where reading fails.
    std::ostringstream text;
    if (!(text << in.rdbuf())) return std::nullopt;
    const auto list = json::parse(text.str(), nullptr, false);
    const auto number = [](const json& object, const char* name) -> uint64_t {
        return object.is_object() && object.contains(name) && object[name].is_number_unsigned() ? object[name].get<uint64_t>() : 0;
    };
    ContainerList result;
    result.next = number(list, "next");
    if (number(list, "version") != 1 || !result.next || !list.contains("identities") || !list["identities"].is_array()) return std::nullopt;
    for (const auto& entry : list["identities"]) {
        const auto id = number(entry, "id");
        if (!id) return std::nullopt;
        result.containers.insert(id);
    }
    return result;
}

size_t Store::ForgetGoneContainers(const ContainerList& list)
{
    return ForgetIf([&](const Entry& entry) {
        constexpr std::string_view kPrefix = "container-";
        const std::string_view key = entry.key;
        uint64_t id = 0;
        if (!key.starts_with(kPrefix)) return false;
        const auto* end = key.data() + key.size();
        const auto [after, error] = std::from_chars(key.data() + kPrefix.size(), end, id);
        return error == std::errc() && after != end && *after == ' ' && list.Gone(id);
    });
}

size_t Store::ForgetVisitedBetween(int64_t start, int64_t end)
{
    return ForgetIf([&](const Entry& entry) {
        auto within = [&](int64_t time) { return time && time >= start && time <= end; };
        return within(entry.baseTime) || within(entry.lastTime);
    });
}

size_t Store::ForgetMatching(const std::function<bool(const std::string& key, int64_t lastVisit)>& match)
{
    return ForgetIf([&](const Entry& entry) { return match(std::string(KeyPage(entry.key)), entry.lastTime); });
}

size_t Store::Prune(int64_t now, int keepDays, size_t maxPages)
{
    const int64_t oldest = keepDays > 0 ? now - int64_t(keepDays) * 24 * 60 * 60 * 1000 : std::numeric_limits<int64_t>::min();
    std::vector<std::pair<int64_t, std::string>> kept;
    size_t removed = ForgetIf([&](const Entry& entry) {
        if (std::error_code error; fs::exists(WatchFile(fDirectory, entry.key), error)) return false;
        if (entry.lastTime < oldest) return true;
        kept.emplace_back(entry.lastTime, entry.key);
        return false;
    });
    if (kept.size() > maxPages) {
        std::lock_guard lock(fLock);
        std::sort(kept.begin(), kept.end());
        for (size_t i = 0; i < kept.size() - maxPages; ++i) {
            std::error_code error;
            if (fs::remove(PathOf(kept[i].second), error)) ++removed;
            fTracked.erase(kept[i].second);
        }
    }
    return removed;
}

size_t Store::Count() const
{
    std::lock_guard lock(fLock);
    LoadLocked();
    return fTracked.size();
}

namespace {
// The page a message or a script's result is about: its own address when it
// moved within the tab's origin (a pushState), else the tab's.
std::string PageOf(const std::string& pageURL, const json& message)
{
    std::string url = pageURL;
    if (auto reported = message.find("url"); reported != message.end() && reported->is_string()) {
        const auto candidate = reported->get<std::string>();
        if (!ProtocolOrigin(candidate).empty() && ProtocolOrigin(candidate) == ProtocolOrigin(pageURL)) url = candidate;
    }
    const std::string page = PageKey(url);
    return KeyHost(page).empty() ? std::string() : page;
}
} // namespace

Outcome Handle(Store& store, const SinceLastVisitPreferences& preferences, const std::string& pageURL, std::string_view text,
    int64_t now, bool unrecorded, std::string_view partition)
{
    Outcome outcome { R"({"on":false})" };
    if (unrecorded || !preferences.enabled || text.size() > 512 * 1024) return outcome;
    const auto message = json::parse(text, nullptr, false);
    if (!message.is_object()) return outcome;
    const std::string page = PageOf(pageURL, message);
    if (page.empty()) return outcome;
    const std::string key = StoreKey(partition, page);
    const std::string type = message.value("type", "");
    const auto untracked = json { { "on", true }, { "tracked", false } }.dump();
    if (type == "hello") {
        outcome.reply = json { { "on", true }, { "tracked", store.Tracked(key) }, { "style", preferences.style } }.dump();
        return outcome;
    }
    if (type == "untrack") {
        store.Untrack(key);
        outcome.reply = untracked;
        return outcome;
    }
    // Tracking starts only from the browser's own menus (TrackPage()).
    const auto hashes = HashesOf(message);
    if (type == "seen") {
        outcome.reply = store.MarkSeen(key, hashes, now) ? R"({"on":true,"tracked":true})" : untracked;
        return outcome;
    }
    if (type != "visit") return outcome;
    const auto visit = store.Record(key, hashes, message.value("first", false), now);
    if (!visit.tracked) {
        outcome.reply = untracked;
        return outcome;
    }
    outcome.reply = json { { "on", true }, { "tracked", true }, { "style", preferences.style }, { "since", visit.since },
        { "known", visit.known }, { "fresh", visit.fresh } }.dump();
    return outcome;
}

bool CanTrack(const SinceLastVisitPreferences& preferences, const std::string& pageURL, bool unrecorded)
{
    return preferences.enabled && !unrecorded && !KeyHost(PageKey(pageURL)).empty();
}

bool IsTracked(const Store& store, const std::string& pageURL, std::string_view partition)
{
    const auto page = PageKey(pageURL);
    return !page.empty() && store.Tracked(StoreKey(partition, page));
}

bool TrackPage(Store& store, const SinceLastVisitPreferences& preferences, const std::string& pageURL, std::string_view result,
    int64_t now, bool unrecorded, std::string_view partition)
{
    if (!CanTrack(preferences, pageURL, unrecorded) || result.size() > 1024 * 1024) return false;
    auto value = json::parse(result, nullptr, false);
    // Some engines hand a script's string value over as a JSON string.
    if (value.is_string()) value = json::parse(value.get<std::string>(), nullptr, false);
    if (!value.is_object()) return false;
    const std::string page = PageOf(pageURL, value);
    return !page.empty() && store.Track(StoreKey(partition, page), HashesOf(value), now);
}

bool UntrackPage(Store& store, const std::string& pageURL, std::string_view partition)
{
    const auto page = PageKey(pageURL);
    return !page.empty() && store.Untrack(StoreKey(partition, page));
}

} // namespace summit::sincelastvisit
