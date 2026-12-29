#include "core/OwnConnections.h"
#include "core/SafeBrowsingUpdater.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>

using namespace summit;
using namespace summit::safebrowsing;

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

namespace {
// The publishers: what they answer and what they were asked.
std::mutex gMutex;
bool gDown = false;
int gAsked = 0, gUnchanged = 0;

ContentBlockerPlatform::Download Publisher(const std::string& url, const std::string& etag, const std::string&, bool,
    const std::atomic<bool>&, std::string& error)
{
    std::lock_guard lock(gMutex);
    ContentBlockerPlatform::Download answer;
    answer.status = 404;
    const bool phishing = url.find("phishing_army") != url.npos, urls = url.find("phishing-filter") != url.npos, malware = url.find("urlhaus") != url.npos;
    if (!phishing && !urls && !malware) return answer; // no mirror
    ++gAsked;
    if (gDown) {
        error = "no answer";
        return answer;
    }
    if (etag == "\"one\"") {
        ++gUnchanged;
        answer.status = 304;
        return answer;
    }
    answer.status = 200;
    answer.etag = "\"one\"";
    for (int i = 0; i < 1200; ++i) {
        const auto host = (phishing ? "phish" : malware ? "malware" : "urls") + std::to_string(i) + ".example";
        answer.body += urls ? "||" + host + "/login^$all\n" : malware ? "||" + host + "^$all\n" : host + "\n";
    }
    return answer;
}

int Asked() { std::lock_guard lock(gMutex); return gAsked; }

template<class Done> bool Wait(Done done)
{
    for (int i = 0; i < 1000 && !done(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    return done();
}
}

int main()
{
    const auto folder = std::filesystem::temp_directory_path() / ("summit-safe-browsing-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    UpdaterTimes soon;
    soon.missing = 0;
    soon.first = 3600;
    soon.retry = 3600;
    {
        // A new profile: the lists come by themselves.
        Updater updater;
        std::atomic<int> changes { 0 };
        CHECK(updater.Check("http://malware1.example/", summit::BrowsingKind::Ordinary) == Threat::None);
        updater.Start(folder, Publisher, [&] { ++changes; }, soon);
        CHECK(Wait([&] { return updater.Current().lastUpdate != 0; }));
        const auto status = updater.Current();
        CHECK(status.enabled && status.error.empty() && status.phishing == 2400 && status.malware == 1200 && changes >= 2);
        CHECK(Updater::Describe(status, "today") == "Lists updated today. 2,400 phishing entries and 1,200 malware addresses.");
        CHECK(updater.Check("https://malware7.example/a/b?c", summit::BrowsingKind::Ordinary) == Threat::Malware);
        CHECK(updater.Check("https://www.phish3.example/", summit::BrowsingKind::Ordinary) == Threat::Phishing);
        CHECK(updater.Check("https://other.example/", summit::BrowsingKind::Ordinary) == Threat::None);
        updater.AllowURL("https://malware7.example/a/b?c", summit::BrowsingKind::Ordinary);
        CHECK(updater.Check("https://malware7.example/a/b?c", summit::BrowsingKind::Ordinary) == Threat::None);
        CHECK(updater.Check("https://malware8.example/", summit::BrowsingKind::Ordinary) == Threat::Malware);
        // Off: nothing is looked up; the choice is kept.
        updater.SetEnabled(false);
        CHECK(updater.Check("https://malware8.example/", summit::BrowsingKind::Ordinary) == Threat::None);
    }
    const int asked = Asked();
    {
        // The next start has the lists from the disk and asks nobody yet; an
        // address that was allowed is not any more.
        Updater updater;
        updater.Start(folder, Publisher, {}, soon);
        CHECK(!updater.Enabled());
        updater.SetEnabled(true);
        CHECK(updater.Check("https://malware7.example/a/b?c", summit::BrowsingKind::Ordinary) == Threat::Malware);
        CHECK(Asked() == asked);
        // By hand: conditional, and nothing new.
        updater.UpdateNow();
        CHECK(Wait([&] { std::lock_guard lock(gMutex); return gUnchanged == 3; }));
        CHECK(Wait([&] { return !updater.Current().updating; }) && updater.Current().error.empty() && updater.Current().malware == 1200);
        // Without an answer the lists stay, and the state says so.
        { std::lock_guard lock(gMutex); gDown = true; }
        updater.UpdateNow();
        CHECK(Wait([&] { return !updater.Current().error.empty(); }));
        CHECK(updater.Check("https://malware8.example/", summit::BrowsingKind::Ordinary) == Threat::Malware);
        CHECK(Updater::Describe(updater.Current(), "today").starts_with("Could not update the lists; last updated today."));
    }
    {
        // A damaged file with the settings: the defaults, and the lists.
        std::ofstream(folder / "settings.json") << "{\"enabled\": \"yes\", \"lastUpdate\": [], \"feeds\": 3";
        Updater updater;
        updater.Start(folder, Publisher, {}, soon);
        CHECK(updater.Enabled() && updater.Check("https://malware8.example/", summit::BrowsingKind::Ordinary) == Threat::Malware);
    }
    {
        // Only Tor windows: nothing by schedule, but what a person asks for.
        { std::lock_guard lock(gMutex); gDown = false; }
        SetOnlyTorWindows(true);
        const auto other = folder / "tor";
        const int before = Asked();
        Updater updater;
        updater.Start(other, Publisher, {}, soon);
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        CHECK(Asked() == before);
        updater.UpdateNow();
        CHECK(Wait([&] { return updater.Current().lastUpdate != 0; }));
        SetOnlyTorWindows(false);
    }
    CHECK(TextFor(Threat::Malware, "a.example").title == "Dangerous Website Warning");
    CHECK(TextFor(Threat::Phishing, "a.example").explanation.find("on a.example may impersonate") != std::string::npos);
    std::error_code ignored;
    std::filesystem::remove_all(folder, ignored);
    std::puts("safe browsing updater: ok");
}
