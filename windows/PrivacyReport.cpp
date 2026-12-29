#include "OwnPages.h"
#include "ExtensionsWin.h"
#include "core/ContentBlockerService.h"
#include <WebKit/WKArray.h>
#include <ctime>

extern "C" {
using ProtectionEvent = void (*)(uint64_t page, const char* kind, const char* url, const char* list, const char* type, const char* alias, const char* pageURL, void*);
__declspec(dllimport) void webkit_summit_content_blocker_set_event_handler(ProtectionEvent, void*);
}

namespace summit::win {
namespace {
// A busy page reports many events a second.
constexpr UINT kSaveDelay = 30'000;
int64_t now() { return std::time(nullptr); }
}

PrivacyReport::PrivacyReport(Application& app) : fPath(app.path.parent_path() / L"privacy-stats.json"), fKeep(app.writable)
{
    // One that cannot be read is not worth a question.
    std::string error;
    if (fKeep) fStats.Load(fPath, error);
    webkit_summit_content_blocker_set_event_handler(happened, this);
}

PrivacyReport::~PrivacyReport()
{
    webkit_summit_content_blocker_set_event_handler(nullptr, nullptr);
    save();
}

std::string PrivacyReport::render(const std::string&)
{
    fStats.Prune(now());
    return RenderPrivacyReportPage(fStats.MakeReport(now(), 20), now(), nullptr, {}, false);
}

void PrivacyReport::happened(uint64_t page, const char* kindText, const char* url, const char* list, const char* type, const char* alias, const char* pageURL, void* data)
{
    auto* app = Application::shared;
    if (!app || !page || !kindText) return;
    auto& self = *static_cast<PrivacyReport*>(data);
    const auto text = [](const char* value) { return std::string(value ? value : ""); };
    const std::string kind = kindText;
    const bool blocked = kind == "blocked" || kind == "redirected" || kind == "cloaked";
    if (!blocked && kind != "cookies" && kind != "https") return;
    const auto counts = [&] {
        for (const auto& window : app->windows) {
            if (window->privateMode) continue;
            for (const auto& tab : window->tabs) if (tab->page && !tab->unrecorded() && WKSummitExtensionsPageIdentifier(tab->page) == page) return true;
        }
        return false;
    };
    if (!counts()) return;
    if (kind == "cookies") self.fStats.RecordCookiesRefused(now());
    else if (kind == "https") self.fStats.RecordHttpsUpgrade(now());
    else {
        const bool cloaked = kind == "cloaked";
        const auto why = ContentBlockerService::Shared().WhyBlocked(text(url), text(list));
        // Cookie notices and annoyances are neither trackers nor ads.
        if (!cloaked && (why.category == contentblocker::Category::CookieNotices || why.category == contentblocker::Category::Annoyances)) return;
        // Another name of a tracker's host counts as that tracker.
        self.fStats.RecordBlocked(now(), cloaked && !text(alias).empty() ? text(alias) : text(url), text(pageURL), cloaked || why.tracker, text(type));
    }
    self.changed();
}

void PrivacyReport::listed(WKPageRef page, WKURLRef url, WKArrayRef lists, WKArrayRef notes, const void*)
{
    auto* app = Application::shared;
    if (!app || !app->privacyReport) return;
    constexpr std::string_view type = "summit:type:"; // only of a request that was stopped or replaced
    const auto count = std::min(WKArrayGetSize(lists), WKArrayGetSize(notes));
    for (size_t i = 0; i < count; ++i) {
        const auto list = utf8(string(static_cast<WKStringRef>(WKArrayGetItemAtIndex(lists, i))));
        const auto note = utf8(string(static_cast<WKStringRef>(WKArrayGetItemAtIndex(notes, i))));
        if (!list.starts_with("summit-") || !note.starts_with(type)) continue;
        happened(WKSummitExtensionsPageIdentifier(page), "blocked", urlString(url).c_str(), list.c_str(), note.c_str() + type.size(), nullptr,
            urlString(adopt(WKPageCopyActiveURL(page)).get()).c_str(), app->privacyReport.get());
        return; // one request
    }
}

void PrivacyReport::dangerousBlocked()
{
    fStats.RecordDangerousBlocked(now());
    changed();
}

void PrivacyReport::changed()
{
    fUnsaved = true;
    if (fTimer || !fKeep) return;
    fTimer = SetTimer(nullptr, 0, kSaveDelay, [](HWND, UINT, UINT_PTR id, DWORD) {
        KillTimer(nullptr, id);
        if (auto* app = Application::shared; app && app->privacyReport && app->privacyReport->fTimer == id) app->privacyReport->save();
    });
}

void PrivacyReport::save()
{
    if (fTimer) KillTimer(nullptr, std::exchange(fTimer, 0));
    if (!fUnsaved || !fKeep) return;
    fStats.Prune(now());
    std::string error;
    fUnsaved = !fStats.Save(fPath, error);
}

void PrivacyReport::forget(int64_t since)
{
    if (!(since > 0 ? fStats.ForgetSince(since) : fStats.ForgetAll())) return;
    fUnsaved = true;
    save();
}

void PrivacyReport::forgetSite(const std::string& site)
{
    if (!fStats.ForgetSite(site)) return;
    fUnsaved = true;
    save();
}
}
