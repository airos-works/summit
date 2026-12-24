#include "ui/DownloadList.h"
#include "ui/DownloadListener.h"
#include "core/Profile.h"
#include "core/HistoryVisits.h"
#include <Application.h>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <unistd.h>
#if defined(SUMMIT_BOOKMARK_TESTS)
// The standalone bookmark suite links no engine. Its history listeners
// have no context and must never try to answer a save panel.
void BWebKitContext::SetDownloadDestination(uint64, const char*) { std::abort(); }
#endif
using namespace summit;
static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::cerr << __LINE__ << ": " #x "\n"; } } while (0)
int main()
{
    status_t status;
    BApplication app("application/x-vnd.Kunanyi-Summit-download-history-tests", &status);
    CHECK(status == B_OK);
    const auto root = std::filesystem::temp_directory_path() / ("summit-native-download-history-" + std::to_string(getpid()));
    CHECK(std::filesystem::create_directory(root));
    DownloadList list;
    list.Open(root / "downloads.json");
    Profile profile;
    int visits = 0, titles = 0, retired = 0;
    // Sessions are only compared here.
    int places[3];
    auto session = [&](int index) { return std::shared_ptr<BWebKitContext>(reinterpret_cast<BWebKitContext*>(&places[index]), [](BWebKitContext*) {}); };
    auto privateContext = session(0);
    const auto visitContext = session(1), torContext = session(2);
    auto receive = [&](const BMessage& message, bool privateBrowsing, bool active) {
        if (!active) ++retired;
        if (auto change = list.Update(message, privateBrowsing, false, privateContext, active)) {
            if (change->newVisit) { ++visits; profile.VisitDownload({change->url, change->title}, change->started); }
            else { ++titles; profile.SetDownloadTitle(change->url, change->started, change->title); }
        }
    };
    DownloadListener normal(false, {}, receive), privateSession(true, {}, receive), newPrivateSession(true, {}, receive);
    BMessage start(B_WEBKIT_DOWNLOAD_STARTED);
    start.AddUInt64("identifier", 1);
    start.AddString("url", "https://downloads.test/original");
    start.AddString("request_url", "https://downloads.test/original");
    normal.MessageReceived(&start);
    CHECK(visits == 1 && titles == 0 && profile.history.size() == 1);
    const auto when = profile.history[0].visitTimes[0];
    CHECK(when > 0 && HistoryVisitCount(profile.history[0]) == 0);
    normal.MessageReceived(&start);
    CHECK(visits == 1 && profile.history[0].visitTimes.size() == 1);
    auto progress = start;
    progress.what = B_WEBKIT_DOWNLOAD_PROGRESS;
    progress.ReplaceString("url", "https://downloads.test/redirected?token=test");
    progress.AddString("filename", "archive.zip");
    normal.MessageReceived(&progress);
    CHECK(titles == 1 && visits == 1 && profile.history[0].title == "archive.zip");
    CHECK(profile.history[0].url == "https://downloads.test/original" && profile.history[0].visitTimes[0] == when);
    normal.MessageReceived(&progress);
    CHECK(titles == 1 && visits == 1);
    auto finished = progress;
    finished.what = B_WEBKIT_DOWNLOAD_FINISHED;
    finished.AddUInt32("result", B_WEBKIT_DOWNLOAD_PAUSED);
    normal.MessageReceived(&finished);
    CHECK(visits == 1 && list.Entries(false).size() == 1);
    const auto id = list.Entries(false)[0].identifier;
    list.Resumed(id, 2);
    start.ReplaceUInt64("identifier", 2);
    normal.MessageReceived(&start);
    CHECK(visits == 1 && list.Entries(false).size() == 1);
    finished.ReplaceUInt64("identifier", 2);
    finished.ReplaceUInt32("result", B_WEBKIT_DOWNLOAD_FAILED);
    normal.MessageReceived(&finished);
    normal.MessageReceived(&finished);
    CHECK(visits == 1 && list.Entries(false)[0].state == DownloadStatus::State::Failed);
    CHECK(profile.history[0].visitTransitions.size() == 1);
    // A freshly loaded entry has no session-only history state. Its resume
    // records one visit, matching Firefox's saver after a process restart.
    DownloadList reopened;
    reopened.Open(root / "downloads.json");
    CHECK(reopened.Entries(false).size() == 1);
    reopened.Resumed(reopened.Entries(false)[0].identifier, 3);
    start.ReplaceUInt64("identifier", 3);
    const auto again = reopened.Update(start, false);
    CHECK(again && again->newVisit && again->started >= when);
    CHECK(!reopened.Update(start, false));
    // Closing a private window cannot turn its context's queued start public.
    start.ReplaceUInt64("identifier", 4);
    privateSession.MessageReceived(&start);
    CHECK(list.Entries(true).size() == 1 && visits == 1);
    privateSession.Deactivate();
    // It is still running: it stays until it ends.
    const auto running = list.SessionEnded(privateContext);
    CHECK(running.size() == 1 && list.Entries(true).size() == 1 && list.Entries(true)[0].leaving);
    CHECK(running.size() == 1 && !list.RemoveEnded(running[0]));
    auto ended = start;
    ended.what = B_WEBKIT_DOWNLOAD_FINISHED;
    ended.AddUInt32("result", B_WEBKIT_DOWNLOAD_SUCCEEDED);
    privateSession.MessageReceived(&ended);
    CHECK(running.size() == 1 && list.RemoveEnded(running[0]) && list.Entries(true).empty());
    retired = 0;
    start.ReplaceUInt64("identifier", 5);
    privateSession.MessageReceived(&start);
    CHECK(retired == 1 && list.Entries(true).empty() && list.Entries(false).size() == 1);
    start.ReplaceUInt64("identifier", 6);
    newPrivateSession.MessageReceived(&start);
    CHECK(list.Entries(true).size() == 1 && visits == 1);
    privateSession.MessageReceived(&start);
    CHECK(retired == 2 && list.Entries(true).size() == 1);
    // Tor windows' downloads have a list of their own, each cleared alone.
    auto other = start;
    other.ReplaceUInt64("identifier", 20);
    list.Update(other, true, true, torContext);
    CHECK(list.Entries(true, true).size() == 1 && list.Entries(true).size() == 1 && list.Entries(true, true)[0].tor);
    CHECK(list.Summarize(true, true).active == 1 && list.Summarize(true).active == 1 && list.AllEntries().size() == 3);
    other.what = B_WEBKIT_DOWNLOAD_FINISHED;
    other.AddUInt32("result", B_WEBKIT_DOWNLOAD_PAUSED);
    list.Update(other, true, true, torContext);
    CHECK(list.Entries(true, true)[0].tor && !list.Entries(true, true)[0].engine);
    // Another list's download is not what continues a paused one.
    auto continued = start;
    continued.ReplaceUInt64("identifier", 21);
    continued.AddUInt64("continues", 20);
    list.Update(continued, true, false, visitContext);
    CHECK(list.Entries(true, true)[0].state == DownloadStatus::State::Paused && list.Entries(true).size() == 2);
    list.ClearFinished(true);
    CHECK(list.Entries(true, true).size() == 1);
    CHECK(list.SessionEnded(torContext).empty() && list.Entries(true, true).empty() && list.Entries(true).size() == 2);
    continued.what = B_WEBKIT_DOWNLOAD_FINISHED;
    continued.AddUInt32("result", B_WEBKIT_DOWNLOAD_CANCELLED);
    list.Update(continued, true, false);
    list.Remove(list.Entries(true)[0].identifier);
    CHECK(list.Entries(true).size() == 1);
    // A private context never depends on a message field or a current window.
    start.ReplaceUInt64("identifier", 7);
    start.AddBool("private", false);
    newPrivateSession.MessageReceived(&start);
    CHECK(list.Entries(true).size() == 2 && visits == 1);
    // History clearing during a transfer must survive late filename/finish.
    start.ReplaceUInt64("identifier", 8);
    start.ReplaceString("url", "https://downloads.test/cleared");
    start.ReplaceString("request_url", "https://downloads.test/cleared");
    normal.MessageReceived(&start);
    CHECK(visits == 2);
    profile.history.clear();
    start.what = B_WEBKIT_DOWNLOAD_FINISHED;
    start.AddString("filename", "late.zip");
    start.AddUInt32("result", B_WEBKIT_DOWNLOAD_SUCCEEDED);
    normal.MessageReceived(&start);
    CHECK(titles == 2 && profile.history.empty());
    // An off-the-record visit's end takes only its own; those of a session
    // that is gone altogether leave with the next.
    start.what = B_WEBKIT_DOWNLOAD_STARTED;
    start.ReplaceUInt64("identifier", 9);
    list.Update(start, true, false, visitContext);
    start.what = B_WEBKIT_DOWNLOAD_FINISHED;
    list.Update(start, true, false, visitContext);
    const auto privates = list.Entries(true).size();
    CHECK(list.SessionEnded(visitContext).empty() && list.Entries(true).size() == privates - 1);
    privateContext.reset();
    CHECK(list.SessionEnded({}).empty() && list.Entries(true).empty());
    // A container's download holds the container until it has ended, and is
    // still that container's after a restart.
    BMessage inContainer(B_WEBKIT_DOWNLOAD_STARTED);
    inContainer.AddUInt64("identifier", 10);
    inContainer.AddString("url", "https://downloads.test/container");
    list.Update(inContainer, false, false, {}, true, 7);
    CHECK(list.HeldContainers() == std::set<uint32> { 7 } && list.Entries(false)[0].container == 7);
    inContainer.what = B_WEBKIT_DOWNLOAD_FINISHED;
    inContainer.AddUInt32("result", B_WEBKIT_DOWNLOAD_PAUSED);
    list.Update(inContainer, false);
    CHECK(list.HeldContainers() == std::set<uint32> { 7 });
    DownloadList restarted;
    restarted.Open(root / "downloads.json");
    CHECK(restarted.Entries(false)[0].container == 7 && !restarted.Entries(false)[1].container);
    list.Discard(list.Entries(false)[0].identifier);
    CHECK(list.HeldContainers().empty());
    list.Remove(list.Entries(false)[0].identifier);
    DownloadList saved;
    saved.Open(root / "downloads.json");
    CHECK(saved.Entries(true).empty() && saved.Entries(true, true).empty() && saved.Entries(false).size() == 2);
    std::filesystem::remove_all(root);
    std::cout << checks << " native download history checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}
