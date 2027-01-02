#include "SyncRecords.h"
#include "Address.h"
#include "Favicon.h"
#include "HistoryVisits.h"
#include "LinkPrivacy.h"
#include "SyncVault.h"

#include <openssl/evp.h>
#include <algorithm>
#include <limits>
#include <set>

namespace summit::sync {
namespace {
using Rows = std::map<std::string, Json>;
constexpr auto kInvalid = "The vault contains an invalid record. No changes were applied.";
constexpr auto kFull = "The merged data exceeds Summit’s profile limits. No changes were applied.";
constexpr size_t kMaxRows = 120000;
constexpr size_t kMaxDevices = 1024;
constexpr uint64_t kMaxClock = (uint64_t(1) << 60);

void Require(bool valid)
{
    if (!valid) throw Error(kInvalid);
}

uint32_t Group(const std::string& id)
{
    Require(id.size() >= 3 && id.size() <= 128 && id[1] == '/');
    switch (id[0]) {
        case 's': return TabRecord(id) ? Tabs : Preferences;
        case 'b': return Bookmarks;
        case 'r': return ReadingList;
        case 'h': return History;
        case 'a': case 'f': return Forms;
        case 'l': return Logins;
        case 'k': return Passkeys;
    }
    throw Error("This vault uses a newer version of Summit Sync.");
}

// The same allowlist governs exporting, applying and detecting intervening
// edits. Adding a field to Profile never makes it a sync preference.
template<class A, class B, class Visitor>
void VisitPreferences(A& from, B& to, Visitor visit)
{
#define FIELD(member) visit(#member, from.member, to.member)
    FIELD(homeURL);
    FIELD(showBookmarksBar);
    FIELD(verticalTabs);
    FIELD(verticalTabsCollapsed);
    FIELD(sidebarSide);
    FIELD(addressInSidebar);
    FIELD(spaces);
    FIELD(showVpnButton);
    FIELD(zoomTextOnly);
    FIELD(caretBrowsing);
    FIELD(reduceMotion);
    FIELD(increaseContrast);
    FIELD(minimumFontSize);
    FIELD(overrideColors);
    FIELD(useWebsiteColors);
    FIELD(pageTweaks);
    FIELD(selectionSearchButton);
    FIELD(hideToolbarWhileScrolling);
    FIELD(pullToReload);
    FIELD(popUps);
    FIELD(smallWindowsAbove);
    FIELD(smallWindowHours);
    FIELD(autoPictureInPicture);
    FIELD(darkPages);
    FIELD(spellingLanguage);
    FIELD(restoreSession);
    FIELD(recentTabOrder);
    FIELD(startUnloaded);
    FIELD(startPages);
    FIELD(closeWarnings);
    FIELD(blockNotificationRequests);
    FIELD(mutedSites);
    FIELD(linkRouting);
    FIELD(mouse);
    FIELD(interfaceStyle);
    // Before the choice, which may be one of them.
    FIELD(customEngines);
    FIELD(searchEngine);
    FIELD(searchEngineFallback);
    FIELD(openTabFirst);
    FIELD(userAgent);
    FIELD(siteZoom);
    FIELD(autoplay);
    FIELD(savePasswords);
    FIELD(passwordNever);
    FIELD(neverSuggest);
    FIELD(readerLook);
    FIELD(autoFill);
    FIELD(formHistory);
    FIELD(spellChecking);
    FIELD(preventCrossSiteTracking);
    FIELD(crossSiteCookieSites);
    FIELD(httpsFirst);
    FIELD(httpsOnly);
    FIELD(preloadPages);
    FIELD(webrtcIPPolicy);
    FIELD(contentBlocking);
    FIELD(contentBlockingOff);
    FIELD(siteShields);
    FIELD(fingerprintingProtection);
    FIELD(fingerprintingBlendIn);
    FIELD(fingerprintingOff);
    FIELD(showPrivacyStats);
    FIELD(removeTrackingParameters);
    FIELD(skipTrackingRedirects);
    FIELD(skipAMP);
    FIELD(forgetBounceTrackers);
    FIELD(containerRules);
#undef FIELD
}

bool PortableHome(const std::string& url)
{
    return url.empty() || url == "about:blank" || !ProtocolOrigin(url).empty();
}

// A list of exceptions is not a single choice. Give every site its own
// revision so two devices can edit different sites or forget just one.
enum class Setting { Single, Sites, Values, Rules };

Setting SettingKind(std::string_view field)
{
    // Spaces (#629): one record per space, by its id.
    if (field == "siteShields" || field == "siteZoom" || field == "spaces" || field == "pageTweaks"
        || field == "customEngines" || field == "pins" || field == "spaceThemes" || field == "spaceHours"
        || field == "pageTweakLooks") return Setting::Values;
    if (field == "passwordNever" || field == "crossSiteCookieSites" || field == "contentBlockingOff"
        || field == "fingerprintingOff" || field == "translationSites" || field == "neverSuggest") return Setting::Sites;
    // "Always open this site in" (#683): the container by its name, as its
    // identifier is this device's own.
    if (field == "containerRules") return Setting::Rules;
    return Setting::Single;
}

void CollectSetting(Rows& rows, const std::string& field, const Json& value)
{
    const auto prefix = "s/" + field;
    switch (SettingKind(field)) {
        case Setting::Single:
            rows[prefix] = value;
            break;
        case Setting::Sites:
            for (const auto& site : value)
                rows[prefix + "/" + Hash(site.get_ref<const std::string&>())] = site;
            break;
        case Setting::Values:
            for (const auto& [site, setting] : value.items())
                rows[prefix + "/" + Hash(site)] = Json::array({site, setting});
            break;
        case Setting::Rules:
            for (const auto& rule : value) {
                const auto& host = rule.at("host").get_ref<const std::string&>();
                if (rule.contains("name")) rows[prefix + "/" + Hash(host)] = Json::array({host, rule.at("name")});
            }
            break;
    }
}

void RestoreSetting(Json& doc, const std::string& key, const Json& value)
{
    const auto slash = key.find('/');
    const auto field = key.substr(0, slash);
    const auto kind = SettingKind(field);
    if (kind == Setting::Single) {
        Require(slash == key.npos);
        if (field == "gpc" || field == "partition") Require(value.is_boolean());
        else if (field == "hardenedMode") {
            Require(value == "everywhere" || value == "unfamiliar" || value == "chosen");
            doc["hardenedEverywhere"] = value == "everywhere";
            doc["hardenUnfamiliar"] = value == "unfamiliar";
        } else doc[field] = value;
        return;
    }
    Require(slash != key.npos);
    const bool map = kind == Setting::Values || kind == Setting::Rules;
    if (map) Require(value.is_array() && value.size() == 2);
    const auto& site = (map ? value.at(0) : value).get_ref<const std::string&>();
    Require(!site.empty() && Hash(site) == key.substr(slash + 1));
    auto& collection = field == "translationSites" ? doc["translation"]["neverSites"] : doc[field];
    if (kind == Setting::Rules) {
        const auto& name = value.at(1).get_ref<const std::string&>();
        Require(ContainerRuleHost(site) == site && !name.empty() && name.size() <= kMaxContainerNameLength);
        collection.push_back({{"host", site}, {"container", 0u}, {"name", name}});
    } else if (map) collection[site] = value.at(1);
    else collection.push_back(site);
    if (collection.size() > (field == "siteZoom" ? 5000u : 10000u)) throw Error(kFull);
}

void CopyPreferences(const Profile& from, Profile& to)
{
    auto history = std::move(to.translation.history);
    to.translation = from.translation;
    to.translation.history = std::move(history);
    to.network.partition = from.network.partition;
    to.network.gpc = from.network.gpc;
    to.hardenedEverywhere = from.hardenedEverywhere;
    to.hardenUnfamiliar = from.hardenUnfamiliar;
    // Not in the list below: a profile may not have pins of its own yet.
    to.pins = from.pins;
    to.pinsKept = from.pinsKept;
    to.pinsJoined = from.pinsJoined;
    to.spaceThemesLost = from.spaceThemesLost;
    to.lostSettings = from.lostSettings;
    const auto previous = std::move(to.pageTweaks);
    VisitPreferences(from, to, [](const char*, auto& src, auto& dst) { dst = src; });
    for (auto& [host, tweak] : to.pageTweaks) {
        auto local = previous.find(host);
        const bool same = local != previous.end() && !tweak.script.empty() && local->second.script == tweak.script;
        tweak.runScript = same && local->second.runScript;
        tweak.runInPrivate = tweak.runScript && local->second.runInPrivate;
    }
}

bool EqualPreferences(const Profile& a, const Profile& b)
{
    bool equal = a.translation == b.translation && a.network.gpc == b.network.gpc && a.network.partition == b.network.partition;
    equal &= a.hardenedEverywhere == b.hardenedEverywhere && a.hardenUnfamiliar == b.hardenUnfamiliar;
    equal &= a.pinsKept == b.pinsKept && a.pinsJoined == b.pinsJoined && a.pins == b.pins;
    equal &= a.spaceThemesLost == b.spaceThemesLost && a.lostSettings == b.lostSettings;
    VisitPreferences(a, b, [&](const char*, auto& lhs, auto& rhs) { equal &= lhs == rhs; });
    return equal;
}

Json ProfileData(const Profile& source, uint32_t categories)
{
    Profile selected;
    if (categories & Preferences) {
        CopyPreferences(source, selected);
        if (!PortableHome(selected.homeURL)) selected.homeURL.clear();
    }
    if (categories & Bookmarks) selected.bookmarks = source.bookmarks;
    if (categories & ReadingList) selected.readingList = source.readingList;
    if (categories & History) selected.history = source.history;
    if (categories & Forms) selected.autoFillAddresses = source.autoFillAddresses;
    return Json::parse(selected.Serialize());
}

void AddBookmarks(Rows& rows, const Json& list, const std::string& parent, Checkpoint& state)
{
    size_t position = 0;
    std::map<std::string, size_t> copies;
    for (const auto& entry : list) {
        auto item = entry;
        const auto local = item.at("id").get<int64_t>();
        item.erase("id");
        const bool folder = entry.contains("children");
        if (folder) {
            item.erase("children");
            item["folder"] = true;
        }
        auto& id = state.bookmarkIDs[local];
        if (id.empty()) {
            // Collapse the same pre-existing tree on first pairing. Later
            // additions need fresh IDs even if an earlier item was deleted.
            if (!(state.initialized & Bookmarks)) {
                const auto identity = folder ? "folder:" + item.at("title").get<std::string>()
                    : item.contains("url") ? "url:" + item.at("url").get<std::string>() : "separator";
                id = Hash(Json::array({parent, identity, copies[identity]++}).dump()).substr(0, 32);
            } else id = Hex(RandomBytes(16));
        }
        item["parent"] = parent;
        item["position"] = position++;
        Require(rows.emplace("b/" + id, std::move(item)).second);
        if (folder) AddBookmarks(rows, entry.at("children"), id, state);
    }
}

std::string Binary(const Json& value)
{
    const auto& text = value.get_ref<const std::string&>();
    auto bytes = linkprivacy::Base64Decode(text);
    Require(bytes && Base64(*bytes) == text);
    return std::move(*bytes);
}

std::string PairKey(const std::string& a, const std::string& b)
{
    return Hash(Json::array({a, b}).dump());
}

void CollectPasswords(const std::string& id, const Json& value, std::set<std::string>& out)
{
    const auto& origin = value.at("origin").get_ref<const std::string&>();
    const auto& user = value.at("user").get_ref<const std::string&>();
    Require(WebsiteOrigin(origin) && user.size() <= 4096 && user.find('\0') == user.npos
        && id == "l/" + PairKey(origin, user));
    auto add = [&](const std::string& password) {
        Require(!password.empty() && password.size() <= 65536 && password.find('\0') == password.npos);
        out.insert(password);
        Require(out.size() <= 512);
    };
    add(value.at("password").get_ref<const std::string&>());
    if (value.contains("alternatives")) {
        const auto& others = value.at("alternatives");
        Require(others.is_array() && !others.empty() && others.size() <= 511);
        for (const auto& other : others) add(other.get_ref<const std::string&>());
    }
}

Json ChoosePassword(const std::string& id, const Json& local, const Json& remote, const PasswordChoices& choices)
{
    std::set<std::string> versions;
    CollectPasswords(id, remote, versions);
    CollectPasswords(id, local, versions);
    versions.erase(local.at("password").get_ref<const std::string&>());
    if (versions.empty()) return local;
    const auto key = Hash(Json::array({id, local, versions}).dump());
    auto chosen = choices.find(key);
    if (chosen == choices.end()) {
        const auto& origin = local.at("origin").get_ref<const std::string&>();
        const auto& user = local.at("user").get_ref<const std::string&>();
        auto label = origin + (user.empty() ? "" : " · " + DisplayText(user, 120));
        throw PasswordConflict {key, std::move(label), versions.size() == 1};
    }
    if (chosen->second) return local;
    Require(versions.size() == 1);
    auto other = local;
    other["password"] = *versions.begin();
    return other;
}

Rows Collect(const Snapshot& source, uint32_t categories, Checkpoint& state)
{
    Rows rows;
    const auto& profile = source.profile;
    const auto data = ProfileData(profile, categories);
    if (categories & Preferences) {
        VisitPreferences(profile, profile, [&](const char* name, auto&, auto&) {
            CollectSetting(rows, name, data.at(name));
        });
        // In memory they are the spaces' (#1035).
        CollectSetting(rows, "spaceThemes", data.at("spaceThemes"));
        CollectSetting(rows, "spaceHours", data.at("spaceHours"));
        CollectSetting(rows, "pageTweakLooks", data.at("pageTweakLooks"));
        auto translation = data.at("translation");
        CollectSetting(rows, "translationSites", translation.at("neverSites"));
        translation.erase("neverSites");
        rows["s/translation"] = std::move(translation);
        if (profile.pinsKept) {
            auto pins = data.at("pins");
            for (const auto& [id, pin] : profile.pins) if (!PinTravels(pin)) pins.erase(id);
            CollectSetting(rows, "pins", pins);
        }
        rows["s/gpc"] = profile.network.gpc;
        rows["s/partition"] = profile.network.partition;
        // One choice, one revision. Two independent booleans could let
        // concurrent changes select both modes.
        rows["s/hardenedMode"] = profile.hardenedEverywhere ? "everywhere"
            : profile.hardenUnfamiliar ? "unfamiliar" : "chosen";
    }
    if (categories & Bookmarks) {
        for (const auto* root : {"bar", "other"})
            AddBookmarks(rows, data.at("bookmarkTree").at(root), root, state);
    }
    if (categories & ReadingList) {
        for (auto item : data.at("readingList")) {
            item.erase("archived");
            rows["r/" + item.at("id").get<std::string>()] = item;
        }
    }
    if (categories & History) {
        for (const auto& page : data.at("history")) {
            const auto& url = page.at("url").get_ref<const std::string&>();
            if (!ProtocolOrigin(url).empty() && !SyncAuthorizationURL(url))
                rows["h/" + Hash(url)] = page;
        }
    }
    if (categories & Forms) {
        for (const auto& address : data.at("autoFillAddresses"))
            rows["a/" + address.at("id").get<std::string>()] = address;
        for (const auto& entry : source.forms)
            rows["f/" + PairKey(entry.field, entry.value)] = {{"field", entry.field}, {"value", entry.value},
                {"host", entry.host}, {"first", entry.first}, {"last", entry.last}, {"uses", entry.uses}};
    }
    if (categories & Logins) {
        for (const auto& login : source.secrets.logins) {
            Require(WebsiteOrigin(login.origin) && !login.password.empty());
            const auto id = "l/" + PairKey(login.origin, login.user);
            Require(rows.emplace(id, Json{{"origin", login.origin}, {"user", login.user}, {"password", login.password}}).second);
        }
    }
    if (categories & Passkeys) {
        for (const auto& key : source.secrets.passkeys) {
            Require(ValidPasskey(key));
            const auto id = "k/" + PairKey(key.site, Hex(key.id));
            Require(rows.emplace(id, Json{{"site", key.site}, {"id", Base64(key.id)}, {"handle", Base64(key.handle)},
                {"user", key.user}, {"display", key.display}, {"created", key.created}, {"hidden", key.hidden},
                {"key", Base64(key.key)}, {"prf", Base64(key.prf)}, {"blob", Base64(key.blob)}, {"eligible", true}}).second);
        }
    }
    return rows;
}

Profile Decode(const Json& document)
{
    std::string error;
    auto profile = Profile::FromJSON(document, error);
    Require(error.empty());
    return profile;
}

Json EmptyProfile()
{
    return {{"version", 1}, {"windows", Json::array()}, {"bookmarks", Json::array()}, {"history", Json::array()}};
}

Json VisitUnion(const Json& a, const Json& b)
{
    auto doc = EmptyProfile();
    doc["history"] = Json::array({a, b});
    auto pages = Decode(doc).history;
    Require(pages.size() == 2);
    if (pages[0].visited < pages[1].visited) std::swap(pages[0], pages[1]);
    auto& page = pages[0];
    const auto& other = pages[1];
    Require(page.url == other.url);
    auto times = HistoryVisitTimes(page);
    auto earlier = HistoryVisitTimes(other);
    times.insert(times.end(), earlier.begin(), earlier.end());
    page.visitTransitions.insert(page.visitTransitions.end(), other.visitTransitions.begin(), other.visitTransitions.end());
    page.visitReferrers.insert(page.visitReferrers.end(), other.visitReferrers.begin(), other.visitReferrers.end());
    SetHistoryVisitTimes(page, std::move(times));
    auto& refs = page.visitReferrers;
    std::sort(refs.begin(), refs.end(), std::greater<>());
    refs.erase(std::unique(refs.begin(), refs.end()), refs.end());
    if (refs.size() > kMaxHistoryVisitTimes) refs.resize(kMaxHistoryVisitTimes);
    page.visits = std::max({HistoryVisitCount(page), HistoryVisitCount(other), static_cast<int>(page.visitTimes.size())});
    Profile result;
    result.history.push_back(std::move(page));
    return Json::parse(result.Serialize()).at("history").at(0);
}

void BuildTree(Json& doc, const Rows& rows, const Profile& profile, Checkpoint& state)
{
    std::map<std::string, int64_t> local;
    for (const auto& [id, uuid] : state.bookmarkIDs) local[uuid] = id;
    state.bookmarkIDs.clear();
    auto next = profile.bookmarks.NextID();
    std::map<std::string, std::vector<std::pair<uint32_t, std::string>>> children;
    size_t count = 0;
    for (const auto& [key, item] : rows) {
        if (key[0] != 'b') continue;
        const auto uuid = key.substr(2);
        Require(IsHex(uuid, 32));
        auto parent = item.at("parent").get<std::string>();
        // Preserve a concurrent addition to a folder another device removed.
        if (parent != "bar" && parent != "other") {
            auto folder = rows.find("b/" + parent);
            if (folder == rows.end() || !folder->second.value("folder", false)) parent = "other";
        }
        children[parent].emplace_back(item.at("position").get<uint32_t>(), uuid);
        if (!local.contains(uuid)) local[uuid] = next++;
        state.bookmarkIDs[local[uuid]] = uuid;
        ++count;
    }
    auto build = [&](auto&& self, const std::string& parent, size_t depth) -> Json {
        if (depth > kMaxBookmarkDepth) throw Error(kFull);
        Json array = Json::array();
        auto& list = children[parent];
        std::sort(list.begin(), list.end());
        for (const auto& pair : list) {
            const auto& uuid = pair.second;
            auto item = rows.at("b/" + uuid);
            Require(!item.contains("children") && !item.contains("id"));
            item["id"] = local.at(uuid);
            if (item.value("folder", false)) item["children"] = self(self, uuid, depth + 1);
            --count;
            array.push_back(std::move(item));
        }
        return array;
    };
    doc["bookmarkTree"] = {{"bar", build(build, "bar", 0)}, {"other", build(build, "other", 0)}, {"nextId", next},
        {"barModified", profile.bookmarks.Bar().modified}, {"otherModified", profile.bookmarks.Other().modified}};
    if (count) throw Error("Two folder moves would make a loop. Move one folder back and sync again.");
}

uint32_t Difference(const Profile& a, const Profile& b, uint32_t groups)
{
    uint32_t changed = 0;
    if ((groups & Preferences) && !EqualPreferences(a, b)) changed |= Preferences;
    if ((groups & Bookmarks) && (a.bookmarks.Bar() != b.bookmarks.Bar() || a.bookmarks.Other() != b.bookmarks.Other()))
        changed |= Bookmarks;
    if ((groups & History) && a.history != b.history) changed |= History;
    if ((groups & ReadingList) && a.readingList != b.readingList) changed |= ReadingList;
    if ((groups & Forms) && a.autoFillAddresses != b.autoFillAddresses) changed |= Forms;
    return changed;
}

void Materialize(MergeResult& result, const Snapshot& input, const Rows& rows, uint32_t groups)
{
    auto doc = EmptyProfile();
    doc["spaceThemes"] = Json::object();
    auto& out = result.snapshot;
    auto forms = Json::array();
    for (const auto& [id, value] : rows) {
        const auto key = id.substr(2);
        switch (id[0]) {
            case 's':
                RestoreSetting(doc, key, value);
                break;
            case 'b':
                break;
            case 'r':
                Require(key == value.at("id").get<std::string>() && !value.contains("archived"));
                doc["readingList"].push_back(value);
                break;
            case 'h': {
                const auto& url = value.at("url").get_ref<const std::string&>();
                Require(!ProtocolOrigin(url).empty() && Hash(url) == key && !SyncAuthorizationURL(url));
                doc["history"].push_back(value);
                break;
            }
            case 'a':
                Require(key == value.at("id").get<std::string>());
                doc["autoFillAddresses"].push_back(value);
                break;
            case 'f':
                Require(key == PairKey(value.at("field"), value.at("value")));
                forms.push_back(value);
                break;
            case 'l': {
                Login login { value.at("origin"), value.at("user"), value.at("password") };
                Require(WebsiteOrigin(login.origin) && key == PairKey(login.origin, login.user) && !login.password.empty()
                    && login.user.size() <= 4096 && login.password.size() <= 65536
                    && login.user.find('\0') == login.user.npos && login.password.find('\0') == login.password.npos);
                out.secrets.logins.push_back(std::move(login));
                break;
            }
            case 'k': {
                Require(value.at("eligible") == true);
                Passkey credential { value.at("site"), Binary(value.at("id")), Binary(value.at("handle")),
                    value.at("user"), value.at("display"), Binary(value.at("key")), Binary(value.at("prf")),
                    Binary(value.at("blob")), value.at("created"), value.at("hidden") };
                Require(ValidPasskey(credential) && key == PairKey(credential.site, Hex(credential.id)));
                out.secrets.passkeys.push_back(std::move(credential));
                break;
            }
        }
    }
    if (groups & Bookmarks) BuildTree(doc, rows, input.profile, result.next);
    if (groups & History) {
        auto& history = doc.at("history");
        for (const auto& item : history) Require(item.is_object());
        std::sort(history.begin(), history.end(), [](const Json& a, const Json& b) {
            return a.value("visited", int64_t(0)) > b.value("visited", int64_t(0));
        });
        if (history.size() > 2000) history.erase(history.begin() + 2000, history.end());
    }
    if (doc.contains("autoFillAddresses") && doc.at("autoFillAddresses").size() > 1000) throw Error(kFull);
    if (doc.contains("readingList") && doc.at("readingList").size() > kMaxReadingListItems) throw Error(kFull);
    auto profile = Decode(doc);
    if (groups & Preferences) {
        if (rows.contains("s/partition")) profile.network.partition = rows.at("s/partition");
        if (rows.contains("s/gpc")) profile.network.gpc = rows.at("s/gpc");
        Require(PortableHome(profile.homeURL));
        if (!PortableHome(input.profile.homeURL)) profile.homeURL = input.profile.homeURL;
        profile.translation.history = input.profile.translation.history;
        profile.containerRules = MergeContainerRules(input.profile.containerRules, profile.containerRules);
        // Without records there are no pins, which is not the same as a
        // profile that has none of its own yet.
        profile.pinsKept = profile.pinsJoined = input.profile.pinsKept;
        profile.lostSettings.clear();
        for (const auto& [id, pin] : input.profile.pins) if (!PinTravels(pin)) profile.pins.emplace(id, pin);
    }
    if ((groups & Bookmarks) && profile.bookmarks.Count() + profile.bookmarks.FolderCount() + profile.bookmarks.SeparatorCount()
            != result.next.bookmarkIDs.size())
        throw Error(kFull);
    if (groups & ReadingList) {
        Require(profile.readingList.size() == doc["readingList"].size());
        std::sort(profile.readingList.begin(), profile.readingList.end(), [](const auto& a, const auto& b) { return a.added > b.added; });
        for (auto& item : profile.readingList) {
            const auto* local = FindReadingListURL(input.profile.readingList, item.url);
            if (local && local->id == item.id) item.archived = local->archived;
        }
    }
    if (groups & Forms) {
        Require(profile.autoFillAddresses.size() == doc["autoFillAddresses"].size());
        std::sort(profile.autoFillAddresses.begin(), profile.autoFillAddresses.end(),
            [](const auto& a, const auto& b) { return a.added > b.added; });
        const Json fields{{"version", 1}, {"entries", std::move(forms)}};
        out.forms = FormHistory::Decode(fields.dump());
        for (const auto& entry : out.forms) Require(entry.uses < INT64_MAX);
    }
    if (groups & History) {
        // Preserve non-web legacy entries locally. Drop old OAuth callbacks.
        for (const auto& page : input.profile.history)
            if (profile.history.size() < 2000 && ProtocolOrigin(page.url).empty())
                profile.history.push_back(page);
    }

    result.changed = Difference(input.profile, profile, groups);
    out.profile = std::move(profile);
    // Check the size of the complete replacement before publishing it.
    if (result.changed) {
        Profile test = input.profile, replacement = out.profile;
        Apply(test, input.profile, replacement, result.changed);
        try { test.Serialize(); } catch (...) { throw Error(kFull); }
    }
}

std::string Revision(const std::string& device, uint64_t clock)
{
    std::string name = device + "-" + std::string(16, '0');
    for (size_t i = 0; i < 16; ++i, clock >>= 4)
        name[name.size() - 1 - i] = "0123456789abcdef"[clock & 15];
    return name;
}
} // namespace

bool WebsiteOrigin(const std::string& origin)
{
    return !origin.empty() && origin.size() <= 300 && ProtocolOrigin(origin) == origin;
}

bool ValidPasskey(const Passkey& p)
{
    if (p.site.empty() || p.site.size() > 253 || p.site.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-.") != p.site.npos
        || !WebsiteOrigin("https://" + p.site) || p.id.size() != 16 || p.handle.empty() || p.handle.size() > 64
        || p.key.empty() || p.key.size() > 1024 || p.prf.size() != 32 || p.blob.size() > 16384 || p.created < 0
        || p.user.size() > 4096 || p.display.size() > 4096 || p.user.find('\0') != p.user.npos || p.display.find('\0') != p.display.npos)
        return false;
    const auto* cursor = reinterpret_cast<const unsigned char*>(p.key.data());
    const auto* end = cursor + p.key.size();
    auto* key = d2i_AutoPrivateKey(nullptr, &cursor, static_cast<long>(p.key.size()));
    if (!key) return false;
    char group[80] {};
    auto* ctx = EVP_PKEY_CTX_new(key, nullptr);
    const bool ok = cursor == end && EVP_PKEY_is_a(key, "EC") && EVP_PKEY_get_group_name(key, group, sizeof(group), nullptr) == 1
        && std::string_view(group) == "prime256v1" && ctx && EVP_PKEY_pairwise_check(ctx) == 1;
    EVP_PKEY_CTX_free(ctx);
    EVP_PKEY_free(key);
    return ok;
}

bool Apply(Profile& live, const Profile& expected, Profile& replacement, uint32_t changed)
{
    if (Difference(live, expected, changed)) return false;
    if (!replacement.syncReceipt.empty()) live.syncReceipt = replacement.syncReceipt;
    if (changed & Preferences) CopyPreferences(replacement, live);
    if (changed & Bookmarks) live.bookmarks = std::move(replacement.bookmarks);
    if (changed & History) live.history = std::move(replacement.history);
    if (changed & Forms) live.autoFillAddresses = std::move(replacement.autoFillAddresses);
    if (changed & ReadingList) live.readingList = std::move(replacement.readingList);
    return true;
}

void Archive::Include(const Json& doc, const std::string& name)
{
    if (doc.at("version") != 1) throw Error("Update Summit to read this version of the vault.");
    const auto authors = doc.at("seen").get<decltype(seen)>();
    Require(!authors.empty() && authors.size() <= kMaxDevices && name.size() == 49);
    const auto writer = name.substr(0, 32);
    uint64_t latest = 0;
    for (const auto& [device, stamp] : authors) {
        Require(IsHex(device, 32) && stamp > 0 && stamp < kMaxClock);
        latest = std::max(latest, stamp);
    }
    Require(authors.contains(writer) && authors.at(writer) == latest && name == Revision(writer, latest));
    const auto& entries = doc.at("rows");
    Require(entries.is_object() && entries.size() <= kMaxRows);
    for (const auto& [id, data] : entries.items()) {
        Group(id);
        Require(data.is_array() && data.size() == 3 && data[0].is_number_unsigned() && data[1].is_string());
        Record incoming {data[0], data[1], data[2]};
        Require(authors.contains(incoming.device) && incoming.clock && incoming.clock <= authors.at(incoming.device));
        auto [at, inserted] = rows.try_emplace(id, std::move(incoming));
        if (inserted) continue;
        auto& old = at->second;
        auto covers = [](const auto& revisions, const Record& row) {
            auto it = revisions.find(row.device);
            return it != revisions.end() && it->second >= row.clock;
        };
        auto sameVersion = [&](const Record& row) {
            if (row.device != incoming.device || row.clock != incoming.clock) return false;
            Require(row.value == incoming.value);
            return true;
        };
        auto other = concurrent.find(id);
        bool same = sameVersion(old);
        if (same && other == concurrent.end()) continue;
        if (covers(seen, incoming) && !same
            && (other == concurrent.end() || std::none_of(other->second.begin(), other->second.end(), sameVersion)))
            continue; // Already superseded, even if this listing placed its old snapshot last.
        if (other != concurrent.end()) {
            std::erase_if(other->second, [&](const Record& row) { return covers(authors, row); });
            if (other->second.empty()) concurrent.erase(other);
        }
        if (!covers(authors, old)) concurrent[id].push_back(std::move(old));
        old = std::move(incoming);
    }
    for (const auto& [device, stamp] : authors) seen[device] = std::max(seen[device], stamp);
    clock = std::max(clock, latest);
    ++heads;
    Require(rows.size() <= kMaxRows && seen.size() <= kMaxDevices);
}

void Archive::CheckContinuity(const Checkpoint& checkpoint) const
{
    for (const auto& [device, stamp] : checkpoint.seen)
        if (!seen.contains(device) || seen.at(device) < stamp)
            throw Error("A previous sync is missing from the drive. Restore the latest files before trying again.");
}

std::string Archive::Name(const std::string& device) const
{
    return Revision(device, seen.at(device));
}

Json Archive::Encode() const
{
    Require(concurrent.empty());
    // Local additions must never turn the last readable version into
    // one that Include will refuse, including by adding a new writer.
    if (rows.size() > kMaxRows || seen.size() > kMaxDevices || clock >= kMaxClock)
        throw Error("The vault has reached its sync limit. Start a new vault to keep syncing.");
    Json entries = Json::object();
    for (const auto& [id, row] : rows)
        entries[id] = Json::array({row.clock, row.device, row.value});
    return {{"version", 1}, {"seen", seen}, {"rows", std::move(entries)}};
}

bool SameRecords(const Checkpoint& a, const Checkpoint& b, uint32_t categories)
{
    const auto selected = [&](const Checkpoint& state) {
        std::vector<std::pair<std::string_view, std::string_view>> rows;
        for (const auto& row : state.baseline)
            if (Group(row.first) & categories) rows.emplace_back(row.first, row.second);
        return rows;
    };
    return selected(a) == selected(b);
}

void StartAgain(Checkpoint& state, const Archive& archive, const Snapshot& input, uint32_t categories)
{
    std::erase_if(state.baseline, [&](const auto& row) { return (Group(row.first) & categories) != 0; });
    // A sign-in saved since then stays, also if it was deleted elsewhere once.
    state.initialized &= ~(categories & kProfileData);
    if (!(categories & Bookmarks)) return;
    // The numbers of the bookmarks may stand for others now. One keeps its
    // identifier only if the vault has the same bookmark under it; else it
    // gets that of the same one in the same folder, or a new one.
    const auto before = std::exchange(state.bookmarkIDs, {});
    const auto identity = [](const Json& item, bool folder) {
        return folder ? "folder:" + item.at("title").get<std::string>()
            : item.contains("url") ? "url:" + item.at("url").get<std::string>() : std::string("separator");
    };
    std::map<std::pair<std::string, std::string>, std::vector<std::pair<uint32_t, std::string>>> places;
    for (const auto& [id, row] : archive.rows)
        if (id[0] == 'b' && !row.value.is_null())
            places[{row.value.at("parent").get<std::string>(), identity(row.value, row.value.value("folder", false))}]
                .emplace_back(row.value.at("position").get<uint32_t>(), id.substr(2));
    for (auto& [place, found] : places) std::sort(found.rbegin(), found.rend());
    std::set<std::string> taken;
    const auto data = ProfileData(input.profile, Bookmarks);
    const auto walk = [&](auto&& self, const Json& list, const auto& each) -> void {
        for (const auto& item : list) {
            each(item);
            if (item.contains("children")) self(self, item.at("children"), each);
        }
    };
    for (const auto* root : {"bar", "other"})
        walk(walk, data.at("bookmarkTree").at(root), [&](const Json& item) {
            const auto local = item.at("id").get<int64_t>();
            const auto old = before.find(local);
            if (old == before.end()) return;
            const auto row = archive.rows.find("b/" + old->second);
            if (row == archive.rows.end() || row->second.value.is_null()) return;
            const bool folder = item.contains("children");
            if (folder != row->second.value.value("folder", false) || identity(item, folder) != identity(row->second.value, folder)) return;
            if (taken.insert(old->second).second) state.bookmarkIDs[local] = old->second;
        });
    const auto match = [&](auto&& self, const Json& list, const std::string& parent) -> void {
        for (const auto& item : list) {
            const bool folder = item.contains("children");
            auto& id = state.bookmarkIDs[item.at("id").get<int64_t>()];
            if (id.empty()) {
                auto& found = places[{parent, identity(item, folder)}];
                while (!found.empty() && id.empty()) {
                    if (taken.insert(found.back().second).second) id = found.back().second;
                    found.pop_back();
                }
                if (id.empty()) id = Hex(RandomBytes(16));
            }
            if (folder) self(self, item.at("children"), id);
        }
    };
    for (const auto* root : {"bar", "other"}) match(match, data.at("bookmarkTree").at(root), root);
}

namespace {
// A theme (#1035) goes with its space, and when its space got another colour:
// a version without themes can do either and leaves the theme's record. It
// must not come back when the space gets the same colour again.
constexpr std::string_view kThemeRows = "s/spaceThemes/";
void DropLeftThemes(const Archive& archive, const std::function<void(const std::string& id, const Json& value)>& publish)
{
    std::vector<std::string> left;
    for (const auto& [id, row] : archive.rows) {
        if (!id.starts_with(kThemeRows) || row.value.is_null()) continue;
        const auto space = archive.rows.find("s/spaces/" + id.substr(kThemeRows.size()));
        if (space == archive.rows.end() || space->second.value.is_null()
            || space->second.value.at(1).value("color", "") != row.value.at(1).value("color", ""))
            left.push_back(id);
    }
    // So does its time (#1361).
    constexpr std::string_view hours = "s/spaceHours/";
    for (const auto& [id, row] : archive.rows) {
        if (!id.starts_with(hours) || row.value.is_null()) continue;
        const auto space = archive.rows.find("s/spaces/" + id.substr(hours.size()));
        if (space == archive.rows.end() || space->second.value.is_null()) left.push_back(id);
    }
    // And the newer part of a site's tweaks (#1362) with the older one.
    constexpr std::string_view looks = "s/pageTweakLooks/";
    for (const auto& [id, row] : archive.rows) {
        if (!id.starts_with(looks) || row.value.is_null() || !row.value.at(1).value("base", false)) continue;
        const auto tweak = archive.rows.find("s/pageTweaks/" + id.substr(looks.size()));
        if (tweak == archive.rows.end() || tweak->second.value.is_null()) left.push_back(id);
    }
    for (const auto& id : left) publish(id, nullptr);
}

constexpr std::string_view kPinRows = "s/pins/";
bool PinRow(std::string_view id) { return id.starts_with(kPinRows); }

// Pins that were made from windows' tabs (MakePins) join those of the vault:
// at a device's first sync with pins, and again after an older version of
// Summit, which knows none, had the profile. Pins get their ids from what
// they are, but those that the user added have others: the same page in the
// same space is then the one in the vault. So is one in another space that no
// pin here is: which space it is in was not known here (another container, a
// folder renamed in the older version), and the page would be there twice.
void JoinEqualPins(const Archive& archive, Rows& local)
{
    const auto what = [](const Json& pin) {
        return pin.value("folder", false) ? Json::array({"folder", pin.at("space"), pin.value("title", "")}).dump()
            : Json::array({"page", pin.at("space"), pin.value("url", ""), pin.value("container", "")}).dump();
    };
    std::multimap<std::string, std::string> known;
    for (const auto& [row, record] : archive.rows)
        if (PinRow(row) && !record.value.is_null() && !local.contains(row))
            known.emplace(what(record.value.at(1)), record.value.at(0).get<std::string>());
    std::map<std::string, std::string> same; // a folder here, and the vault's
    std::set<std::string> held, holding;     // folders with something in them, before and after
    for (const auto& [row, value] : local)
        if (PinRow(row)) held.insert(value.at(1).value("parent", ""));
    const auto join = [&](const auto& key) {
        std::erase_if(local, [&](const auto& row) {
            if (!PinRow(row.first) || archive.rows.contains(row.first)) return false;
            const auto text = key(row.second.at(1));
            const auto found = text.empty() ? known.end() : known.find(text);
            if (found == known.end()) return false;
            same[row.second.at(0).template get<std::string>()] = found->second;
            known.erase(found);
            return true;
        });
    };
    join(what);
    // Those that are left, wherever they are. Two folders of one name in two
    // spaces are not the same.
    const auto page = [](const Json& pin) {
        return pin.value("folder", false) ? std::string() : Json::array({pin.value("url", ""), pin.value("container", "")}).dump();
    };
    std::set<std::string> left;
    for (const auto& entry : known) left.insert(entry.second);
    known.clear();
    for (const auto& [row, record] : archive.rows)
        if (PinRow(row) && !record.value.is_null() && left.contains(record.value.at(0).get<std::string>()))
            if (const auto text = page(record.value.at(1)); !text.empty()) known.emplace(text, record.value.at(0).get<std::string>());
    join(page);
    for (auto& [row, value] : local) {
        if (!PinRow(row)) continue;
        auto& pin = value.at(1);
        if (const auto found = same.find(pin.value("parent", "")); found != same.end()) pin["parent"] = found->second;
        holding.insert(pin.value("parent", ""));
    }
    // A folder whose pins are all in the vault, in other folders.
    std::erase_if(local, [&](const auto& row) {
        if (!PinRow(row.first) || archive.rows.contains(row.first)) return false;
        const auto id = row.second.at(0).template get<std::string>();
        return held.contains(id) && !holding.contains(id);
    });
}

// Addresses have random ids, so the same one saved on two devices becomes two.
// Join them only while neither device can have known of the other's: an equal
// one that a person adds later stays.
void JoinEqualAddresses(const Archive& archive, const Checkpoint& checkpoint, Rows& local, size_t& received,
    const std::function<void(const std::string& id, const Json& value)>& publish)
{
    const auto content = [](Json address) {
        address.erase("id");
        address.erase("added");
        return address.dump();
    };
    // Written at the same clock by different devices: whoever knows a record
    // writes a later one. Every device finds these pairs, and must come to
    // the same result: the smaller id stays.
    struct Same { std::set<std::string> ids, devices; };
    std::map<std::pair<uint64_t, std::string>, Same> written;
    for (const auto& [id, row] : archive.rows) {
        if (id[0] != 'a' || row.value.is_null()) continue;
        auto what = content(row.value);
        // One that was changed here since is not the same any more.
        if (const auto here = local.find(id); here != local.end() && content(here->second) != what) continue;
        auto& same = written[{row.clock, std::move(what)}];
        same.ids.insert(id);
        same.devices.insert(row.device);
    }
    for (const auto& [what, same] : written) {
        if (same.devices.size() < 2) continue;
        for (auto id = std::next(same.ids.begin()); id != same.ids.end(); ++id) {
            publish(*id, nullptr);
            received += local.erase(*id);
        }
    }
    // New here, and the vault has it from a device that this one had not heard
    // of: the one in the vault stays, so that nothing is deleted elsewhere.
    std::set<std::string> known;
    for (const auto& [id, row] : archive.rows)
        if (id[0] == 'a' && !row.value.is_null() && !local.contains(id)) known.insert(content(row.value));
    std::erase_if(local, [&](const auto& row) {
        return row.first[0] == 'a' && !archive.rows.contains(row.first) && !checkpoint.baseline.contains(row.first) && known.contains(content(row.second));
    });
}
}

MergeResult Merge(Archive& archive, const Checkpoint& saved, const Snapshot& input, uint32_t categories,
    const std::string& device, const PasswordChoices& choices)
{
    Require(IsHex(device, 32) && categories && !(categories & ~kAllData));
    archive.CheckContinuity(saved);
    auto checkpoint = saved;
    // Pins that are new to this profile: those it does not have were not
    // deleted here, and those that were deleted elsewhere don't come back.
    const bool joinPins = (categories & Preferences) && input.profile.pinsKept && !input.profile.pinsJoined;
    if (joinPins) std::erase_if(checkpoint.baseline, [](const auto& row) { return PinRow(row.first); });
    // An older version of Summit wrote the profile without its themes.
    if ((categories & Preferences) && input.profile.spaceThemesLost)
        std::erase_if(checkpoint.baseline, [](const auto& row) { return row.first.starts_with(kThemeRows); });
    const auto lost = [&](const auto& row) {
        const auto name = row.first.starts_with("s/") ? row.first.substr(2, row.first.find('/', 2) - 2) : std::string();
        return !name.empty() && input.profile.lostSettings.contains(name);
    };
    if (categories & Preferences) std::erase_if(checkpoint.baseline, lost);
    MergeResult result;
    result.next = checkpoint;
    auto local = Collect(input, categories, result.next);
    // Only the file's default: the vault's counts.
    if (categories & Preferences) std::erase_if(local, [&](const auto& row) { return lost(row) && archive.rows.contains(row.first); });
    if (categories & Bookmarks) result.outgoingIDs = result.next.bookmarkIDs;
    Rows desired;
    const uint64_t stamp = archive.clock + 1;
    auto publish = [&](const std::string& id, const Json& value) {
        archive.rows[id] = {stamp, device, value};
        ++result.sent;
    };
    // Resolve only after reading *all* files. A third device can carry
    // one of the original revisions, or a successor to it. Do not let
    // listing order drop visits, revive a deletion or change the winner.
    for (auto& [id, versions] : archive.concurrent) {
        versions.push_back(std::move(archive.rows.at(id)));
        std::sort(versions.begin(), versions.end(), [](const Record& a, const Record& b) {
            return std::tie(a.clock, a.device) > std::tie(b.clock, b.device);
        });
        if (std::any_of(versions.begin(), versions.end(), [](const Record& row) { return row.value.is_null(); })) {
            publish(id, nullptr);
            continue;
        }
        const auto group = Group(id);
        auto merged = versions.front().value;
        // A client that is not syncing passwords still has to compact
        // the drive. Keep every competing password within the encrypted
        // record until its owner chooses on one of the affected devices.
        if (group == Logins) {
            std::set<std::string> alternatives;
            for (const auto& version : versions) CollectPasswords(id, version.value, alternatives);
            alternatives.erase(merged.at("password").get_ref<const std::string&>());
            if (alternatives.empty()) merged.erase("alternatives");
            else merged["alternatives"] = alternatives;
        }
        for (size_t i = 1; i < versions.size(); ++i) {
            const auto& value = versions[i].value;
            if (value == merged) continue;
            if (group == History) merged = VisitUnion(merged, value);
            else if (id[0] == 'f' && value.at("last") > merged.at("last")) merged = value;
            else if (group == Passkeys && (value.at("key") != merged.at("key") || value.at("prf") != merged.at("prf")
                || value.at("handle") != merged.at("handle")))
                throw Error("Conflicting passkeys have the same identifier. No changes were applied.");
        }
        publish(id, merged);
    }
    archive.concurrent.clear();

    // Releases can reach the platforms at different times. Carry settings
    // from newer clients through compaction without applying or erasing
    // them, including after a downgrade with a newer local checkpoint.
    std::set<std::string_view> names{"translation", "translationSites", "partition", "gpc", "hardenedMode", "spaceThemes", "spaceHours", "pageTweakLooks"};
    VisitPreferences(input.profile, input.profile, [&](const char* name, auto&, auto&) { names.insert(name); });
    if (input.profile.pinsKept) names.insert("pins");
    const auto selected = [&](const std::string& id) {
        const auto group = Group(id);
        // MergeTabs has its own rules.
        if (!(group & categories) || group == Tabs) return false;
        if (group != Preferences) return true;
        const auto key = std::string_view(id).substr(2);
        return names.contains(key.substr(0, key.find('/')));
    };
    for (const auto& [id, digest] : checkpoint.baseline) {
        if (!selected(id)) continue;
        result.next.baseline.erase(id);
        if (!local.contains(id) && archive.rows.contains(id) && !archive.rows.at(id).value.is_null())
            publish(id, nullptr);
    }
    if (categories & Forms) JoinEqualAddresses(archive, checkpoint, local, result.received, publish);
    if (joinPins) JoinEqualPins(archive, local);
    for (const auto& [id, value] : local) {
        const auto group = Group(id);
        const auto before = checkpoint.baseline.find(id);
        const auto found = archive.rows.find(id);
        if (found == archive.rows.end()) {
            publish(id, value);
            continue;
        }
        const Json& cloud = found->second.value;
        if (cloud == value) continue;
        const bool first = !(checkpoint.initialized & group) || (joinPins && PinRow(id));
        const bool changed = before == checkpoint.baseline.end() || before->second != Hash(value.dump());
        const bool both = before == checkpoint.baseline.end() || before->second != Hash(cloud.dump());
        if (group == Logins && !cloud.is_null() && (cloud.contains("alternatives") || (both && changed))) {
            const auto keep = ChoosePassword(id, value, cloud, choices);
            if (keep != cloud) publish(id, keep);
            continue;
        }
        if (!changed) continue;
        // The first join adopts existing preferences and matches duplicate
        // records. An offline, unchanged item never revives a deletion.
        if (both && group == History && !cloud.is_null()) {
            const auto combined = VisitUnion(cloud, value);
            if (combined != cloud) publish(id, combined);
        } else if (both && id[0] == 'f' && !cloud.is_null()) {
            if (value.at("last") > cloud.at("last")) publish(id, value);
        } else if (both && group == Passkeys && !cloud.is_null()) {
            if (value.at("key") != cloud.at("key") || value.at("prf") != cloud.at("prf") || value.at("handle") != cloud.at("handle"))
                throw Error("Conflicting passkeys have the same identifier. No changes were applied.");
            if (!first) publish(id, value);
        } else if ((!first || (group & (Logins | Passkeys))) && !(both && cloud.is_null() && before != checkpoint.baseline.end())) {
            if (both) ++result.conflicts;
            publish(id, value);
        }
    }
    if (categories & Preferences) DropLeftThemes(archive, publish);
    for (const auto& [id, row] : archive.rows) {
        if (!selected(id)) continue;
        if (row.value.is_null()) {
            if (local.contains(id)) ++result.received;
            continue;
        }
        if (Group(id) == Logins && row.value.contains("alternatives"))
            throw Error("Different passwords were saved at the same time. Open Sync on a device with that sign-in to choose one, or turn off password sync here.");
        desired[id] = row.value;
        if (!local.contains(id) || local.at(id) != row.value) ++result.received;
    }
    Materialize(result, input, desired, categories);
    size_t tabRecords = 0;
    MergeTabs(archive, input.tabs, categories & Tabs, device, result.sent || archive.seen.empty() || archive.heads > 1,
        [&](const std::string& id, const Json& value) {
            archive.rows[id] = {stamp, device, value};
            ++tabRecords;
        }, result.tabs);

    // Hash exactly what the platform will retain, including normalization
    // of imported history dates. A device limit is not a user deletion.
    result.next.initialized |= categories;
    const auto retained = Collect(result.snapshot, categories, result.next);
    for (const auto& [id, value] : retained)
        result.next.baseline[id] = Hash(value.dump());
    if (result.sent || tabRecords || archive.seen.empty() || archive.heads > 1) {
        archive.clock = stamp;
        archive.seen[device] = stamp;
    }
    result.next.seen = archive.seen;
    return result;
}
} // namespace summit::sync
