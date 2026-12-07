// The browser's data for extensions: chrome.history and chrome.bookmarks
// (#106), and the bookmark events. Shared by air/OS (BrowserWindowFeatures.cpp,
// over SharedProfile) and Android (SummitExtensionsJni.cpp, over its profile),
// so that both answer extensions alike.
#include "core/ExtensionBrowserData.h"

#include "core/Address.h"
#include "core/HistoryVisits.h"
#include "core/LinkPrivacy.h"
#include "core/PageLanguage.h"
#include <algorithm>
#include <cctype>
#include <ctime>
#include <set>
#include <sstream>

namespace summit {
nlohmann::json ClosedSessionJSON(const ClosedSession& session)
{
    auto tab = [&](const PageRecord& page, size_t index, uint64_t id) {
        return nlohmann::json({{"sessionId", std::to_string(id)}, {"url", page.url}, {"title", page.title},
            {"index", index}, {"windowId", -1}, {"active", false}, {"highlighted", false}, {"selected", false},
            {"pinned", false}, {"incognito", false}, {"discarded", false}, {"autoDiscardable", true}, {"groupId", -1}});
    };
    nlohmann::json result = {{"lastModified", session.time}};
    if (!session.window) {
        if (!session.tabs.empty()) result["tab"] = tab(session.tabs.front(), session.index, session.id);
        return result;
    }
    auto tabs = nlohmann::json::array();
    for (size_t i = 0; i < session.tabs.size(); ++i) {
        // A window's tabs are restored with it; their ids are the window's.
        auto item = tab(session.tabs[i], i, session.id);
        item.erase("sessionId");
        tabs.push_back(std::move(item));
    }
    result["window"] = {{"sessionId", std::to_string(session.id)}, {"tabs", std::move(tabs)}, {"type", "normal"},
        {"state", "normal"}, {"focused", false}, {"incognito", false}, {"alwaysOnTop", false}};
    return result;
}

namespace {
nlohmann::json HistoryItemJSONInternal(const PageRecord& page)
{
    const auto times = HistoryVisitTimes(page);
    const double last = times.empty() ? page.visited * 1000.0 : times.front() / 1000.0;
    return {
        {"id", std::to_string(std::hash<std::string>()(page.url))},
        {"url", page.url},
        {"title", page.title},
        {"lastVisitTime", last},
        {"visitCount", HistoryVisitCount(page)},
        // Visits typed in the address field (Firefox's transition 2).
        {"typedCount", std::count_if(page.visitTransitions.begin(), page.visitTransitions.end(), [](const auto& visit) { return visit.second == 2; })},
    };
}

nlohmann::json BookmarkJSON(const BookmarkNode& node, int64_t parent, size_t index, int depth)
{
    nlohmann::json item = {
        {"id", std::to_string(node.id)},
        {"parentId", std::to_string(parent)},
        {"index", index},
        {"title", node.separator ? std::string() : node.title},
        {"dateAdded", node.added * 1000.0},
        {"type", node.separator ? "separator" : node.folder ? "folder" : "bookmark"},
        // Chrome's: no account bookmarks in Summit, nor managed ones.
        {"syncing", false},
    };
    // Chrome 114's dateLastUsed: when a bookmark was last opened, which
    // Summit does not record; the time it was added stands in, as Chrome's
    // own value starts there.
    if (!node.folder && !node.separator) item["dateLastUsed"] = node.added * 1000.0;
    if (node.folder) {
        if (node.id == kBookmarksBarFolder) item["folderType"] = "bookmarks-bar";
        else if (node.id == kOtherBookmarksFolder) item["folderType"] = "other";
        if (node.modified) item["dateGroupModified"] = node.modified / 1000.0;
        if (depth) {
            auto children = nlohmann::json::array();
            for (size_t i = 0; i < node.children.size(); ++i)
                children.push_back(BookmarkJSON(node.children[i], node.id, i, depth - 1));
            item["children"] = std::move(children);
        }
    } else if (!node.separator)
        item["url"] = node.url;
    return item;
}

nlohmann::json BookmarkRootJSON(const Bookmarks& bookmarks, int depth)
{
    nlohmann::json root = {{"id", "0"}, {"title", ""}, {"dateAdded", 0}, {"type", "folder"}, {"syncing", false}};
    if (depth)
        root["children"] = {BookmarkJSON(bookmarks.Bar(), 0, 0, depth - 1), BookmarkJSON(bookmarks.Other(), 0, 1, depth - 1)};
    return root;
}

// A node and where it is; the root and the two fixed folders have parent 0.
std::optional<nlohmann::json> FindBookmarkJSON(const Bookmarks& bookmarks, int64_t id, int depth)
{
    if (!id) return BookmarkRootJSON(bookmarks, depth);
    const auto* node = bookmarks.Find(id);
    if (!node) return std::nullopt;
    size_t index = 0;
    const auto* parent = bookmarks.Parent(id, &index);
    if (!parent) index = id == kBookmarksBarFolder ? 0 : 1;
    return BookmarkJSON(*node, parent ? parent->id : 0, index, depth);
}

std::optional<int64_t> BookmarkID(const std::string& text)
{
    if (text.empty() || text.size() > 18 || !std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isdigit(c); }))
        return std::nullopt;
    return std::stoll(text);
}

