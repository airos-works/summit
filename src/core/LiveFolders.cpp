#include "LiveFolders.h"

#include "Address.h"
#include "Feeds.h"
#include "HTMLCharacterReferences.h"
#include "PageScriptText.h"
#include "TabOrganizer.h"

#include <algorithm>
#include <cctype>
#include <limits>
#include <set>

namespace summit::live {

namespace {

using json = nlohmann::json;

std::string Encode(std::string_view text)
{
    static const char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : text) {
        if (std::isalnum(c) && c < 0x80) out += static_cast<char>(c);
        else if (c == '-' || c == '_' || c == '.' || c == '~') out += static_cast<char>(c);
        else { out += '%'; out += kHex[c >> 4]; out += kHex[c & 15]; }
    }
    return out;
}

std::string Trim(std::string text)
{
    text.erase(0, std::min(text.find_first_not_of(" \t\r\n"), text.size()));
    text.erase(text.find_last_not_of(" \t\r\n") + 1);
    return text;
}

bool HostName(std::string_view host)
{
    const size_t colon = host.find(':');
    const auto name = host.substr(0, colon);
    if (colon != std::string_view::npos && (host.size() - colon < 2 || host.size() - colon > 6 || host.find_first_not_of("0123456789", colon + 1) != std::string_view::npos)) return false;
    return !name.empty() && name.size() <= 253 && name.front() != '.' && name.front() != '-' && name.back() != '.' && name.find("..") == std::string_view::npos
        && name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.-") == std::string_view::npos;
}

std::string Host(const Folder& folder) { return folder.service == Service::GitHub ? "github.com" : folder.host.empty() ? "gitlab.com" : folder.host; }

struct QueryFlags {
    bool choosesState = false;
    bool needsSignIn = false;
    bool choosesDrafts = false;
};

// Only inspect qualifiers that affect our defaults. Leave the search text
// and the meaning of grouped expressions to GitHub.
QueryFlags GitHubFlags(std::string query)
{
    for (auto& c : query)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    QueryFlags flags;
    bool quoted = false;
    for (size_t start = 0, i = 0; i <= query.size(); ++i) {
        if (i < query.size()) {
            if (quoted && query[i] == '\\' && i + 1 < query.size()) { ++i; continue; }
            if (query[i] == '"') quoted = !quoted;
            if (quoted || std::string_view(" \t\r\n()").find(query[i]) == std::string_view::npos) continue;
        }
        auto token = std::string_view(query).substr(start, i - start);
        start = i + 1;
        if (token.starts_with('-')) token.remove_prefix(1);
        const auto colon = token.find(':');
        if (colon == std::string_view::npos) continue;
        const auto key = token.substr(0, colon);
        auto value = token.substr(colon + 1);
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
            value = value.substr(1, value.size() - 2);
        if (value.empty()) continue;
        if (key == "draft") flags.choosesDrafts = true;
        if (key == "state" || key == "closed" || key == "merged" || key == "reason"
            || (key == "is" && (value == "open" || value == "closed" || value == "merged" || value == "unmerged")))
            flags.choosesState = true;
        if (value == "@me" && (key == "author" || key == "assignee" || key == "mentions" || key == "commenter"
            || key == "involves" || key == "reviewed-by" || key == "review-requested" || key == "user-review-requested"))
            flags.needsSignIn = true;
    }
    return flags;
}

// A search that says "draft:true" itself means it.
bool HidesDrafts(const Folder& folder)
{
    return folder.hideDrafts && folder.kind == Kind::Pulls && !(folder.service == Service::GitHub && folder.list == List::Query && GitHubFlags(folder.query).choosesDrafts);
}

std::string Search(const Folder& folder)
{
    std::string kind = folder.kind == Kind::Pulls ? "is:pr " : "is:issue ";
    if (HidesDrafts(folder)) kind += "draft:false ";
    switch (folder.list) {
    case List::Mine: return kind + "is:open archived:false author:@me";
    case List::Reviews: return kind + "is:open archived:false review-requested:@me";
    case List::Assigned: return kind + "is:open archived:false assignee:@me";
    case List::Query: break;
    }
    return kind + (GitHubFlags(folder.query).choosesState ? "" : "is:open ") + folder.query;
}

// Decode the text on either side of each highlight separately. A title
// containing a literal "&lt;em&gt;" or "&<em>amp;</em>" stays literal.
std::string PlainTitle(std::string_view html)
{
    std::string text;
    size_t start = 0;
    for (size_t i = html.find('<'); i != html.npos; i = html.find('<', i + 1)) {
        for (std::string_view tag : { "<em>", "</em>", "<mark>", "</mark>" }) {
            if (!html.substr(i).starts_with(tag)) continue;
            text += references::Decode(html.substr(start, i - start), references::Context::Text);
            start = i + tag.size();
            break;
        }
    }
    text += references::Decode(html.substr(start), references::Context::Text);
    return CleanTabName(text);
}

const json* At(const json& object, std::initializer_list<const char*> path)
{
    const json* at = &object;
    for (const char* key : path) {
        if (!at->is_object()) return nullptr;
        const auto next = at->find(key);
        if (next == at->end()) return nullptr;
        at = &*next;
    }
    return at;
}

std::string Text(const json& object, std::initializer_list<const char*> path)
{
    const auto* found = At(object, path);
    return found && found->is_string() ? found->get<std::string>() : std::string();
}

int64_t Number(const json& object, std::initializer_list<const char*> path)
{
    const auto* found = At(object, path);
    return found && found->is_number_integer() ? found->get<int64_t>() : 0;
}

bool RepositoryPart(const std::string& text)
{
    return !text.empty() && text.size() <= 100 && text != "." && text != ".."
        && text.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") == std::string::npos;
}

bool ReadGitHub(const Folder& folder, State& state, const json& answer)
{
    // The search page's data sits under its route's name.
    const auto* payload = At(answer, { "payload" });
    const json* found = nullptr;
    if (payload && payload->is_object()) {
        if (At(*payload, { "results" })) found = payload;
        for (const auto& item : payload->items())
            if (!found && item.value().is_object() && item.value().contains("results")) found = &item.value();
    }
    if (!found || !(*found)["results"].is_array()) return false;
    const auto* signedIn = At(*found, { "logged_in" });
    if (folder.list != List::Query || GitHubFlags(folder.query).needsSignIn)
        if (signedIn && signedIn->is_boolean() && !signedIn->get<bool>()) { state.status = State::Status::SignedOut; return true; }
    const auto& results = (*found)["results"];
    std::vector<Row> rows;
    std::set<std::string> seen;
    for (const auto& item : results) {
        const auto owner = Text(item, { "repo", "repository", "owner_login" }), name = Text(item, { "repo", "repository", "name" });
        const auto number = Number(item, { "number" });
        if (!RepositoryPart(owner) || !RepositoryPart(name) || number <= 0) return false;
        Row row;
        row.place = owner + "/" + name + " #" + std::to_string(number);
        auto key = row.place;
        for (auto& c : key)
            if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (!seen.insert(std::move(key)).second || rows.size() >= kMaxRows) continue;
        row.title = PlainTitle(Text(item, { "hl_title" }));
        row.url = "https://github.com/" + owner + "/" + name + (folder.kind == Kind::Pulls ? "/pull/" : "/issues/") + std::to_string(number);
        const auto condition = Text(item, { "state" });
        row.state = condition == "draft" ? Row::State::Draft : condition == "merged" ? Row::State::Merged : condition == "closed" ? Row::State::Closed : Row::State::Open;
        row.author = CleanTabName(Text(item, { "author_name" }));
        row.comments = int(std::clamp<int64_t>(Number(item, { "num_comments" }), 0, 1000000));
        if (row.title.empty()) row.title = row.place;
        rows.push_back(std::move(row));
    }
    // Count known distinct rows plus results on pages we haven't seen.
    const auto total = std::min<uint64_t>(std::max<int64_t>(Number(*found, { "result_count" }), 0), std::numeric_limits<size_t>::max());
    state.more = seen.size() - rows.size() + (total > results.size() ? size_t(total) - results.size() : 0);
    state.rows = std::move(rows);
    state.status = State::Status::Listed;
    return true;
}

bool ReadGitLab(const Folder& folder, State& state, const json& answer)
{
    if (!answer.is_array()) return false;
    std::vector<Row> rows;
    std::set<std::string> seen;
    const auto base = "https://" + Host(folder) + "/";
    for (const auto& item : answer) {
        Row row;
        row.url = Text(item, { "web_url" });
        // Only pages of the server that was asked.
        if (!row.url.starts_with(base) || WebActionURL(row.url).empty()) return false;
        if (!seen.insert(row.url).second || rows.size() >= kMaxRows) continue;
        row.title = CleanTabName(Text(item, { "title" }));
        row.place = CleanTabName(Text(item, { "references", "full" }));
        row.author = CleanTabName(Text(item, { "author", "username" }));
        row.comments = int(std::clamp<int64_t>(Number(item, { "user_notes_count" }), 0, 1000000));
        const auto condition = Text(item, { "state" });
        const auto* draft = At(item, { "draft" });
        row.state = condition == "merged" ? Row::State::Merged : condition == "closed" ? Row::State::Closed
            : draft && draft->is_boolean() && draft->get<bool>() ? Row::State::Draft : Row::State::Open;
        if (row.title.empty()) row.title = row.place;
        rows.push_back(std::move(row));
    }
    state.more = seen.size() - rows.size();
    state.rows = std::move(rows);
    state.status = State::Status::Listed;
    return true;
}

const char* ListName(List list)
{
    switch (list) {
    case List::Reviews: return "reviews";
    case List::Assigned: return "assigned";
    case List::Query: return "query";
    case List::Mine: break;
    }
    return "mine";
}

} // namespace

