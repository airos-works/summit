// Live folders (#737): requests, answers as GitHub and GitLab give them (22
// December 2026), signing out and the schedule.
#include "core/LiveFolders.h"
#include <filesystem>
#include "TestPosix.h"
#include "core/Feeds.h"
#include "core/Profile.h"
#include <iostream>

using namespace summit;
using namespace summit::live;

namespace {
int failures = 0;
void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}
Folder Make(Service service, Kind kind, List list, std::string query = {}, std::string host = {})
{
    Folder folder;
    folder.id = "f1";
    folder.service = service;
    folder.kind = kind;
    folder.list = list;
    folder.query = std::move(query);
    folder.host = std::move(host);
    return Cleaned(folder);
}
std::string GitHubAnswer(bool signedIn, const std::string& rows, int count)
{
    return R"({"meta":{"title":"x"},"payload":{"blackbirdSearchRoute":{"results":[)" + rows + R"(],"type":"pullrequests","result_count":)" + std::to_string(count)
        + R"(,"logged_in":)" + (signedIn ? "true" : "false") + "}}}";
}
const std::string kRow = R"({"author_name":"someone","id":"1","repo":{"repository":{"name":"browser","owner_login":"example"}},"num_comments":3,"number":12,"state":"draft","hl_title":"Fix <em>tabs</em> &amp; a <b> tag"})";
}