std::string LowerText(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
    return text;
}

void EachBookmark(const BookmarkNode& folder, const std::function<void(const BookmarkNode&, int64_t, size_t)>& visit)
{
    for (size_t i = 0; i < folder.children.size(); ++i) {
        visit(folder.children[i], folder.id, i);
        if (folder.children[i].folder) EachBookmark(folder.children[i], visit);
    }
}


BookmarkEntries BookmarkSnapshot(const Bookmarks& bookmarks)
{
    BookmarkEntries entries;
    for (const auto* folder : {&bookmarks.Bar(), &bookmarks.Other()}) {
        EachBookmark(*folder, [&](const BookmarkNode& node, int64_t parent, size_t index) {
            entries[node.id] = {parent, index, node.title, node.url, BookmarkJSON(node, parent, index, 0)};
        });
    }
    return entries;
}

// A node of entries with its children, as onRemoved reports a folder.
nlohmann::json BookmarkTreeJSON(const BookmarkEntries& entries, const std::multimap<int64_t, int64_t>& children, int64_t id)
{
    auto node = entries.at(id).node;
    if (node.value("type", std::string()) != "folder") return node;
    std::vector<int64_t> inside;
    for (auto [it, end] = children.equal_range(id); it != end; ++it) inside.push_back(it->second);
    std::sort(inside.begin(), inside.end(), [&](int64_t a, int64_t b) { return entries.at(a).index < entries.at(b).index; });
    auto list = nlohmann::json::array();
    for (auto child : inside) list.push_back(BookmarkTreeJSON(entries, children, child));
    node["children"] = std::move(list);
    return node;
}

} // namespace

nlohmann::json HistoryItemJSON(const PageRecord& page)
{
    return HistoryItemJSONInternal(page);
}

