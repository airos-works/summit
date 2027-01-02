#pragma once
// Live folders (#737): folders in the vertical tabs that list pull requests
// (merge requests) or issues of GitHub or GitLab that match a query. Off
// until the person adds one. The list comes from the site itself with the
// cookies the browser already has for it: Summit keeps no token and stores no
// answer. This is the folder, the request, the reading of the answer and the
// schedule; the front end makes the request. docs/live-folders.md.
//
// A folder of a feed (#1368) shows the newest posts of a feed that Summit
// follows. It asks nothing of anybody: no request, no Due(), no switch of
// Summit's own connections. Call ReadFeed() when the folder is shown and when
// the feeds were refreshed.
//
// How a front end uses the others:
//  - Every 30 s and when a window is shown: for each folder with Due(...),
//    a GET of RequestURL(folder) with "Accept: application/json" and the
//    cookies the default profile's (or the folder's container's) store has
//    for that address, no redirects, no credentials prompt, at most 2 MiB,
//    30 s. Then state = Read(folder, status, body), or Failed().
//  - Never for private or Tor windows, and only while
//    OwnConnectionAllowed(services, "live-folders").
//  - Rows open their address as a tab next to the folder, or select the tab
//    that shows it (FindOpenTab).
#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace summit { class FeedStore; }
namespace summit::live {

enum class Service { GitHub, GitLab, Feed };
enum class Kind { Pulls, Issues };
enum class List { Mine, Reviews, Assigned, Query };

struct Folder {
    std::string id;    // letters and digits
    std::string name;  // empty: DefaultName
    Service service = Service::GitHub;
    // GitLab only: the server ("gitlab.example.com"); empty for gitlab.com.
    std::string host;
    Kind kind = Kind::Pulls;
    List list = List::Mine;
    // List::Query. GitHub: its search language ("repo:owner/name label:bug").
    // GitLab: a project ("group/name"), its open ones.
    // Feed: the feed's id in the FeedStore (with List::Query).
    std::string query;
    // Pulls: without drafts.
    bool hideDrafts = false;
    // Where it shows: a space's id, empty for every one; and collapsed.
    std::string space;
    bool collapsed = false;
    bool operator==(const Folder&) const = default;
};
constexpr size_t kMaxFolders = 20, kMaxRows = 50;

std::string DefaultName(const Folder&); // "My Pull Requests", "Reviews for Me"...
// Why it cannot be saved, in words; empty when it can.
std::string Problem(const Folder&);
Folder Cleaned(Folder);
// Empty for a feed's.
std::string RequestURL(const Folder&);
// The page with the whole list, for the folder's menu and signing in.
std::string PageURL(const Folder&);

struct Row {
    std::string url, title;
    std::string place;  // "owner/name #12"
    enum class State { Open, Draft, Merged, Closed, Post } state = State::Open;
    std::string author;
    int comments = 0;
    bool operator==(const Row&) const = default;
};
const char* StateName(Row::State); // empty for a post


struct State {
    enum class Status { Never, Listed, SignedOut, Refused, Failed } status = Status::Never;
    std::vector<Row> rows;  // the last good list, kept through a failure
    size_t more = 0;        // beyond rows
    int64_t asked = 0;      // seconds
    int failures = 0;       // in a row
};
// "Sign in to github.com to see this list." and so on; empty when listed.
std::string Message(const Folder&, const State&);

constexpr int64_t kRefresh = 5 * 60, kLongestWait = 60 * 60, kManualRefresh = 10;
// Whether to ask now: every five minutes while a window that shows the
// folder is visible, twice as long after each failure up to an hour;
// manual: Refresh was chosen (at most every ten seconds).
bool Due(const State&, bool visible, int64_t now, bool manual = false);

void Read(const Folder&, State&, int status, std::string_view body, int64_t now);
void Failed(State&, int64_t now); // no answer

// A feed's folder: its newest posts. Status::Failed when it isn't followed.
void ReadFeed(const Folder&, State&, const FeedStore&);
Folder FeedFolder(const std::string& id, const std::string& feed);
// The folder's own name, or the feed's title; the store may be null.
std::string FolderName(const Folder&, const FeedStore*);

// In the profile: what versions before #1368 know, and the rest under names of
// its own, which they carry along.
nlohmann::json ToJson(const std::vector<Folder>&);
nlohmann::json FeedFoldersJson(const std::vector<Folder>&);
nlohmann::json HiddenDraftsJson(const std::vector<Folder>&);
std::vector<Folder> FromJson(const nlohmann::json&, const nlohmann::json& feeds = {}, const nlohmann::json& drafts = {});

} // namespace summit::live
