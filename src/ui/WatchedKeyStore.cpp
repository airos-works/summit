#include "WatchedKeyStore.h"
#include "FeatureMessages.h"

#include <Application.h>
#include <OS.h>
#include <Rect.h>
#include <Roster.h>
#include <interface/WindowInfo.h>
#include <cstdlib>
#include <mutex>
#include <set>
#include <thread>
#include <unistd.h>
#include <utility>

namespace summit {
namespace {
// Held while the application server is asked, which goes through be_app.
std::mutex sAsking;
bool sEnded = false;
std::mutex sLock;
int sOpen = 0;
unsigned sCalls = 0;
bool sWatching = false;

// True while the key store shows a question. It comes to the front once for
// each call (the person may put it behind again), and only while Summit is in
// front: another application's window is not covered for it.
bool RaiseQuestion(std::set<int32>& raised)
{
    app_info server, active;
    if (be_roster->GetAppInfo("application/x-vnd.Haiku-keystore_server", &server) != B_OK) return false;
    const bool front = be_roster->GetActiveAppInfo(&active) == B_OK && active.team == getpid();
    bool asks = false;
    int32 count = 0;
    int32* tokens = get_token_list(server.team, &count);
    for (int32 i = 0; tokens && i < count; ++i) {
        client_window_info* info = get_window_info(tokens[i]);
        if (!info) continue;
        if (info->show_hide_level <= 0) {
            asks = true;
            if (front && raised.insert(tokens[i]).second) do_window_action(tokens[i], B_BRING_TO_FRONT, BRect(), false);
        }
        std::free(info);
    }
    std::free(tokens);
    return asks;
}

void Tell(bool asks)
{
    BMessage message(kKeyStoreAsks);
    message.AddBool("asks", asks);
    be_app->PostMessage(&message);
}

void Watch()
{
    std::set<int32> raised;
    bool told = false;
    unsigned calls = 0;
    // Most calls are answered long before.
    snooze(300000);
    while (true) {
        {
            std::lock_guard guard(sLock);
            if (!sOpen) {
                sWatching = false;
                break;
            }
            if (std::exchange(calls, sCalls) != sCalls) raised.clear();
        }
        {
            std::lock_guard guard(sAsking);
            if (sEnded) return;
            if (const bool asks = RaiseQuestion(raised); asks != told) Tell(told = asks);
        }
        snooze(200000);
    }
    std::lock_guard guard(sAsking);
    if (told && !sEnded) Tell(false);
}
}

void WatchedKeyStore::EndWatching()
{
    std::lock_guard guard(sAsking);
    sEnded = true;
}

WatchedKeyStore::WatchedKeyStore()
{
    std::lock_guard guard(sLock);
    ++sOpen;
    ++sCalls;
    if (sWatching) return;
    sWatching = true;
    std::thread(Watch).detach();
}

WatchedKeyStore::~WatchedKeyStore()
{
    std::lock_guard guard(sLock);
    --sOpen;
}
}