int main()
{
    const auto mine = Make(Service::GitHub, Kind::Pulls, List::Mine);
    Expect(RequestURL(mine) == "https://github.com/search?type=pullrequests&s=updated&o=desc&q=is%3Apr%20is%3Aopen%20archived%3Afalse%20author%3A%40me", RequestURL(mine));
    const auto defaultsToOpen = [](const std::string& query) {
        const auto folder = Make(Service::GitHub, Kind::Pulls, List::Query, query);
        const auto request = RequestURL(folder);
        Expect(PageURL(folder) == request, "page and refresh agree on " + query);
        return request.find("q=is%3Apr%20is%3Aopen%20") != std::string::npos;
    };
    for (const auto* query : { "repo:a/b is:pr", "is:locked", "label:\"is:closed\"", "\"state:closed\"",
             "this:word", "is:closedown", "label:\"a \\\" is:merged\"", "(is:pr OR is:issue)" })
        Expect(defaultsToOpen(query), "still open for " + std::string(query));
    for (const auto* query : { "is:closed", "is:merged repo:a/b", "state:CLOSED", "STATE:closed", "-is:open",
             "is:unmerged", "(is:closed OR is:merged)", "is:\"closed\"", "merged:>2026-01-01", "closed:2026-01-01" })
        Expect(!defaultsToOpen(query), "preserve state in " + std::string(query));
    Expect(RequestURL(Make(Service::GitHub, Kind::Issues, List::Query, "repo:a/b is:closed & x")) == "https://github.com/search?type=issues&s=updated&o=desc&q=is%3Aissue%20repo%3Aa%2Fb%20is%3Aclosed%20%26%20x", "a query cannot add parameters");
    const auto lab = Make(Service::GitLab, Kind::Pulls, List::Query, "https://Git.example.com/group/sub/name/", "https://git.example.com/");
    Expect(lab.host == "git.example.com", "server name");
    const auto project = Make(Service::GitLab, Kind::Issues, List::Query, "https://git.example.com/group/sub/name/", "git.example.com");
    Expect(RequestURL(project) == "https://git.example.com/api/v4/projects/group%2Fsub%2Fname/issues?state=opened&order_by=updated_at&per_page=50", RequestURL(project));
    Expect(PageURL(project) == "https://git.example.com/group/sub/name/-/issues", "page");
    Expect(DefaultName(mine) == "My Pull Requests" && DefaultName(Make(Service::GitLab, Kind::Pulls, List::Assigned)) == "Assigned Merge Requests", "names");
    const auto longName = std::string(59, 'a');
    Expect(DefaultName(Make(Service::GitHub, Kind::Issues, List::Query, longName + "é")) == longName, "full characters in a folder label");
    for (const auto& bad : { Make(Service::GitLab, Kind::Pulls, List::Query, "name"), Make(Service::GitLab, Kind::Pulls, List::Query, "a/../b"), Make(Service::GitLab, Kind::Pulls, List::Query, "a//b"),
             Make(Service::GitLab, Kind::Pulls, List::Mine, "", "evil.test/x@y"), Make(Service::GitLab, Kind::Pulls, List::Mine, "", "a b"), Make(Service::GitLab, Kind::Pulls, List::Mine, "", "a.test:x"), Make(Service::GitHub, Kind::Pulls, List::Query, " ") })
        Expect(!Problem(bad).empty() || bad.host == "evil.test", "problem: " + bad.query + bad.host);
    Expect(Problem(mine).empty() && Problem(project).empty() && Problem(Make(Service::GitLab, Kind::Pulls, List::Mine, "", "git.test:8443")).empty(), "usable");

    // GitHub.
    State state;
    Read(mine, state, 200, GitHubAnswer(true, kRow, 60), 1000);
    Expect(state.status == State::Status::Listed && state.rows.size() == 1 && state.more == 59, "listed");
    if (state.rows.size() == 1)
        Expect(state.rows[0] == Row { "https://github.com/example/browser/pull/12", "Fix tabs & a <b> tag", "example/browser #12", Row::State::Draft, "someone", 3 }, state.rows[0].title + " " + state.rows[0].url);
    {
        auto row = nlohmann::json::parse(kRow);
        row["hl_title"] = "<mark>A</mark> &#x26; &#66; &copy; &lt;em&gt; &amp;copy; &<em>amp;</em> <x>";
        auto rows = row.dump();
        row["hl_title"] = "Second";
        row["repo"]["repository"]["name"] = "Browser";
        rows += "," + row.dump();
        row["number"] = 13;
        rows += "," + row.dump();
        State results;
        Read(mine, results, 200, GitHubAnswer(true, rows, 4), 1);
        Expect(results.rows.size() == 2 && results.more == 1 && results.rows[1].title == "Second",
            "one row per repository and number in server order");
        Expect(!results.rows.empty() && results.rows.front().title == "A & B © <em> &copy; &amp; <x>",
            "read HTML references once, between highlights");
        for (size_t i = 0; i < kMaxRows; ++i) {
            row["number"] = 14 + i;
            rows += "," + row.dump();
        }
        Read(mine, results, 200, GitHubAnswer(true, rows, int(kMaxRows) + 3), 2);
        Expect(results.rows.size() == kMaxRows && results.more == 2 && results.rows.back().place.ends_with("#" + std::to_string(kMaxRows + 11)),
            "count unique results before the cap");
        Read(mine, results, 200, GitHubAnswer(true, rows + ",{}", 100), 3);
        Expect(results.status == State::Status::Failed && results.rows.size() == kMaxRows && results.more == 2,
            "even a bad result after the cap leaves the last answer intact");
    }
    Read(mine, state, 500, "", 1300);
    Expect(state.status == State::Status::Failed && state.rows.size() == 1 && !Message(mine, state).empty(), "a failure keeps the list");
    Read(mine, state, 200, "<html>", 1300);
    Expect(state.status == State::Status::Failed && state.failures == 2, "a page instead of data");
    Read(mine, state, 200, GitHubAnswer(true, R"({"number":1,"repo":{"repository":{"name":"../x","owner_login":"a"}}})", 1), 1300);
    Expect(state.status == State::Status::Failed, "a name that would leave the site's addresses");
    Read(mine, state, 200, GitHubAnswer(false, "", 0), 1400);
    Expect(state.status == State::Status::SignedOut && state.rows.empty() && Message(mine, state) == "Sign in to github.com to see this list.", "signed out");
    State open;
    Read(Make(Service::GitHub, Kind::Pulls, List::Query, "repo:example/browser"), open, 200, GitHubAnswer(false, kRow, 1), 1);
    Expect(open.status == State::Status::Listed && open.rows.size() == 1, "a public query needs no sign-in");
    for (const auto* query : { "\"someone@me.example\"", "label:@me", "\"author:@me\"", "mentions:@member" }) {
        Read(Make(Service::GitHub, Kind::Pulls, List::Query, query), open, 200, GitHubAnswer(false, kRow, 1), 1);
        Expect(open.status == State::Status::Listed && open.rows.size() == 1, "public text " + std::string(query));
    }
    for (const auto* query : { "author:@me", "(-assignee:@me OR mentions:@me)", "review-requested:@me", "involves:@me" }) {
        Read(Make(Service::GitHub, Kind::Pulls, List::Query, query), open, 200, GitHubAnswer(false, kRow, 1), 1);
        Expect(open.status == State::Status::SignedOut && open.rows.empty(), "personal query " + std::string(query));
    }
    Read(mine, open, 200, GitHubAnswer(true, "", 0), 2);
    Expect(open.status == State::Status::Listed && Message(mine, open) == "Nothing here.", "empty");
    Read(mine, open, 429, "", 3);
    Expect(open.status == State::Status::Refused, "asked to wait");

    // GitLab.
    State gitlab;
    Read(project, gitlab, 200, R"([{"web_url":"https://git.example.com/group/sub/name/-/issues/4","title":"Crash","references":{"full":"group/sub/name#4"},"author":{"username":"u"},"state":"opened","user_notes_count":2}])", 5);
    Expect(gitlab.status == State::Status::Listed && gitlab.rows.size() == 1 && gitlab.rows[0].place == "group/sub/name#4" && gitlab.rows[0].comments == 2, "GitLab");
    Read(project, gitlab, 200, R"([{"web_url":"https://git.example.com/a","title":"<em>&amp;</em>"},{"web_url":"https://git.example.com/a","title":"Repeated"},{"web_url":"https://git.example.com/b","title":"Next"}])", 5);
    Expect(gitlab.rows.size() == 2 && gitlab.rows.front().title == "<em>&amp;</em>" && gitlab.rows.back().title == "Next",
        "GitLab titles are plain text and duplicate links keep their first title");
    Read(project, gitlab, 200, R"([{"web_url":"https://evil.test/","title":"x"}])", 6);
    Expect(gitlab.status == State::Status::Failed, "an address of another site");
    Read(project, gitlab, 401, "", 7);
    Expect(gitlab.status == State::Status::SignedOut && gitlab.rows.empty(), "GitLab signed out");

    // The schedule.
    State wait;
    Expect(Due(wait, true, 1000) && !Due(wait, false, 1000), "first");
    Read(mine, wait, 200, GitHubAnswer(true, "", 0), 1000);
    Expect(!Due(wait, true, 1299) && Due(wait, true, 1300) && !Due(wait, false, 9000), "every five minutes, visible only");
    Expect(!Due(wait, true, 1005, true) && Due(wait, false, 1010, true), "refresh by hand");
    Failed(wait, 2000);
    Expect(!Due(wait, true, 2599) && Due(wait, true, 2600), "later after a failure");
    for (int i = 0; i < 20; ++i) Failed(wait, 3000);
    Expect(!Due(wait, true, 6599) && Due(wait, true, 6600), "an hour at most");

    Profile profile;
    profile.liveFolders = { mine, project };
    profile.liveFolders[1].id = "f2";
    profile.liveFolders[1].collapsed = true;
    std::string error;
    auto read = Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error);
    Expect(error.empty() && read.liveFolders == profile.liveFolders, "round trip " + error);
    Expect(read.ForgetSite("github.com") && read.liveFolders.size() == 1, "forget the site");
    Expect(FromJson(nlohmann::json::parse(R"([{"id":"a"},{"id":"a"},{"id":"../x"},5,{"id":"b","service":"gitlab","list":"query","query":"x"}])")).size() == 1, "unusable folders go");

    // Hide drafts (#1368).
    auto shown = mine, hidden = mine;
    hidden.hideDrafts = true;
    Expect(RequestURL(shown).find("draft") == std::string::npos && RequestURL(hidden).find("draft%3Afalse") != std::string::npos, "GitHub leaves them out");
    hidden.list = List::Query;
    hidden.query = "draft:true repo:a/b";
    Expect(RequestURL(hidden).find("draft%3Afalse") == std::string::npos, "unless the search asks for them");
    Folder merges = project;
    merges.kind = Kind::Pulls;
    merges.hideDrafts = true;
    Expect(RequestURL(merges).ends_with("&wip=no") && !RequestURL(project).ends_with("&wip=no"), "GitLab too");
    State without;
    Read(merges, without, 200, R"([{"web_url":"https://git.example.com/a","title":"A","draft":true},{"web_url":"https://git.example.com/b","title":"B"}])", 5);
    Expect(without.rows.size() == 1 && without.rows[0].title == "B", "and a server that doesn't know the filter");
    hidden = project;
    hidden.hideDrafts = true;
    Expect(!Cleaned(hidden).hideDrafts, "issues have none");

    // A feed's folder.
    const auto directory = std::filesystem::temp_directory_path() / ("summit-live-" + std::to_string(getpid()));
    {
        FeedStore store(directory);
        const auto id = store.Follow("https://blog.test/feed", "The <b>Blog", "https://blog.test/", "", 60);
        ParsedFeed feed;
        for (int i = 0; i < 60; ++i) {
            FeedPost post;
            post.id = post.title = "Post " + std::to_string(i);
            post.link = "https://blog.test/" + std::to_string(i);
            post.published = 1000 + i;
            feed.posts.push_back(post);
        }
        feed.posts[3].link = "javascript:alert(1)";
        store.Merge(id, feed, 5000);
        const auto folder = FeedFolder("f3", id);
        State posts;
        ReadFeed(folder, posts, store);
        Expect(Problem(folder).empty() && posts.status == State::Status::Listed && posts.rows.size() == kMaxRows && posts.more == 9 && posts.rows[0].title == "Post 59" && posts.rows[0].url == "https://blog.test/59", "newest first, only web pages");
        Expect(*StateName(posts.rows[0].state) == 0 && Message(folder, posts).empty() && RequestURL(folder).empty(), "no request");
        Expect(FolderName(folder, &store) == "The <b>Blog" && FolderName(folder, nullptr) == "Feed", "its name");
        store.Unfollow(id);
        ReadFeed(folder, posts, store);
        Expect(posts.rows.empty() && Message(folder, posts) == "You don’t follow this feed any more.", "not followed");

        Profile both;
        both.liveFolders = { folder, mine, project };
        both.liveFolders[1].id = "f1";
        both.liveFolders[1].hideDrafts = true;
        both.liveFolders[2].id = "f2";
        both.liveFolders[2].collapsed = true;
        auto saved = nlohmann::json::parse(both.Serialize());
        Expect(saved.dump().find("blog.test") == std::string::npos, "no address in the profile");
        Expect(Profile::FromJSON(saved, error).liveFolders == both.liveFolders, "kept, in their order");
        // An older version writes what it knows, without the new fields, and its own changes.
        Expect(saved["liveFolders"].size() == 2 && !saved["liveFolders"][0].contains("hideDrafts"), "what it reads");
        saved["liveFolders"].erase(0);
        const auto back = Profile::FromJSON(saved, error).liveFolders;
        Expect(back.size() == 2 && back[0].id == "f3" && back[1].id == "f2", "a folder that it removed");
        Expect(FromJson({}, nlohmann::json::parse(R"([{"id":"a","feed":"https://x.test/"},{"id":"b"},7,{"id":"c","feed":"00ff","at":-5}])")).size() == 1, "odd ones");
    }
    std::filesystem::remove_all(directory);
    if (!failures) std::cout << "Live folders tests passed\n";
    return failures != 0;
}