const char* StateName(Row::State state)
{
    switch (state) {
    case Row::State::Draft: return "Draft";
    case Row::State::Merged: return "Merged";
    case Row::State::Closed: return "Closed";
    case Row::State::Post: return "";
    case Row::State::Open: break;
    }
    return "Open";
}

std::string DefaultName(const Folder& folder)
{
    if (folder.service == Service::Feed) return "Feed";
    const bool pulls = folder.kind == Kind::Pulls;
    const std::string things = !pulls ? "Issues" : folder.service == Service::GitHub ? "Pull Requests" : "Merge Requests";
    switch (folder.list) {
    case List::Mine: return "My " + things;
    case List::Reviews: return "Reviews for Me";
    case List::Assigned: return "Assigned " + things;
    case List::Query: break;
    }
    return folder.query.empty() ? things : pagescript::Clipped(CleanTabName(folder.query), 60);
}

Folder Cleaned(Folder folder)
{
    folder.name = CleanTabName(folder.name);
    folder.query = Trim(folder.query);
    folder.host = Trim(folder.host);
    if (folder.service == Service::Feed) {
        folder.kind = Kind::Issues;
        folder.list = List::Query;
        folder.host.clear();
    }
    if (folder.kind != Kind::Pulls) folder.hideDrafts = false;
    for (auto& c : folder.host) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (folder.host.starts_with("https://")) folder.host.erase(0, 8);
    folder.host = folder.host.substr(0, folder.host.find('/'));
    if (folder.service == Service::GitHub || folder.host == "gitlab.com") folder.host.clear();
    if (folder.list != List::Query) folder.query.clear();
    if (folder.kind == Kind::Issues && folder.list == List::Reviews) folder.list = List::Assigned;
    if (folder.service == Service::GitLab && folder.list == List::Query) {
        const auto base = "https://" + Host(folder) + "/";
        if (folder.query.starts_with(base)) folder.query.erase(0, base.size());
        while (!folder.query.empty() && folder.query.back() == '/') folder.query.pop_back();
    }
    return folder;
}