BrowserDataAnswer ExtensionHistoryCommand(ProfileStore& store, const std::string& method, const std::string& argumentText)
{
    BrowserDataAnswer answer;
    const auto arguments = nlohmann::json::parse(argumentText.empty() ? std::string("{}") : argumentText, nullptr, false);
    if (arguments.is_discarded() || !arguments.is_object()) { return BrowserDataAnswer::Failure(BrowserDataAnswer::Status::BadValue); }
    auto respond = [&](const nlohmann::json& data) { answer.data = data.dump(); };
    auto removed = [&](bool all, const std::vector<std::string>& urls) {
        if (all || !urls.empty())
            answer.historyEvents.emplace_back("removed", nlohmann::json({{"allHistory", all}, {"urls", urls}}).dump());
    };
    const double now = HistoryNowMicroseconds() / 1000.0;
    if (method == "search") {
        // Every word of the text in the address or title, as in Chrome.
        std::vector<std::string> words;
        {
            std::istringstream stream(LowerText(arguments.value("text", std::string())));
            for (std::string word; stream >> word;) words.push_back(word);
        }
        // Chrome's defaults: the last 24 hours, at most 100 items.
        const double start = arguments.value("startTime", now - 24 * 3600 * 1000.0);
        const double end = arguments.value("endTime", now);
        const size_t limit = static_cast<size_t>(std::clamp(arguments.value("maxResults", 100.0), 0.0, 100000.0));
        std::vector<nlohmann::json> found;
        store.Read([&](const Profile& profile) {
            for (const auto& page : profile.history) {
                auto item = HistoryItemJSON(page);
                const double last = item["lastVisitTime"];
                if (last < start || last > end) continue;
                if (!words.empty()) {
                    const std::string haystack = LowerText(page.url + "\n" + page.title);
                    if (!std::all_of(words.begin(), words.end(), [&](const std::string& word) { return haystack.find(word) != std::string::npos; }))
                        continue;
                }
                found.push_back(std::move(item));
            }
        });
        // Most recently visited first.
        std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a["lastVisitTime"].template get<double>() > b["lastVisitTime"].template get<double>(); });
        auto items = nlohmann::json::array();
        for (size_t i = 0; i < found.size() && i < limit; ++i) items.push_back(std::move(found[i]));
        respond(items);
    } else if (method == "getVisits") {
        const std::string url = arguments.value("url", std::string());
        auto visits = nlohmann::json::array();
        store.Read([&](const Profile& profile) {
            for (const auto& page : profile.history) {
                if (page.url != url) continue;
                const auto id = std::to_string(std::hash<std::string>()(page.url));
                // Chrome's TransitionType for the visit's Firefox type.
                auto transition = [&](int64_t time) {
                    for (const auto& [visitTime, type] : page.visitTransitions) {
                        if (visitTime != time) continue;
                        switch (type) {
                            case 2: return "typed";
                            case 3: return "auto_bookmark";
                            case 4: return "auto_subframe";
                            case 8: return "manual_subframe";
                            case 9: return "reload";
                            default: return "link";
                        }
                    }
                    return "link";
                };
                auto referrer = [&](int64_t time) {
                    for (const auto& [visitTime, from] : page.visitReferrers)
                        if (visitTime == time) return std::to_string(from);
                    return std::string("0");
                };
                for (auto time : HistoryVisitTimes(page))
                    visits.push_back({{"id", id}, {"visitId", std::to_string(time)}, {"visitTime", time / 1000.0}, {"referringVisitId", referrer(time)}, {"transition", transition(time)}, {"isLocal", true}});
                if (visits.empty() && page.visited)
                    visits.push_back({{"id", id}, {"visitId", std::to_string(page.visited)}, {"visitTime", page.visited * 1000.0}, {"referringVisitId", "0"}, {"transition", "link"}, {"isLocal", true}});
                break;
            }
        });
        respond(visits);
    } else if (method == "addUrl") {
        PageRecord page { arguments.value("url", std::string()), arguments.value("title", std::string()) };
        if (page.url.empty()) { return BrowserDataAnswer::Failure(BrowserDataAnswer::Status::BadValue); }
        std::optional<PageRecord> recorded;
        const double time = arguments.value("visitTime", now);
        // Chrome's TransitionType as Firefox's numbers, which Summit keeps.
        static const std::map<std::string, uint32_t> transitions {
            {"link", 1}, {"typed", 2}, {"auto_bookmark", 3}, {"auto_subframe", 4}, {"manual_subframe", 8}, {"reload", 9},
            {"generated", 2}, {"auto_toplevel", 1}, {"form_submit", 1}, {"keyword", 2}, {"keyword_generated", 2}};
        const auto transition = transitions.find(arguments.value("transition", std::string("link")));
        const uint32_t type = transition == transitions.end() ? 1 : transition->second;
        store.Change(ProfileStore::Kind::History, [&](Profile& profile) -> bool {
            if (!profile.VisitWithTransitionAt(page, type, static_cast<int64_t>(time * 1000))) return false;
            for (const auto& entry : profile.history) {
                if (entry.url == page.url) { recorded = entry; break; }
            }
            return true;
        });
        if (recorded) answer.historyEvents.emplace_back("visited", HistoryItemJSON(*recorded).dump());
        respond(nullptr);
    } else if (method == "deleteUrl") {
        const std::string url = arguments.value("url", std::string());
        bool erased = false;
        store.Change(ProfileStore::Kind::History, [&](Profile& profile) -> bool {
            auto removedSessions = profile.ForgetClosedPages([&](const PageRecord& page, int64_t) { return page.url == url; });
            erased = std::erase_if(profile.history, [&](const PageRecord& page) { return page.url == url; }) > 0;
            return erased || removedSessions;
        });
        if (erased) removed(false, { url });
        respond(nullptr);
    } else if (method == "deleteRange") {
        // The visits in the range only; a page goes when none is left (and
        // only those pages are reported, as in Chrome).
        const double start = arguments.value("startTime", 0.0), end = arguments.value("endTime", 0.0);
        std::vector<std::string> urls;
        bool changed = false;
        store.Change(ProfileStore::Kind::History, [&](Profile& profile) -> bool {
            changed = profile.ForgetVisitsBetween(static_cast<int64_t>(start * 1000), static_cast<int64_t>(end * 1000), urls);
            return changed;
        });
        removed(false, urls);
        respond(nullptr);
    } else if (method == "deleteAll") {
        store.ClearHistory();
        removed(true, { });
        respond(nullptr);
    } else if (method == "topSites") {
        // chrome.topSites.get and Firefox's topSites.get (#394): the web
        // pages visited most, then most recently. Firefox's options: limit
        // (default 12), onePerDomain (default true).
        const size_t limit = static_cast<size_t>(std::clamp(arguments.value("limit", 12.0), 1.0, 100.0));
        const bool onePerDomain = arguments.value("onePerDomain", true);
        std::vector<const PageRecord*> pages;
        auto items = nlohmann::json::array();
        store.Read([&](const Profile& profile) {
            for (const auto& page : profile.history) {
                if (page.url.rfind("http://", 0) && page.url.rfind("https://", 0)) continue;
                pages.push_back(&page);
            }
            std::stable_sort(pages.begin(), pages.end(), [](const PageRecord* a, const PageRecord* b) {
                const int aVisits = std::max(a->visits, 1), bVisits = std::max(b->visits, 1);
                return aVisits != bVisits ? aVisits > bVisits : a->visited > b->visited;
            });
            std::set<std::string> hosts;
            for (const auto* page : pages) {
                if (items.size() >= limit) break;
                if (onePerDomain && !hosts.insert(linkprivacy::HostOf(page->url)).second) continue;
                items.push_back({{"url", page->url}, {"title", page->title.empty() ? page->url : page->title}, {"type", "url"}});
            }
        });
        respond(items);
    } else
        return BrowserDataAnswer::Failure(BrowserDataAnswer::Status::NotSupported);
    return answer;
}

