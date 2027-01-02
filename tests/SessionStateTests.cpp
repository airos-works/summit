// Tabs' back/forward lists in the profile file (#627): kept for the window
// session and closed tabs, within a size per tab and for the file, and
// never for history, bookmarks or sign-in pages.
#include "core/Profile.h"
#include "TestPosix.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::cerr << __FILE__ << ':' << __LINE__ << ": " #x "\n"; } } while (0)

static std::string Blob(size_t size, unsigned seed)
{
    std::string blob(size, '\0');
    for (size_t i = 0; i < size; ++i) blob[i] = char((i * 131 + seed * 7) & 0xff);
    return blob;
}

int main()
{
    using namespace summit;
    const std::filesystem::path directory = summit::MakeTestFolder("summit-session-state");
    if (directory.empty()) return 1;
    const auto path = directory / "profile.json";
    std::string error;
    {
        Profile profile;
        const auto empty = nlohmann::json::parse(profile.Serialize());
        CHECK(empty.at("tabs") == nlohmann::json::array() && empty.at("selected") == 0);
        WindowSession window;
        window.selected = 1;
        PageRecord first { "https://example.test/a", "A" };
        first.sessionState = Blob(4000, 1);
        PageRecord second { "https://example.test/b", "B" };
        window.tabs = { first, second };
        profile.windows = { window };
        PageRecord closed { "https://example.test/closed", "Closed" };
        closed.sessionState = Blob(1000, 2);
        profile.RecordClosedSession({ closed }, false, 0);
        PageRecord tooLarge { "https://example.test/large", "Large" };
        tooLarge.sessionState = Blob(kMaxTabSessionState + 1, 3);
        profile.RecordClosedSession({ tooLarge }, false, 1);
        PageRecord signIn { "https://accounts.google.com/o/oauth2/auth?x=1", "Sign in" };
        signIn.sessionState = Blob(100, 4);
        profile.RecordClosedSession({ signIn }, false, 2);
        PageRecord visited { "https://example.test/history", "History" };
        visited.sessionState = Blob(100, 5);
        profile.history = { visited };
        CHECK(profile.closedSessions[1].tabs[0].sessionState.empty());
        CHECK(profile.closedSessions[2].tabs[0].sessionState.empty());
        CHECK(profile.Save(path, error));
        auto loaded = Profile::Load(path, error);
        CHECK(error.empty());
        CHECK(loaded.windows.size() == 1 && loaded.windows[0].tabs.size() == 2);
        CHECK(loaded.windows[0].tabs[0].sessionState == first.sessionState);
        // Clear History (#915): the pages stay, without the way back.
        auto cleared = loaded;
        cleared.ClearHistory();
        CHECK(cleared.windows.size() == loaded.windows.size());
        CHECK(cleared.windows[0].tabs[0].url == loaded.windows[0].tabs[0].url);
        CHECK(cleared.windows[0].tabs[0].sessionState.empty());
        CHECK(loaded.windows[0].tabs[1].sessionState.empty());
        CHECK(loaded.closedSessions.size() == 3);
        CHECK(loaded.closedSessions[0].tabs[0].sessionState == closed.sessionState);
        // Too large for a tab, or a sign-in page: the address only.
        CHECK(loaded.closedSessions[1].tabs[0].url == tooLarge.url && loaded.closedSessions[1].tabs[0].sessionState.empty());
        CHECK(loaded.closedSessions[2].tabs[0].sessionState.empty());
        CHECK(loaded.history.size() == 1 && loaded.history[0].sessionState.empty());
        // Forgetting a site or visits drops every closed tab's list: it can
        // hold the forgotten pages under another address.
        auto forgetting = loaded;
        forgetting.ForgetSiteHistory("unrelated.test");
        CHECK(forgetting.closedSessions.size() == 3 && forgetting.closedSessions[0].tabs[0].sessionState.empty());
        // Older builds' list of the first window's tabs has no blobs.
        std::ifstream stream(path);
        std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
        const auto saved = nlohmann::json::parse(text);
        CHECK(saved.at("selected") == 1 && saved.at("tabs").size() == 2);
        CHECK(saved.at("tabs")[0].at("url") == first.url && !saved.at("tabs")[0].contains("sessionState"));
        CHECK(saved.at("windows")[0].at("tabs")[0].contains("sessionState"));
    }
    {
        // A damaged blob is dropped, the tab kept.
        std::ifstream stream(path);
        std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
        size_t damaged = 0;
        for (auto at = text.find("\"sessionState\":\""); at != std::string::npos; at = text.find("\"sessionState\":\"", at + 1), ++damaged)
            text.replace(at + 16, 4, "!!!!");
        CHECK(damaged == 2);
        std::ofstream(path, std::ios::trunc) << text;
        auto loaded = Profile::Load(path, error);
        CHECK(error.empty() && loaded.windows.size() == 1 && loaded.windows[0].tabs.size() == 2);
        CHECK(loaded.windows[0].tabs[0].sessionState.empty() && loaded.closedSessions[0].tabs[0].sessionState.empty());
    }
    {
        // 100 tabs with a typical list each (4 KiB: a dozen entries), and
        // 100 tabs at the limit: the file stays within the profile budget.
        for (size_t each : { size_t(4096), kMaxTabSessionState }) {
            Profile profile;
            WindowSession window;
            for (unsigned i = 0; i < 100; ++i) {
                PageRecord tab { "https://example.test/page/" + std::to_string(i), "Page " + std::to_string(i) };
                tab.sessionState = Blob(each, i);
                window.tabs.push_back(tab);
            }
            profile.windows = { window };
            CHECK(profile.Save(path, error));
            CHECK(error.empty());
            const auto size = std::filesystem::file_size(path);
            std::cout << "100 tabs with " << each << "-byte lists: profile file " << size << " bytes\n";
            CHECK(size < kMaxSessionStateTotal / 3 * 4 + 64 * 1024);
            auto loaded = Profile::Load(path, error);
            CHECK(error.empty() && loaded.windows.size() == 1 && loaded.windows[0].tabs.size() == 100);
            size_t kept = 0;
            for (size_t i = 0; i < 100; ++i) {
                if (loaded.windows[0].tabs[i].sessionState.empty()) continue;
                CHECK(loaded.windows[0].tabs[i].sessionState == window.tabs[i].sessionState);
                ++kept;
            }
            CHECK(kept == (each == 4096 ? 100 : kMaxSessionStateTotal / kMaxTabSessionState));
        }
    }
    {
        // The closed history has its own allowance while the browser runs.
        // Prefer the newest session, keep the other tabs reopenable by URL.
        Profile profile;
        constexpr size_t full = kMaxSessionStateTotal / kMaxTabSessionState;
        std::vector<PageRecord> tabs;
        for (size_t i = 0; i <= full; ++i) {
            tabs.push_back({"https://example.test/" + std::to_string(i), "Page"});
            tabs.back().sessionState = Blob(kMaxTabSessionState, i);
        }
        profile.RecordClosedSession(std::move(tabs), true, 0);
        auto& window = profile.closedSessions.front();
        CHECK(window.tabs[full - 1].sessionState.size() == kMaxTabSessionState);
        CHECK(window.tabs[full].sessionState.empty());
        const auto id = window.tabs[full - 1].closedWindowTabID;
        PageRecord recent {"https://example.test/latest", "Latest"};
        recent.sessionState = Blob(kMaxTabSessionState, 42);
        profile.RecordClosedSession({recent}, false, 0);
        const auto& dropped = profile.closedSessions.front().tabs[full - 1];
        CHECK(dropped.sessionState.empty() && dropped.sessionState.capacity() < kMaxTabSessionState);
        CHECK(profile.closedSessions.back().tabs.front().sessionState == recent.sessionState);
        auto saved = nlohmann::json::parse(profile.Serialize());
        // A file with an extra blob still respects the in-memory limit.
        auto& older = saved["closedSessions"][0]["tabs"];
        older[full - 1]["sessionState"] = older[0]["sessionState"];
        auto loaded = Profile::FromJSON(saved, error);
        CHECK(error.empty() && loaded.closedSessions.size() == 2);
        CHECK(loaded.closedSessions.back().tabs[0].sessionState == recent.sessionState);
        auto reopened = loaded.TakeClosedSession(std::to_string(id));
        CHECK(reopened && reopened->tabs[0].sessionState.empty() && reopened->tabs[0].url == dropped.url);
        loaded.ForgetSiteHistory("unrelated.test");
        const auto& forgotten = loaded.closedSessions.back().tabs[0].sessionState;
        CHECK(forgotten.empty() && forgotten.capacity() < kMaxTabSessionState);
    }
    {
        // An address that is another now, only where it is a whole string.
        auto entry = [](const std::string& text) { return std::string { char(text.size()), 0, 0, 0 } + text; };
        const std::string from = "file:///p/Pages/start.html", to = "file:///p/WebKit/Pages/start.html";
        const std::string other = entry(from + "?x") + entry("see " + from);
        std::string state = "SBFL" + entry(from) + entry(from) + other + entry(from);
        MoveSessionAddress(state, from, to);
        CHECK(state == "SBFL" + entry(to) + entry(to) + other + entry(to));
        const auto once = state;
        MoveSessionAddress(state, from, to);
        CHECK(state == once);
    }
    {
        // No user name and password of an address in the file (#800).
        Profile profile;
        WindowSession window;
        PageRecord signedIn { "https://name:secret@example.test/a?b=1", "A" };
        signedIn.sessionState = "state" + std::string(1, '\0') + signedIn.url + std::string(1, '\0') + "more";
        PageRecord later { "https://example.test/later", "B" };
        later.sessionState = "state" + std::string(1, '\0') + "https://name:secret@example.test/a" + std::string(1, '\0') + later.url;
        PageRecord plain { "https://example.test/@name/x@y", "C" };
        plain.sessionState = "state https://example.test/@name/x@y http://[::1]:80/a@b";
        window.tabs = { signedIn, later, plain };
        profile.windows = { window };
        profile.RecordClosedSession({ signedIn }, false, 0);
        const auto text = profile.Serialize();
        CHECK(text.find("secret") == std::string::npos);
        auto loaded = Profile::FromJSON(nlohmann::json::parse(text), error);
        CHECK(error.empty() && loaded.windows.size() == 1 && loaded.windows[0].tabs.size() == 3);
        CHECK(loaded.windows[0].tabs[0].url == "https://example.test/a?b=1" && loaded.windows[0].tabs[0].sessionState.empty());
        CHECK(loaded.windows[0].tabs[1].url == later.url && loaded.windows[0].tabs[1].sessionState.empty());
        CHECK(loaded.windows[0].tabs[2].url == plain.url && loaded.windows[0].tabs[2].sessionState == plain.sessionState);
        CHECK(loaded.closedSessions.size() == 1 && loaded.closedSessions[0].tabs[0].url == "https://example.test/a?b=1");
        // The open tab keeps it.
        CHECK(profile.windows[0].tabs[0].url == signedIn.url);
    }
    {
        // Complete files ending at and on either side of a read boundary.
        Profile profile;
        auto& tab = profile.windows.emplace_back().tabs.emplace_back();
        tab.url = "https://example.test/";
        tab.sessionState = Blob(32001, 17);
        const auto text = profile.Serialize();
        for (size_t size : {65535, 65536, 65537}) {
            CHECK(text.size() < size);
            if (text.size() >= size) continue;
            std::ofstream(path, std::ios::binary) << text << std::string(size - text.size(), ' ');
            auto loaded = Profile::Load(path, error);
            CHECK(error.empty() && loaded.windows.size() == 1 && loaded.windows[0].tabs == profile.windows[0].tabs);
        }
        std::ofstream(path, std::ios::binary) << text.substr(0, text.size() - 1);
        CHECK(Profile::Load(path, error).windows.empty() && !error.empty());
    }
    {
        // A large save can outgrow the estimate. Preserve long escaped
        // fields, replace broken UTF-8 and reset the output for short rows.
        Profile profile;
        auto& tab = profile.windows.emplace_back().tabs.emplace_back();
        tab.url = "https://example.test/one";
        tab.sessionState = Blob(65537, 2);
        tab.title = std::string(20000, '"') + "\xff";
        PageRecord first { "https://example.test/two", std::string(16000, '\n') + "\xff" };
        first.earlier = { 1799000000, 1798000000 };
        first.visitTimes = { 1799000000000000 };
        first.visitTransitions = { {1799000000000000, 3} };
        first.visitReferrers = { {1799000000000000, 1798000000000000} };
        PageRecord second { "https://example.test/three", "short" };
        profile.history = { first, second };
        const auto saved = nlohmann::json::parse(profile.Serialize(23));
        CHECK(saved["saves"] == 23);
        CHECK(saved["windows"][0]["tabs"][0]["title"] == std::string(20000, '"') + "\xef\xbf\xbd");
        const auto& rows = saved.at("history");
        CHECK(rows.size() == 2);
        CHECK(rows[0]["title"] == std::string(16000, '\n') + "\xef\xbf\xbd");
        CHECK(rows[0]["earlier"] == first.earlier && rows[0]["visitTimes"] == first.visitTimes);
        CHECK(rows[0]["visitTransitions"] == first.visitTransitions && rows[0]["visitReferrers"] == first.visitReferrers);
        CHECK(rows[1] == nlohmann::json({{"url", second.url}, {"title", second.title}}));
    }
    std::filesystem::remove_all(directory);
    std::cout << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}
