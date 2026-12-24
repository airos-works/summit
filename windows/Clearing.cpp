#include "Browser.h"
#include "Clearing.h"
#include "Downloads.h"
#include "MainThread.h"
#include "Palette.h"
#include "SinceLastVisit.h"
#include "TabCards.h"
#include <WebKit/WKMutableArray.h>
#include <WebKit/WKString.h>
#include <WebKit/WKWebsiteDataStoreRef.h>

namespace summit::win {
namespace {
// engine/windows/site-data.patch.
using Remove = void (*)(WKWebsiteDataStoreRef, bool siteData, bool caches, WKArrayRef kept, void* context, void (*done)(void*));
Remove remover()
{
    HMODULE engine = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&WKWebsiteDataStoreGetTypeID), &engine);
    return engine ? reinterpret_cast<Remove>(GetProcAddress(engine, "WKSummitRemoveWebsiteData")) : nullptr;
}
}

bool removeSiteData(bool siteData, bool caches, const std::set<std::string>& kept, std::function<void()> done)
{
    const auto remove = remover();
    if (!remove) return false;
    auto sites = adopt(WKMutableArrayCreate());
    for (const auto& site : kept) WKArrayAppendItem(sites.get(), adopt(WKStringCreateWithUTF8CString(site.c_str())).get());
    remove(Application::shared->dataStore(false), siteData, caches, sites.get(), new std::function<void()>(std::move(done)), [](void* context) {
        const std::unique_ptr<std::function<void()>> done(static_cast<std::function<void()>*>(context));
        // Not from inside the engine's answer.
        onMain(std::move(*done));
    });
    return true;
}

bool Application::forgetHistory()
{
    if (pictures) pictures->forget();
    for (auto& window : windows) if (window->palette) window->palette->forgetSearches();
    const auto clear = [](Profile& copy) { copy.ClearHistory(); };
    clear(profile);
    typedWatch.Clear();
    forgetIcons();
    if (sinceLastVisit) sinceLastVisit->forgetAll();
    if (!writable) return false;
    if (windows.empty()) writer.Schedule(profile, path);
    else save();
    const auto error = writer.Flush();
    if (!error.empty()) scrubWhenSaved.push_back(clear);
    Profile::ScrubBackups(path, clear);
    return error.empty();
}

void Application::clearLeftOver()
{
    quitNote = std::make_unique<quitclearing::Note>(path.parent_path() / L"clear-on-quit.json");
    const auto left = quitNote->Begin(profile);
    if (!left) return;
    if (left->Has("history")) {
        forgetHistory();
        picturesLeftOver = true; // made after the first window
    }
    if (left->Has("downloads")) downloads->clear();
    clearing = (left->Has("cookies") || left->Has("cache")) && removeSiteData(left->Has("cookies"), left->Has("cache"), left->kept, [this] {
        clearing = false;
        quitNote->Cleared(profile);
    });
    if (!clearing) quitNote->Cleared(profile);
}

void Application::clearAtQuit(std::function<void()> done)
{
    const auto work = quitNote ? quitclearing::WorkOf(profile) : quitclearing::Work {};
    if (work.choices.empty()) return done();
    // What a start has left over is still under way: the next one has it.
    const bool whole = !clearing && (!work.Has("history") || forgetHistory());
    if (work.Has("downloads")) downloads->clearForQuit();
    // Once: when the engine is done, or after two seconds without it.
    static std::function<void()> finish;
    finish = std::move(done);
    static const auto end = [] {
        if (auto call = std::exchange(finish, {})) call();
    };
    if (!work.Has("cookies") && !work.Has("cache")) {
        if (whole) quitNote->End();
        return end();
    }
    if (!removeSiteData(work.Has("cookies"), work.Has("cache"), work.kept, [this, whole] {
            if (!finish) return;
            if (whole) quitNote->End();
            end();
        })) return end();
    SetTimer(nullptr, 0, 2000, [](HWND, UINT, UINT_PTR timer, DWORD) {
        KillTimer(nullptr, timer);
        end();
    });
}
}