nlohmann::json ReadingListEntryJSON(const ReadingListItem& item)
{
    const int64_t updated = std::max(item.added, item.read);
    return {{"url", item.url}, {"title", item.title}, {"hasBeenRead", item.read != 0},
        {"creationTime", item.added * 1000.0}, {"lastUpdateTime", updated * 1000.0}};
}

ReadingListCommandResult ExtensionReadingListCommand(ProfileStore& store, const std::string& method, const std::string& argumentText, int64_t now)
{
    ReadingListCommandResult result;
    auto& answer = result.answer;
    const auto arguments = nlohmann::json::parse(argumentText.empty() ? std::string("{}") : argumentText, nullptr, false);
    if (arguments.is_discarded() || !arguments.is_object()) {
        answer = BrowserDataAnswer::Failure(BrowserDataAnswer::Status::BadValue);
        return result;
    }
    auto fail = [&](const char* error) {
        answer.status = BrowserDataAnswer::Status::BadValue;
        answer.error = error;
        return result;
    };
    auto text = [&](const char* key) -> std::optional<std::string> {
        const auto found = arguments.find(key);
        if (found == arguments.end() || !found->is_string()) return std::nullopt;
        return found->get<std::string>();
    };
    auto flag = [&](const char* key) -> std::optional<bool> {
        const auto found = arguments.find(key);
        if (found == arguments.end() || !found->is_boolean()) return std::nullopt;
        return found->get<bool>();
    };
    const auto url = text("url");
    const auto title = text("title");
    const auto read = flag("hasBeenRead");
    if (method == "query") {
        auto entries = nlohmann::json::array();
        store.Read([&](const Profile& profile) {
            for (const auto& item : profile.readingList) {
                if (url && !SameReadingListPage(item.url, *url)) continue;
                if (title && item.title != *title) continue;
                if (read && (item.read != 0) != *read) continue;
                entries.push_back(ReadingListEntryJSON(item));
            }
        });
        answer.data = entries.dump();
        return result;
    }
    if (method != "addEntry" && method != "removeEntry" && method != "updateEntry") {
        answer = BrowserDataAnswer::Failure(BrowserDataAnswer::Status::NotSupported);
        return result;
    }
    if (!url || !IsReadingListURL(*url)) return fail("URL is not valid.");
    if (method == "addEntry") {
        if (!title || !read) return fail("The entry needs a url, a title and hasBeenRead.");
        bool duplicate = false;
        std::vector<std::string> dropped;
        store.Change(ProfileStore::Kind::ReadingList, [&](Profile& profile) -> bool {
            if (FindReadingListURL(profile.readingList, *url)) {
                duplicate = true;
                return false;
            }
            const auto id = AddToReadingList(profile.readingList, *url, *title, now, &dropped);
            if (id.empty()) return false;
            if (*read)
                if (auto* item = FindReadingListItem(profile.readingList, id)) item->read = now;
            return true;
        });
        if (duplicate) return fail("Duplicate URL.");
        result.removed = std::move(dropped);
        return result;
    }
    if (method == "updateEntry" && !title && !read) return fail("At least one of `title` or `hasBeenRead` must be provided.");
    bool found = false;
    store.Change(ProfileStore::Kind::ReadingList, [&](Profile& profile) -> bool {
        auto& list = profile.readingList;
        const auto item = std::find_if(list.begin(), list.end(), [&](const ReadingListItem& entry) { return SameReadingListPage(entry.url, *url); });
        if (item == list.end()) return false;
        found = true;
        if (method == "removeEntry") {
            result.removed.push_back(item->id);
            list.erase(item);
            return true;
        }
        bool changed = false;
        if (title && item->title != *title) {
            item->title = *title;
            changed = true;
        }
        if (read && (item->read != 0) != *read) {
            item->read = *read ? now : 0;
            changed = true;
        }
        return changed;
    });
    if (!found) return fail("URL not found.");
    return result;
}