std::string Problem(const Folder& typed)
{
    const auto folder = Cleaned(typed);
    if (folder.id.empty() || folder.id.size() > 32 || !std::all_of(folder.id.begin(), folder.id.end(), [](unsigned char c) { return c < 0x80 && std::isalnum(c); })) return "The folder has no name of its own.";
    if (!folder.host.empty() && !HostName(folder.host)) return "Type the server's name, such as gitlab.example.com.";
    if (folder.list != List::Query) return {};
    if (folder.service == Service::Feed && folder.query.empty()) return "Choose a feed.";
    if (folder.query.empty() || folder.query.size() > 256) return "Type what to list, at most 256 characters.";
    if (folder.service == Service::Feed && folder.query.find_first_not_of("0123456789abcdef") != std::string::npos) return "Choose a feed.";
    if (folder.service == Service::GitLab) {
        size_t start = 0, parts = 0;
        for (size_t slash; start <= folder.query.size(); start = slash + 1, ++parts) {
            slash = std::min(folder.query.find('/', start), folder.query.size());
            if (!RepositoryPart(folder.query.substr(start, slash - start))) return "Type a project, such as group/name.";
        }
        if (parts < 2) return "Type a project, such as group/name.";
    }
    return {};
}

std::string RequestURL(const Folder& folder)
{
    if (folder.service == Service::Feed) return {};
    if (folder.service == Service::GitHub)
        return "https://github.com/search?type=" + std::string(folder.kind == Kind::Pulls ? "pullrequests" : "issues") + "&s=updated&o=desc&q=" + Encode(Search(folder));
    const std::string things = folder.kind == Kind::Pulls ? "merge_requests" : "issues";
    const std::string base = "https://" + Host(folder) + "/api/v4/";
    const std::string rest = "state=opened&order_by=updated_at&per_page=" + std::to_string(kMaxRows) + (HidesDrafts(folder) ? "&wip=no" : "");
    switch (folder.list) {
    case List::Mine: return base + things + "?scope=created_by_me&" + rest;
    case List::Reviews: return base + things + "?scope=reviews_for_me&" + rest;
    case List::Assigned: return base + things + "?scope=assigned_to_me&" + rest;
    case List::Query: break;
    }
    return base + "projects/" + Encode(folder.query) + "/" + things + "?" + rest;
}

