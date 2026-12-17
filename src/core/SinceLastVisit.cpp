#include "SinceLastVisit.h"
#include "LinkPrivacy.h"
#include "Protocol.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <iterator>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <fstream>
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

constexpr char kMagic[4] = { 'S', 'L', 'V', '1' };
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
// magic, base time, last time, key length, base count, last count.
constexpr size_t kHeader = 4 + 8 + 8 + 4 + 4 + 4;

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

// The union of two sorted lists: all of current, then as much of earlier
// as fits.
std::vector<uint64_t> Merge(const std::vector<uint64_t>& current, const std::vector<uint64_t>& earlier)
{
    std::vector<uint64_t> extra;
    std::set_difference(earlier.begin(), earlier.end(), current.begin(), current.end(), std::back_inserter(extra));
    const size_t room = Store::kMaxHashes > current.size() ? Store::kMaxHashes - current.size() : 0;
    if (extra.size() > room) extra.resize(room);
    std::vector<uint64_t> merged;
    merged.reserve(current.size() + extra.size());
    std::merge(current.begin(), current.end(), extra.begin(), extra.end(), std::back_inserter(merged));
    return merged;
}

std::vector<uint64_t> Unique(std::vector<uint64_t> hashes)
{
    std::sort(hashes.begin(), hashes.end());
    hashes.erase(std::unique(hashes.begin(), hashes.end()), hashes.end());
    if (hashes.size() > Store::kMaxHashes) hashes.resize(Store::kMaxHashes);
    return hashes;
}
} // namespace

std::string GapLabel(int minutes)
{
    if (minutes < 60) return std::to_string(minutes) + " minutes";
    if (minutes < 1440) return std::to_string(minutes / 60) + (minutes == 60 ? " hour" : " hours");
    return minutes == 1440 ? "1 day" : std::to_string(minutes / 1440) + " days";
}