std::vector<std::pair<std::string, nlohmann::json>> ReadingListChangeReporter::Changes(const std::vector<ReadingListItem>& list)
{
    std::map<std::string, nlohmann::json> current;
    for (const auto& item : list)
        current.emplace(item.id, ReadingListEntryJSON(item));
    std::vector<std::pair<std::string, nlohmann::json>> events;
    if (fReported) {
        for (const auto& [id, entry] : *fReported) {
            if (!current.count(id)) events.emplace_back("removed", entry);
        }
        for (const auto& [id, entry] : current) {
            const auto before = fReported->find(id);
            if (before == fReported->end()) events.emplace_back("added", entry);
            // Only what extensions see: the offline copy is not.
            else if (before->second != entry) events.emplace_back("updated", entry);
        }
    }
    fReported = std::move(current);
    return events;
}

BrowserDataAnswer ExtensionBookmarksCommand(ProfileStore& store, const std::string& method, const std::string& argumentText)
{
    BrowserDataAnswer answer;
    const auto arguments = nlohmann::json::parse(argumentText.empty() ? std::string("{}") : argumentText, nullptr, false);
    if (arguments.is_discarded() || !arguments.is_object()) { return BrowserDataAnswer::Failure(BrowserDataAnswer::Status::BadValue); }
    auto respond = [&](const nlohmann::json& data) { answer.data = data.dump(); };
    auto fail = [&](const char* error) {
        answer.status = BrowserDataAnswer::Status::BadValue;
        answer.data = "null";
        answer.error = error;
    };
    auto argument = [&](const char* key) { return BookmarkID(arguments.value(key, std::string())); };
    const auto id = argument("id");
    if (method == "getTree") {
        respond(nlohmann::json::array({ReadProfile(store, [](const Profile& profile) { return BookmarkRootJSON(profile.bookmarks, 64); })}));
    } else if (method == "get" || method == "getChildren" || method == "getSubTree") {
        std::vector<int64_t> ids;
        if (method == "get") {
            for (const auto& value : arguments.value("ids", nlohmann::json::array())) {
                const auto parsed = value.is_string() ? BookmarkID(value.get<std::string>()) : std::nullopt;
                if (!parsed) { fail("Can't find bookmark for id."); return answer; }
                ids.push_back(*parsed);
            }
        } else if (id)
            ids.push_back(*id);
        auto items = nlohmann::json::array();
        bool found = !ids.empty();
        store.Read([&](const Profile& profile) {
            for (auto each : ids) {
                auto item = FindBookmarkJSON(profile.bookmarks, each, method == "get" ? 0 : method == "getChildren" ? 1 : 64);
                if (!item) { found = false; return; }
                if (method == "getChildren") items = item->value("children", nlohmann::json::array());
                else items.push_back(std::move(*item));
            }
        });
        if (!found) fail("Can't find bookmark for id.");
        else respond(items);
    } else if (method == "getRecent") {
        const size_t count = static_cast<size_t>(std::clamp(arguments.value("numberOfItems", 1.0), 1.0, 100000.0));
        std::vector<std::pair<int64_t, nlohmann::json>> found;
        store.Read([&](const Profile& profile) {
            for (const auto* folder : {&profile.bookmarks.Bar(), &profile.bookmarks.Other()}) {
                EachBookmark(*folder, [&](const BookmarkNode& node, int64_t parent, size_t index) {
                    if (!node.folder && !node.separator) found.emplace_back(node.added, BookmarkJSON(node, parent, index, 0));
                });
            }
        });
        std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        auto items = nlohmann::json::array();
        for (size_t i = 0; i < found.size() && i < count; ++i) items.push_back(std::move(found[i].second));
        respond(items);
    } else if (method == "search") {
        // Every word of query in the title or address; url and title match exactly.
        std::vector<std::string> words;
        {
            std::istringstream stream(LowerText(arguments.value("query", std::string())));
            for (std::string word; stream >> word;) words.push_back(word);
        }
        const bool byURL = arguments.contains("url"), byTitle = arguments.contains("title");
        const std::string url = arguments.value("url", std::string()), title = arguments.value("title", std::string());
        auto items = nlohmann::json::array();
        store.Read([&](const Profile& profile) {
            for (const auto* folder : {&profile.bookmarks.Bar(), &profile.bookmarks.Other()}) {
                EachBookmark(*folder, [&](const BookmarkNode& node, int64_t parent, size_t index) {
                    if (node.separator || (byURL && (node.folder || node.url != url)) || (byTitle && node.title != title)) return;
                    if (!words.empty()) {
                        const std::string haystack = LowerText(node.title + "\n" + node.url);
                        for (const auto& word : words)
                            if (haystack.find(word) == std::string::npos) return;
                    }
                    if (words.empty() && !byURL && !byTitle) return;
                    items.push_back(BookmarkJSON(node, parent, index, 0));
                });
            }
        });
        respond(items);
    } else if (method == "create" || method == "move" || method == "update" || method == "remove" || method == "removeTree") {
        if (method != "create" && !id) { fail("Can't find bookmark for id."); return answer; }
        const char* error = nullptr;
        int64_t target = id.value_or(0);
        const size_t index = arguments.contains("index") ? static_cast<size_t>(arguments.value("index", 0.0)) : kBookmarkEnd;
        store.Change(ProfileStore::Kind::Bookmarks, [&](Profile& profile) -> bool {
            auto& bookmarks = profile.bookmarks;
            const auto* node = target ? bookmarks.Find(target) : nullptr;
            if (method != "create" && !node) { error = "Can't find bookmark for id."; return false; }
            const bool fixed = target == kBookmarksBarFolder || target == kOtherBookmarksFolder;
            if (method == "create") {
                const auto parent = arguments.contains("parentId") ? argument("parentId") : std::optional<int64_t>(kOtherBookmarksFolder);
                const auto* folder = parent ? bookmarks.Find(*parent) : nullptr;
                if (!folder || !folder->folder) { error = "Can't find parent bookmark for id."; return false; }
                const std::string title = arguments.value("title", std::string());
                // Firefox's type (#386): "separator" makes a separator, "folder" a folder even with an address.
                const std::string type = arguments.value("type", std::string());
                if (type == "separator") {
                    target = bookmarks.AddSeparator(*parent, index, std::time(nullptr));
                    if (!target) { error = "Can't create the separator: the folder is full."; return false; }
                    return true;
                }
                if (arguments.contains("url") && type != "folder") {
                    const std::string url = arguments.value("url", std::string());
                    if (!IsBookmarkableURL(url)) { error = "Invalid URL."; return false; }
                    target = bookmarks.Add({url, title}, *parent, index, std::time(nullptr));
                } else
                    target = bookmarks.AddFolder(*parent, title, index, std::time(nullptr));
                if (!target) { error = "Can't create the bookmark: the folder is full."; return false; }
                return true;
            }
            if (fixed) { error = "Can't modify the root bookmark folders."; return false; }
            if (method == "move") {
                const auto parent = arguments.contains("parentId") ? argument("parentId") : std::nullopt;
                const auto* current = bookmarks.Parent(target);
                const int64_t folder = parent.value_or(current ? current->id : 0);
                const auto* destination = bookmarks.Find(folder);
                if (!destination || !destination->folder) { error = "Can't find parent bookmark for id."; return false; }
                for (int64_t inside = folder; inside; ) {
                    if (inside == target) { error = "Can't move a folder into itself."; return false; }
                    const auto* up = bookmarks.Parent(inside);
                    inside = up ? up->id : 0;
                }
                return bookmarks.Move(target, folder, index) ? true : false;
            }
            if (method == "update") {
                std::string url = arguments.value("url", node->url);
                if (node->folder && arguments.contains("url")) { error = "Can't set URL of a bookmark folder."; return false; }
                if (!node->folder && !IsBookmarkableURL(url)) { error = "Invalid URL."; return false; }
                return bookmarks.Edit(target, arguments.value("title", node->title), url) ? true : false;
            }
            if (method == "remove" && node->folder && !node->children.empty()) { error = "Can't remove non-empty folder (use recursive to force)."; return false; }
            return bookmarks.Remove(target) ? true : false;
        });
        if (error) { fail(error); return answer; }
        // Extensions hear of the change before the answer arrives, as in
        // Chrome: the host reports the changes (BookmarkChangeReporter) first.
        answer.bookmarksChanged = true;
        if (method == "remove" || method == "removeTree") { respond(nullptr); return answer; }
        auto item = ReadProfile(store, [&](const Profile& profile) { return FindBookmarkJSON(profile.bookmarks, target, 0); });
        respond(item ? *item : nlohmann::json());
    } else
        return BrowserDataAnswer::Failure(BrowserDataAnswer::Status::NotSupported);
    return answer;
}