std::string PageURL(const Folder& folder)
{
    if (folder.service == Service::Feed) return "summit:feeds";
    if (folder.service == Service::GitHub) return RequestURL(folder);
    const std::string things = folder.kind == Kind::Pulls ? "merge_requests" : "issues";
    const std::string base = "https://" + Host(folder) + "/";
    return folder.list == List::Query ? base + folder.query + "/-/" + things : base + "dashboard/" + things;
}

std::string Message(const Folder& folder, const State& state)
{
    if (folder.service == Service::Feed && state.status == State::Status::Failed) return "You don’t follow this feed any more.";
    switch (state.status) {
    case State::Status::Never: return "Loading\xE2\x80\xA6";
    case State::Status::SignedOut: return "Sign in to " + Host(folder) + " to see this list.";
    case State::Status::Refused: return Host(folder) + " asks to wait before listing again.";
    case State::Status::Failed: return "The list could not be read from " + Host(folder) + ".";
    case State::Status::Listed: break;
    }
    return state.rows.empty() ? "Nothing here." : "";
}

bool Due(const State& state, bool visible, int64_t now, bool manual)
{
    if (manual) return !state.asked || now - state.asked >= kManualRefresh || now < state.asked;
    if (!visible) return false;
    if (!state.asked || now < state.asked) return true;
    return now - state.asked >= std::min(kRefresh << std::clamp(state.failures, 0, 6), kLongestWait);
}

void Failed(State& state, int64_t now)
{
    state.asked = now;
    ++state.failures;
    state.status = State::Status::Failed;
}

void Read(const Folder& folder, State& state, int status, std::string_view body, int64_t now)
{
    // A list from before a sign-out is not shown to whoever comes next.
    const auto signedOut = [&] {
        state.status = State::Status::SignedOut;
        state.rows.clear();
        state.more = 0;
        state.asked = now;
        ++state.failures;
    };
    if (status == 401 || (status >= 300 && status < 400)) return signedOut();
    if (status == 403 || status == 429) {
        Failed(state, now);
        state.status = State::Status::Refused;
        return;
    }
    const auto answer = status == 200 && body.size() <= 2 * 1024 * 1024 ? json::parse(body, nullptr, false) : json(json::value_t::discarded);
    if (answer.is_discarded() || !(folder.service == Service::GitHub ? ReadGitHub(folder, state, answer) : ReadGitLab(folder, state, answer))) return Failed(state, now);
    if (state.status == State::Status::SignedOut) return signedOut();
    // A server that doesn't know the filter.
    if (HidesDrafts(folder)) std::erase_if(state.rows, [](const Row& row) { return row.state == Row::State::Draft; });
    state.asked = now;
    state.failures = 0;
}

void ReadFeed(const Folder& folder, State& state, const FeedStore& store)
{
    state = {};
    if (!store.Find(folder.query)) {
        state.status = State::Status::Failed;
        return;
    }
    state.status = State::Status::Listed;
    auto posts = store.Posts(folder.query);
    const auto when = [](const FeedPost& post) { return post.published ? post.published : post.received; };
    std::stable_sort(posts.begin(), posts.end(), [&](const FeedPost& a, const FeedPost& b) { return when(a) > when(b); });
    std::set<std::string> seen;
    for (const auto& post : posts) {
        Row row;
        row.url = WebActionURL(post.link);
        if (row.url.empty() || !seen.insert(row.url).second) continue;
        if (state.rows.size() >= kMaxRows) { ++state.more; continue; }
        row.title = CleanTabName(post.title);
        if (row.title.empty()) row.title = row.url;
        row.author = CleanTabName(post.author);
        row.state = Row::State::Post;
        state.rows.push_back(std::move(row));
    }
}