std::string KeepLabel(int days)
{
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

fs::path Store::PathOf(const std::string& key) const
{
    char name[17];
    std::snprintf(name, sizeof name, "%016llx", static_cast<unsigned long long>(Fnv1a(key)));
    return fDirectory / std::string(name, 2) / (std::string(name) + ".slv");
}

bool Store::Read(const fs::path& path, Entry& entry, bool headerOnly) const
{
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    unsigned char header[kHeader];
    if (!file.read(reinterpret_cast<char*>(header), kHeader) || !std::equal(kMagic, kMagic + 4, reinterpret_cast<const char*>(header)))
        return false;
    entry.baseTime = static_cast<int64_t>(Get64(header + 4));
    entry.lastTime = static_cast<int64_t>(Get64(header + 12));
    const uint32_t keyLength = Get32(header + 20), baseCount = Get32(header + 24), lastCount = Get32(header + 28);
    if (keyLength == 0 || keyLength > kMaxKey || baseCount > kMaxHashes || lastCount > kMaxHashes) return false;
    entry.key.resize(keyLength);
    if (!file.read(entry.key.data(), keyLength)) return false;
    if (headerOnly) return true;
    std::string data((baseCount + lastCount) * size_t(8), '\0');
    if (!file.read(data.data(), static_cast<std::streamsize>(data.size()))) return false;
    const auto* bytes = reinterpret_cast<const unsigned char*>(data.data());
    entry.base.resize(baseCount);
    entry.last.resize(lastCount);
    for (uint32_t i = 0; i < baseCount; ++i) entry.base[i] = Get64(bytes + 8 * i);
    for (uint32_t i = 0; i < lastCount; ++i) entry.last[i] = Get64(bytes + 8 * (baseCount + i));
    return true;
}

bool Store::Write(const fs::path& path, const Entry& entry) const
{
    std::string out(kMagic, 4);
    Put64(out, static_cast<uint64_t>(entry.baseTime));
    Put64(out, static_cast<uint64_t>(entry.lastTime));
    Put32(out, static_cast<uint32_t>(entry.key.size()));
    Put32(out, static_cast<uint32_t>(entry.base.size()));
    Put32(out, static_cast<uint32_t>(entry.last.size()));
    out += entry.key;
    for (auto hash : entry.base) Put64(out, hash);
    for (auto hash : entry.last) Put64(out, hash);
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

Store::Visit Store::Record(const std::string& key, const std::vector<uint64_t>& reported, bool first, int64_t now, int64_t gap)
{
    Visit visit;
    if (key.empty() || key.size() > kMaxKey) return visit;
    std::vector<uint64_t> hashes = Unique(reported);
    std::lock_guard lock(fLock);
    const auto path = PathOf(key);
    Entry entry;
    const bool known = Read(path, entry) && entry.key == key;
    if (!known) {
        entry = Entry { key, 0, now, {}, hashes };
    } else {
        // Away long enough: the last visit is the one to compare with. A
        // clock set back counts as away too.
        if (first && (now - entry.lastTime >= gap || now < entry.lastTime) && !entry.last.empty()) {
            entry.base = std::move(entry.last);
            entry.baseTime = entry.lastTime;
            entry.last = hashes;
        } else {
            // A reload or a page that changed while shown: what it showed
            // counts with what it showed before.
            entry.last = Merge(hashes, entry.last);
        }
        entry.lastTime = now;
        if (entry.baseTime && !entry.base.empty()) {
            visit.since = entry.baseTime;
            visit.known = entry.base.size();
            for (size_t i = 0; i < reported.size(); ++i) {
                const auto hash = reported[i] & kHashMask;
                if (!std::binary_search(entry.base.begin(), entry.base.end(), hash)) visit.fresh.push_back(static_cast<uint32_t>(i));
            }
        }
    }
    Write(path, entry);
    return visit;
}

bool Store::MarkSeen(const std::string& key, const std::vector<uint64_t>& reported, int64_t now)
{
    if (key.empty() || key.size() > kMaxKey) return false;
    std::lock_guard lock(fLock);
    auto hashes = Unique(reported);
    Entry entry { key, now, now, hashes, hashes };
    return Write(PathOf(key), entry);
}

template<class Match> size_t Store::ForgetIf(Match match)
{
    std::lock_guard lock(fLock);
    size_t removed = 0;
    std::error_code error;
    if (!fs::is_directory(fDirectory, error)) return 0;
    for (fs::recursive_directory_iterator it(fDirectory, error), end; !error && it != end; it.increment(error)) {
        if (!it->is_regular_file(error)) continue;
        const auto& path = it->path();
        if (path.extension() == ".new") { fs::remove(path, error); continue; }
        if (path.extension() != ".slv") continue;
        Entry entry;
        // An unreadable file is no page's.
        if (!Read(path, entry, true) || match(entry)) {
            std::error_code removal;
            if (fs::remove(path, removal)) ++removed;
        }
    }
    return removed;
}

void Store::ForgetAll()
{
    std::lock_guard lock(fLock);
    std::error_code error;
    fs::remove_all(fDirectory, error);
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
    const int64_t oldest = now - int64_t(std::max(keepDays, 1)) * 24 * 60 * 60 * 1000;
    std::vector<std::pair<int64_t, fs::path>> kept;
    size_t removed = ForgetIf([&](const Entry& entry) {
        if (entry.lastTime < oldest) return true;
        kept.emplace_back(entry.lastTime, PathOf(entry.key));
        return false;
    });
    if (kept.size() > maxPages) {
        std::lock_guard lock(fLock);
        std::sort(kept.begin(), kept.end());
        for (size_t i = 0; i < kept.size() - maxPages; ++i) {
            std::error_code error;
            if (fs::remove(kept[i].second, error)) ++removed;
        }
    }
    return removed;
}

size_t Store::Count() const
{
    std::lock_guard lock(fLock);
    size_t count = 0;
    std::error_code error;
    if (!fs::is_directory(fDirectory, error)) return 0;
    for (fs::recursive_directory_iterator it(fDirectory, error), end; !error && it != end; it.increment(error))
        if (it->path().extension() == ".slv") ++count;
    return count;
}

Outcome Handle(Store& store, const SinceLastVisitPreferences& preferences, const std::string& pageURL, std::string_view text,
    int64_t now, bool unrecorded, std::string_view partition)
{
    Outcome outcome { R"({"on":false})", {} };
    if (unrecorded || text.size() > 512 * 1024) return outcome;
    const auto message = json::parse(text, nullptr, false);
    if (!message.is_object()) return outcome;
    // The page's own address when it moved within its origin (a pushState).
    std::string url = pageURL;
    if (auto reported = message.find("url"); reported != message.end() && reported->is_string()) {
        const auto candidate = reported->get<std::string>();
        if (!ProtocolOrigin(candidate).empty() && ProtocolOrigin(candidate) == ProtocolOrigin(pageURL)) url = candidate;
    }
    const std::string page = PageKey(url);
    const std::string host = KeyHost(page);
    if (page.empty() || host.empty() || !SinceLastVisitOn(preferences, host)) return outcome;
    const std::string key = StoreKey(partition, page);
    const std::string type = message.value("type", "");
    if (type == "off") {
        outcome.turnOff = CrossSiteCookieSite(host);
        store.ForgetSite(outcome.turnOff);
        return outcome;
    }
    if (type == "hello") {
        outcome.reply = json { { "on", true }, { "style", preferences.style } }.dump();
        return outcome;
    }
    const auto hashes = HashesOf(message);
    if (type == "seen") {
        store.MarkSeen(key, hashes, now);
        outcome.reply = R"({"on":true})";
        return outcome;
    }
    if (type != "visit") return outcome;
    const bool first = message.value("first", false);
    const auto visit = store.Record(key, hashes, first, now, int64_t(preferences.gapMinutes) * 60 * 1000);
    json reply = { { "on", true }, { "style", preferences.style }, { "since", visit.since }, { "known", visit.known },
        { "fresh", visit.fresh } };
    outcome.reply = reply.dump();
    return outcome;
}

} // namespace summit::sincelastvisit