ExtensionSearch ExtensionSearchCommand(const std::string& method, const std::string& argumentText)
{
    ExtensionSearch search;
    const auto arguments = nlohmann::json::parse(argumentText.empty() ? std::string("{}") : argumentText, nullptr, false);
    if (arguments.is_discarded() || !arguments.is_object()) {
        search.answer = BrowserDataAnswer::Failure(BrowserDataAnswer::Status::BadValue);
        return search;
    }
    auto fail = [&](const char* error) {
        search.answer.status = BrowserDataAnswer::Status::BadValue;
        search.answer.error = error;
        return search;
    };
    const auto& current = CurrentSearchEngine();
    if (method == "get") {
        auto engines = nlohmann::json::array();
        for (const auto& engine : SearchEngines()) {
            const auto& prefix = engine.urlTemplate;
            engines.push_back({{"name", engine.name}, {"isDefault", engine.id == current.id},
                {"favIconUrl", prefix.substr(0, prefix.find('/', 8)) + "/favicon.ico"}});
        }
        search.answer.data = engines.dump();
        return search;
    }
    if (method != "query" && method != "search") {
        search.answer = BrowserDataAnswer::Failure(BrowserDataAnswer::Status::NotSupported);
        return search;
    }
    // Firefox names the engine as search.get() does; Summit's ids work too.
    auto engine = current;
    if (arguments.contains("engine")) {
        const std::string name = LowerText(arguments.value("engine", std::string()));
        const auto available = SearchEngines();
        auto found = std::find_if(available.begin(), available.end(), [&](const auto& each) {
            return name == LowerText(each.name) || name == LowerText(each.id);
        });
        if (found == available.end()) return fail("No search engine with that name.");
        engine = *found;
    }
    const std::string text = Trim(arguments.value("text", std::string()));
    if (text.empty()) return fail("The search text is empty.");
    search.url = engine.URL(text);
    search.disposition = arguments.value("disposition", std::string("CURRENT_TAB"));
    return search;
}

