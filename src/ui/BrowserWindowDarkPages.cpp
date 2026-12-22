// Dark Pages (#739; the rules and the page's side are core/DarkPages.h) and
// automatic Picture in Picture (#719, core/AutoPictureInPicture.h).
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "Messages.h"
#include "SharedProfile.h"
#include "core/AutoPictureInPicture.h"
#include "core/DarkPages.h"
#include "core/PageTweaks.h"
#include "core/Profile.h"
#include <Application.h>
#include <InterfaceDefs.h>
#include <MenuItem.h>
#include <WebKit/WebKitView.h>
#include <ctime>
#include <dlfcn.h>
#include <mutex>
#include <utility>

namespace summit {
namespace {
constexpr const char* kDarkKey = "dark-pages";

// What the engine tells pages (prefers-color-scheme) is found the same way.
bool SystemIsDark()
{
    using DarkMode = bool (*)();
    static const auto darkMode = reinterpret_cast<DarkMode>(dlsym(RTLD_DEFAULT, "_Z12ui_dark_modev"));
    return (darkMode && darkMode()) || ui_color(B_DOCUMENT_BACKGROUND_COLOR).Brightness() < 127;
}

// What the private windows found out, for as long as there is one.
std::mutex sPrivateLock;
darkpages::Verdicts sPrivateVerdicts;
int sPrivateWindows = 0;

void TellPrivateWindows()
{
    BMessage changed(kDarkPagesLearned);
    for (int32 i = 0; auto* window = be_app->WindowAt(i); ++i)
        if (dynamic_cast<BrowserWindow*>(window)) window->PostMessage(&changed);
}
}

darkpages::Verdicts BrowserWindow::DarkVerdicts() const
{
    if (fPrivate) {
        std::lock_guard lock(sPrivateLock);
        return sPrivateVerdicts;
    }
    return fShared->Read([](const Profile& profile) { return profile.darkPageSites; });
}

void BrowserWindow::CountPrivateWindow(bool opened)
{
    if (!fPrivate || fTor) return;
    std::lock_guard lock(sPrivateLock);
    sPrivateWindows += opened ? 1 : -1;
    if (!sPrivateWindows) sPrivateVerdicts.Clear();
}

void BrowserWindow::RefreshDarkPages()
{
    const auto settings = fShared->Read([](const Profile& profile) { return profile.darkPages; });
    const bool before = std::exchange(fDarkPages, darkpages::Active(settings, SystemIsDark(), fTor));
    std::string patterns;
    if (fDarkPages)
        for (const auto& pattern : darkpages::Patterns(settings, DarkVerdicts())) patterns += pattern + "\n";
    if (patterns == fDarkPatterns && before == fDarkPages) return;
    fDarkPatterns = std::move(patterns);
    for (auto& tab : fTabs) ApplyDarkPages(tab);
}

// A visit kept off the record in a normal window has no verdicts: a page
// that is dark at once would show that its site was visited before.
void BrowserWindow::ApplyDarkPages(Tab& tab)
{
    if (!tab.view || !tab.extensionViewOrigin.empty() || tab.offTheRecord) return;
#ifdef B_WEBKIT_HAS_EMPTY_VIEW_COLOR
    // A new tab does not start with a white flash.
    constexpr uint32 dark = darkpages::kBackground;
    tab.view->SetEmptyViewColor(fDarkPages ? make_color(dark >> 16, dark >> 8 & 0xff, dark & 0xff) : make_color(255, 255, 255));
#endif
    // No patterns would mean every page.
    if (fDarkPatterns.empty()) tab.view->SetSiteStyleSheet(kDarkKey, "", "");
    else tab.view->SetSiteStyleSheet(kDarkKey, darkpages::StyleSheet().c_str(), fDarkPatterns.c_str());
}

void BrowserWindow::DarkPageMessage(Tab& tab, const char* body)
{
    if (!fDarkPages || tab.offTheRecord) return;
    const auto report = darkpages::ParseMessage(body);
    if (!report) return;
    const int64_t now = std::time(nullptr);
    if (fPrivate) {
        bool changed;
        {
            std::lock_guard lock(sPrivateLock);
            changed = sPrivateVerdicts.Learn(*report, now);
        }
        if (changed) TellPrivateWindows();
        return;
    }
    fShared->Change([&](Profile& profile) -> uint32 {
        const bool changed = profile.darkPageSites.Learn(*report, now);
        return profile.darkPageSites.TakeUnsaved() || changed ? SharedProfile::kDarkPagesChanged : 0;
    }, BMessenger(), true, true);
}

void BrowserWindow::DarkPagesCommand(uint32 what)
{
    if (what == kToggleDarkPages) {
        fShared->Change([](Profile& profile) -> uint32 {
            profile.darkPages.enabled = !profile.darkPages.enabled;
            return SharedProfile::kSettingsChanged;
        });
        return;
    }
    auto* tab = ActiveTab();
    const std::string host = tab ? PageTweakHost(tab->url) : std::string();
    if (host.empty()) return;
    const auto verdicts = DarkVerdicts();
    fShared->Change([&](Profile& profile) -> uint32 {
        const bool dark = darkpages::Darkens(profile.darkPages, verdicts, profile.pageTweaks, host);
        return darkpages::SetSite(profile.darkPages, verdicts, profile.pageTweaks, host, !dark) ? SharedProfile::kSettingsChanged : 0;
    });
}

void BrowserWindow::RefreshPageToolItems()
{
    const auto* tab = ActiveTab();
    const std::string host = tab ? PageTweakHost(tab->url) : std::string();
    const auto verdicts = fDarkPages && !host.empty() ? DarkVerdicts() : darkpages::Verdicts();
    fShared->Read([&](const Profile& profile) {
        if (fDarkPagesItem) {
            fDarkPagesItem->SetMarked(profile.darkPages.enabled);
            fDarkPagesItem->SetEnabled(!fTor);
        }
        if (fDarkSiteItem) {
            const bool can = fDarkPages && !host.empty();
            fDarkSiteItem->SetEnabled(can);
            fDarkSiteItem->SetMarked(can && darkpages::Darkens(profile.darkPages, verdicts, profile.pageTweaks, host));
        }
        if (fAutoPipItem) {
            const bool can = profile.autoPictureInPicture.enabled && !host.empty();
            fAutoPipItem->SetEnabled(can);
            fAutoPipItem->SetMarked(can && autopip::AllowedOn(profile.autoPictureInPicture, tab->url));
        }
        return 0;
    });
}

// Another tab is about to be shown in this one's place.
void BrowserWindow::AutoPictureInPictureLeft(int64 id, int64 shown)
{
    auto* tab = FindTabByID(id);
    if (!tab || !tab->view || tab->processExited || tab->closeQueued || fClosingWindow || fMobile || !fAutoPip) return;
    // Still seen beside the other one.
    if (const auto* tiling = TilingOf(id); tiling && tiling == TilingOf(shown)) return;
    const autopip::TabState state { tab->url, tab->playingAudio, tab->audioMuted || tab->siteMuted, tab->capturingCamera || tab->capturingMicrophone,
        fFullScreenTab == id };
    const auto settings = fShared->Read([](const Profile& profile) { return profile.autoPictureInPicture; });
    if (const auto token = fAutoPipControl.TabLeft(uint64_t(id), state, settings)) StartPictureInPicture(*tab, *token, true);
}

void BrowserWindow::AutoPictureInPictureShown(int64 id)
{
    if (fAutoPipControl.TabShown(uint64_t(id))) EndPictureInPicture();
}

void BrowserWindow::ToggleAutoPictureInPictureSite()
{
    auto* tab = ActiveTab();
    if (!tab) return;
    fShared->Change([&](Profile& profile) -> uint32 {
        auto& settings = profile.autoPictureInPicture;
        return autopip::SetAllowedOn(settings, tab->url, !autopip::AllowedOn(settings, tab->url)) ? SharedProfile::kSettingsChanged : 0;
    });
}

} // namespace summit
#endif