Folder FeedFolder(const std::string& id, const std::string& feed)
{
    Folder folder;
    folder.id = id;
    folder.service = Service::Feed;
    folder.query = feed;
    return Cleaned(std::move(folder));
}

std::string FolderName(const Folder& folder, const FeedStore* store)
{
    if (!folder.name.empty()) return folder.name;
    if (folder.service == Service::Feed && store)
        if (const auto feed = store->Find(folder.query); feed && !feed->title.empty()) return CleanTabName(feed->title);
    return DefaultName(folder);
}

json ToJson(const std::vector<Folder>& folders)
{
    json list = json::array();
    for (const auto& folder : folders) {
        if (folder.service == Service::Feed) continue;
        json item = { { "id", folder.id }, { "service", folder.service == Service::GitHub ? "github" : "gitlab" }, { "kind", folder.kind == Kind::Pulls ? "pulls" : "issues" }, { "list", ListName(folder.list) } };
        for (const auto& [key, value] : { std::pair<const char*, const std::string&>("name", folder.name), { "host", folder.host }, { "query", folder.query }, { "space", folder.space } })
            if (!value.empty()) item[key] = value;
        if (folder.collapsed) item["collapsed"] = true;
        list.push_back(std::move(item));
    }
    return list;
}

// With the place among all folders. Only the feed's id, so that nothing here
// names a site that an older version forgets.
json FeedFoldersJson(const std::vector<Folder>& folders)
{
    json list = json::array();
    for (size_t at = 0; at < folders.size(); ++at) {
        const auto& folder = folders[at];
        if (folder.service != Service::Feed) continue;
        json item = { { "id", folder.id }, { "feed", folder.query }, { "at", at } };
        if (!folder.name.empty()) item["name"] = folder.name;
        if (!folder.space.empty()) item["space"] = folder.space;
        if (folder.collapsed) item["collapsed"] = true;
        list.push_back(std::move(item));
    }
    return list;
}

json HiddenDraftsJson(const std::vector<Folder>& folders)
{
    json list = json::array();
    for (const auto& folder : folders) if (folder.hideDrafts) list.push_back(folder.id);
    return list;
}

std::vector<Folder> FromJson(const json& list, const json& feeds, const json& drafts)
{
    std::vector<Folder> folders;
    const auto add = [&](const json& item, Folder folder, size_t at) {
        folder.id = Text(item, { "id" });
        folder.name = Text(item, { "name" });
        folder.space = Text(item, { "space" }).substr(0, 32);
        const auto* collapsed = At(item, { "collapsed" });
        folder.collapsed = collapsed && collapsed->is_boolean() && collapsed->get<bool>();
        folder.hideDrafts = drafts.is_array() && std::find(drafts.begin(), drafts.end(), folder.id) != drafts.end();
        folder = Cleaned(std::move(folder));
        if (Problem(folder).empty() && std::none_of(folders.begin(), folders.end(), [&](const Folder& other) { return other.id == folder.id; }))
            folders.insert(folders.begin() + std::min(at, folders.size()), std::move(folder));
    };
    if (list.is_array())
        for (const auto& item : list) {
            if (!item.is_object() || folders.size() >= kMaxFolders) continue;
            Folder folder;
            folder.service = Text(item, { "service" }) == "gitlab" ? Service::GitLab : Service::GitHub;
            folder.host = Text(item, { "host" });
            folder.kind = Text(item, { "kind" }) == "issues" ? Kind::Issues : Kind::Pulls;
            const auto name = Text(item, { "list" });
            for (auto choice : { List::Reviews, List::Assigned, List::Query }) if (name == ListName(choice)) folder.list = choice;
            folder.query = Text(item, { "query" });
            add(item, std::move(folder), folders.size());
        }
    // An older version can have added some meanwhile: none goes for that.
    if (feeds.is_array())
        for (size_t i = 0; i < std::min(feeds.size(), kMaxFolders); ++i)
            if (feeds[i].is_object()) add(feeds[i], FeedFolder({}, Text(feeds[i], { "feed" })), size_t(std::clamp<int64_t>(Number(feeds[i], { "at" }), 0, 2 * kMaxFolders)));
    return folders;
}

} // namespace summit::live