std::string ExtensionDetectLanguageAnswer(std::string_view text)
{
    const auto detected = DetectTextLanguages(text);
    auto languages = nlohmann::json::array();
    for (const auto& [language, percentage] : detected.languages)
        languages.push_back({{"language", language}, {"percentage", percentage}});
    return nlohmann::json({{"isReliable", detected.reliable}, {"languages", languages}}).dump();
}

std::vector<BookmarkChangeReporter::Event> BookmarkChangeReporter::Changes(const Bookmarks& bookmarks)
{
    std::vector<Event> events;
    auto now = BookmarkSnapshot(bookmarks);
    if (!fReported) {
        fReported = std::move(now);
        return events;
    }
    const auto& before = *fReported;
    // Removed: only the top of a removed folder, as in Chrome.
    std::optional<std::multimap<int64_t, int64_t>> children;
    for (const auto& [id, entry] : before) {
        if (now.contains(id) || (before.contains(entry.parent) && !now.contains(entry.parent))) continue;
        if (!children) {
            children.emplace();
            for (const auto& [child, item] : before) children->emplace(item.parent, child);
        }
        events.push_back({"removed", id, nlohmann::json({{"parentId", std::to_string(entry.parent)}, {"index", entry.index},
            {"node", BookmarkTreeJSON(before, *children, id)}})});
    }
    // Moved: a new folder, or out of order with the siblings that stayed
    // (those off the longest run kept in their old order).
    std::map<int64_t, std::vector<int64_t>> stayed;
    for (const auto& [id, entry] : now) {
        auto old = before.find(id);
        if (old == before.end()) continue;
        if (old->second.parent != entry.parent)
            events.push_back({"moved", id, nlohmann::json({{"parentId", std::to_string(entry.parent)}, {"index", entry.index},
                {"oldParentId", std::to_string(old->second.parent)}, {"oldIndex", old->second.index}})});
        else
            stayed[entry.parent].push_back(id);
    }
    for (auto& [parent, ids] : stayed) {
        std::sort(ids.begin(), ids.end(), [&](int64_t a, int64_t b) { return now.at(a).index < now.at(b).index; });
        // Longest increasing run of old indexes, by patience sorting.
        std::vector<size_t> tails, previous(ids.size(), SIZE_MAX), tailAt;
        for (size_t i = 0; i < ids.size(); ++i) {
            const size_t old = before.at(ids[i]).index;
            auto at = std::lower_bound(tails.begin(), tails.end(), old) - tails.begin();
            if (at == static_cast<ptrdiff_t>(tails.size())) { tails.push_back(old); tailAt.push_back(i); }
            else { tails[at] = old; tailAt[at] = i; }
            if (at) previous[i] = tailAt[at - 1];
        }
        std::set<size_t> kept;
        for (size_t i = tailAt.empty() ? SIZE_MAX : tailAt.back(); i != SIZE_MAX; i = previous[i]) kept.insert(i);
        for (size_t i = 0; i < ids.size(); ++i) {
            if (kept.contains(i)) continue;
            const auto& entry = now.at(ids[i]);
            events.push_back({"moved", ids[i], nlohmann::json({{"parentId", std::to_string(parent)}, {"index", entry.index},
                {"oldParentId", std::to_string(parent)}, {"oldIndex", before.at(ids[i]).index}})});
        }
    }
    for (const auto& [id, entry] : now) {
        auto old = before.find(id);
        if (old == before.end()) {
            events.push_back({"created", id, entry.node});
        } else if (old->second.title != entry.title || old->second.url != entry.url) {
            nlohmann::json info = {{"title", entry.title}};
            if (!entry.url.empty()) info["url"] = entry.url;
            events.push_back({"changed", id, std::move(info)});
        }
    }
    fReported = std::move(now);
    return events;
}

} // namespace summit
