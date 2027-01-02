// Page Tweaks (#637, docs/page-tweaks.md): a site's own look, from the
// paintbrush's panel (PageTweaksPanel) or View › Page Tweaks…, kept per host
// in the profile (core/PageTweaks.h). Each host's tweaks become a style
// sheet and a script that the engine adds only to that host's pages
// (BWebKitView::SetSiteStyleSheet / SetSiteUserScript), so they apply from
// the page's first paint and cost other sites nothing; the text size is the
// tab's text zoom while it shows the host.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "BookmarkImport.h"
#include "Chrome.h"
#include "FileWork.h"
#include "Messages.h"
#include "PageTweaksPanel.h"
#include "SharedProfile.h"
#include "core/ContentBlockerService.h"
#include "core/PageTweaks.h"
#include "core/Profile.h"
#include <WebKit/WebKitView.h>
#include <StringView.h>
#include <TextControl.h>
#include <Alert.h>
#include <FilePanel.h>
#include <FindDirectory.h>
#include <Path.h>
#include <cmath>
#include <fstream>

namespace summit {
namespace {
constexpr uint64 kTweakCountsQuery = (uint64(1) << 61) + 38, kEditTextQuery = (uint64(1) << 61) + 39;
constexpr uint64 kScriptQuery = (uint64(1) << 61) + 40;
constexpr bigtime_t kPanelReopenGuard = 500000;
const std::string kTweakKeyPrefix = "tweak:";
}

// The sheets and scripts the window's pages should have, by host. None in
// Tor windows: a look of the user's own would tell sites (computed fonts,
// events) something that ties a Tor visit to the usual profile.
std::map<std::string, std::pair<std::string, std::string>> BrowserWindow::WantedPageTweaks() const
{
    std::map<std::string, std::pair<std::string, std::string>> wanted;
    if (fTor) return wanted;
    const auto tweaks = fShared->Read([](const Profile& profile) { return profile.pageTweaks; });
    for (const auto& [host, tweak] : tweaks) {
        auto sheet = PageTweakStyleSheet(tweak), script = PageTweakScript(tweak);
        if (!sheet.empty() || !script.empty()) wanted[host] = { std::move(sheet), std::move(script) };
    }
    return wanted;
}

// Each page has its own user content. fAppliedTweaks is what every page of
// the window has: a new page gets it, and a change goes to every page (the
// engine skips a sheet or script it already has, so only the changed
// site's costs anything).
void BrowserWindow::ApplyPageTweaks(BWebKitView* only)
{
#ifdef B_WEBKIT_HAS_SITE_USER_CONTENT
    auto wanted = only ? fAppliedTweaks : WantedPageTweaks();
    auto apply = [&](BWebKitView* view) {
        for (const auto& [host, content] : fAppliedTweaks)
            if (!wanted.contains(host)) {
                view->SetSiteStyleSheet((kTweakKeyPrefix + host).c_str(), "", "");
                view->SetSiteUserScript((kTweakKeyPrefix + host).c_str(), "", "");
            }
        for (const auto& [host, content] : wanted) {
            const auto patterns = PageTweakPatterns(host);
            view->SetSiteStyleSheet((kTweakKeyPrefix + host).c_str(), content.first.c_str(), patterns.c_str());
            view->SetSiteUserScript((kTweakKeyPrefix + host).c_str(), content.second.c_str(), patterns.c_str());
        }
    };
    if (only) {
        for (const auto& [host, content] : wanted) {
            const auto patterns = PageTweakPatterns(host);
            only->SetSiteStyleSheet((kTweakKeyPrefix + host).c_str(), content.first.c_str(), patterns.c_str());
            only->SetSiteUserScript((kTweakKeyPrefix + host).c_str(), content.second.c_str(), patterns.c_str());
        }
        return;
    }
    if (wanted != fAppliedTweaks) {
        for (auto& tab : fTabs)
            if (tab.view && tab.extensionViewOrigin.empty()) apply(tab.view);
        fAppliedTweaks = std::move(wanted);
    }
    // Text sizes: looked up again for every tab.
    for (auto& tab : fTabs) {
        tab.tweakTextHost = "\n";
        ApplyTweakTextSize(tab);
    }
    if (fTweaksPanel.IsValid()) SendPageTweaksState();
#else
    (void)only;
#endif
}

void BrowserWindow::ApplyTweakTextSize(Tab& tab)
{
#ifdef B_WEBKIT_HAS_TEXT_ZOOM_FACTOR
    if (!tab.view || tab.processExited) return;
    const std::string host = PageTweakHost(tab.url);
    if (host == tab.tweakTextHost) return;
    tab.tweakTextHost = host;
    // Not in Tor windows (see ApplyPageTweaks).
    const int size = host.empty() || fTor ? 100 : fShared->Read([&](const Profile& profile) {
        const auto found = profile.pageTweaks.find(host);
        return found == profile.pageTweaks.end() ? 100 : found->second.TextSize();
    });
    const double factor = size / 100.0;
    if (size == 100) {
        // A site without a size leaves the tab's text zoom (View › Zoom
        // Text Only) alone, unless the last site's size is still on it. A
        // report of 1 can predate that size reaching the engine.
        if (std::fabs(tab.tweakTextZoom - 1) >= 0.001
            && (std::fabs(tab.textZoom - tab.tweakTextZoom) < 0.001 || std::fabs(tab.textZoom - 1) < 0.001)) {
            tab.view->SetTextZoomFactor(1);
            tab.textZoom = 1;
        }
        tab.tweakTextZoom = 1;
        return;
    }
    if (std::fabs(factor - tab.textZoom) >= 0.001) tab.view->SetTextZoomFactor(factor);
    tab.textZoom = tab.tweakTextZoom = factor;
#else
    (void)tab;
#endif
}

void BrowserWindow::RunSiteScript(Tab& tab)
{
    tab.tweakError.clear();
    const auto host = PageTweakHost(tab.url);
    if (!tab.view || tab.processExited || tab.errorView || fTor || tab.offTheRecord
        || host.empty() || !tab.extensionViewOrigin.empty()) return;
    const auto source = fShared->Read([&](const Profile& profile) {
        const auto found = profile.pageTweaks.find(host);
        return found == profile.pageTweaks.end() ? std::string() : TweakProgram(found->second, host, fPrivate, false);
    });
    if (!source.empty())
        tab.view->EvaluateJavaScriptIsolated(source.c_str(), BMessenger(this), kScriptQuery, tab.loadGeneration);
}

void BrowserWindow::TogglePageTweaksPanel()
{
    if (fTweaksPanel.IsValid()) {
        fTweaksPanel.SendMessage(B_QUIT_REQUESTED);
        fTweaksPanel = {};
        return;
    }
    if (fTweaksPanelClosedAt && system_time() - fTweaksPanelClosedAt < kPanelReopenGuard) {
        fTweaksPanelClosedAt = 0;
        return;
    }
    Tab* tab = ActiveTab();
    if (!tab || PageTweakHost(tab->url).empty()) {
        fStatus->SetText("Page tweaks are for websites (http and https pages).");
        return;
    }
    BRect anchor;
    if (fTweaksButton && !fTweaksButton->IsHidden() && fTweaksButton->Window()) anchor = fTweaksButton->ConvertToScreen(fTweaksButton->Bounds());
    else anchor = fAddress->ConvertToScreen(fAddress->Bounds());
    fTweaksPanelTab = tab->id;
    fTweakCounts.clear();
    fResetTweak.reset();
    BMessage state(kPageTweaksState);
    auto* panel = new PageTweaksPanel(this, anchor, state);
    fTweaksPanel = BMessenger(panel);
    SendPageTweaksState();
    panel->Show();
    // How many elements each of the site's hiding rules matches now.
    const auto host = PageTweakHost(tab->url);
    std::vector<std::string> selectors;
    for (const auto& rule : HiddenElementRules(ContentBlockerService::Shared().MyFilters(), host)) selectors.push_back(rule.selector);
    if (!selectors.empty() && tab->view)
        tab->view->EvaluateJavaScriptIsolated(HiddenElementCountScript(selectors).c_str(), BMessenger(this), kTweakCountsQuery, tab->loadGeneration);
}

void BrowserWindow::SendPageTweaksState()
{
    Tab* tab = FindTabByID(fTweaksPanelTab);
    if (!fTweaksPanel.IsValid() || !tab) return;
    const std::string host = PageTweakHost(tab->url);
    const PageTweak tweak = fShared->Read([&](const Profile& profile) {
        const auto found = profile.pageTweaks.find(host);
        return found == profile.pageTweaks.end() ? PageTweak { } : found->second;
    });
    BMessage state(kPageTweaksState);
    state.AddString("host", host.c_str());
    state.AddBool("dark", tweak.dark);
    state.AddString("font", tweak.font.c_str());
    state.AddInt32("textSize", tweak.textSize);
    state.AddBool("hideSticky", tweak.hideSticky);
    state.AddBool("allowCopy", tweak.allowCopy);
    state.AddString("css", tweak.css.c_str());
    state.AddString("script", tweak.script.c_str());
    state.AddBool("runScript", tweak.runScript);
    state.AddBool("runInPrivate", tweak.runInPrivate);
    state.AddBool("off", tweak.off);
    state.AddBool("any", !tweak.Empty());
    state.AddString("tint", tweak.tint.c_str());
    state.AddInt32("tintStrength", tweak.tintStrength);
    state.AddInt32("contrast", tweak.contrast);
    state.AddInt32("brightness", tweak.brightness);
    state.AddInt32("saturation", tweak.saturation);
    state.AddString("letterCase", tweak.letterCase.c_str());
    state.AddString("error", tab->tweakError.c_str());
    state.AddBool("editing", tab->editingGeneration == int64(tab->loadGeneration));
    state.AddBool("saved", !Unrecorded(*tab));
    state.AddBool("canUndoReset", fResetTweak && fResetTweak->first == host && tweak.Empty());
    // Dark without the tweak: its background is.
    const auto& color = tab->pageBackground;
    state.AddBool("pageDark", color.alpha && 0.2126 * color.red + 0.7152 * color.green + 0.0722 * color.blue < 96);
    std::vector<std::string> counts;
    for (size_t start = 0; !fTweakCounts.empty() && start <= fTweakCounts.size();) {
        size_t end = fTweakCounts.find(',', start);
        if (end == std::string::npos) end = fTweakCounts.size();
        counts.push_back(fTweakCounts.substr(start, end - start));
        start = end + 1;
    }
    size_t index = 0;
    for (const auto& rule : HiddenElementRules(ContentBlockerService::Shared().MyFilters(), host)) {
        const std::string count = index < counts.size() ? counts[index] : std::string();
        ++index;
        state.AddString("hidden", (std::to_string(rule.line) + "\t" + rule.selector + "\t" + count).c_str());
    }
    fTweaksPanel.SendMessage(&state);
}

void BrowserWindow::PageTweakChange(const BMessage& message)
{
    Tab* tab = FindTabByID(fTweaksPanelTab);
    if (!tab) return;
    const std::string host = PageTweakHost(tab->url);
    const std::string field = message.GetString("field", "");
    if (host.empty()) return;
    // The page went to another site while the panel was open.
    if (host != message.GetString("host", "")) {
        SendPageTweaksState();
        return;
    }
    if (field == "editText") {
        // This page only, never kept.
        if (tab->view)
            tab->view->EvaluateJavaScriptIsolated(kPageTweakEditTextScript, BMessenger(this), kEditTextQuery, tab->loadGeneration);
        return;
    }
    if (field == "export") { ExportPageTweaks(host); return; }
    // Not from private windows or off-the-record visits: nothing of them is kept.
    if (Unrecorded(*tab)) { SendPageTweaksState(); return; }
    if (field == "import") {
        if (!fTweaksImport) {
            BMessenger target(this);
            fTweaksImport = std::make_unique<BFilePanel>(B_OPEN_PANEL, &target, nullptr, B_FILE_NODE, false, new BMessage(kPageTweaksImport));
            fTweaksImport->Window()->SetTitle("Summit: Import page tweaks");
        }
        fTweaksImport->Show();
        return;
    }
    if (field == "removeHidden") {
        const int32 line = message.GetInt32("line", 0);
        auto& blocker = ContentBlockerService::Shared();
        const auto filters = blocker.MyFilters();
        bool found = false;
        for (const auto& rule : HiddenElementRules(filters, host)) found |= rule.line == size_t(line);
        if (found) blocker.SetMyFilters(RemoveFilterLine(filters, line));
        fTweakCounts.clear();
        SendPageTweaksState();
        return;
    }
    if (field == "script" && !ValidTweakScript(message.GetString("value", ""))) {
        tab->tweakError = "Script exceeds 32 KiB.";
        SendPageTweaksState();
        return;
    }
    fShared->Change([&](Profile& profile) -> uint32 {
        PageTweak tweak = profile.pageTweaks.contains(host) ? profile.pageTweaks[host] : PageTweak { };
        const PageTweak before = tweak;
        if (field == "dark") tweak.dark = message.GetBool("value", false);
        else if (field == "hideSticky") tweak.hideSticky = message.GetBool("value", false);
        else if (field == "allowCopy") tweak.allowCopy = message.GetBool("value", false);
        else if (field == "off") tweak.off = message.GetBool("value", false);
        else if (field == "tint") tweak.tint = message.GetString("value", "");
        else if (field == "tintStrength") tweak.tintStrength = message.GetInt32("value", 30);
        else if (field == "contrast") tweak.contrast = message.GetInt32("value", 100);
        else if (field == "brightness") tweak.brightness = message.GetInt32("value", 100);
        else if (field == "saturation") tweak.saturation = message.GetInt32("value", 100);
        else if (field == "letterCase") tweak.letterCase = message.GetString("value", "");
        else if (field == "font") tweak.font = message.GetString("value", "");
        else if (field == "textSize") tweak.textSize = message.GetInt32("value", 100);
        else if (field == "css") tweak.css = message.GetString("value", "");
        else if (field == "script") {
            tweak.script = message.GetString("value", "");
            tweak.runScript = message.GetBool("runScript", false);
            tweak.runInPrivate = message.GetBool("runInPrivate", false);
        } else if (field == "reset") tweak = { };
        else if (field == "undoReset" && fResetTweak && fResetTweak->first == host && tweak.Empty()) tweak = fResetTweak->second;
        tweak = SanitizedTweak(std::move(tweak));
        if (tweak == before) return 0;
        // Undo Reset is there until the next change, or until the panel closes.
        if (field == "reset") fResetTweak.emplace(host, before);
        else fResetTweak.reset();
        if (tweak.Empty()) profile.pageTweaks.erase(host);
        else if (profile.pageTweaks.size() < kMaximumPageTweaks || profile.pageTweaks.contains(host)) profile.pageTweaks[host] = tweak;
        else return 0;
        return SharedProfile::kSettingsChanged;
    });
    if (field == "script" || field == "reset" || field == "undoReset" || field == "off") {
        RunSiteScript(*tab);
        SendPageTweaksState();
    }
}

void BrowserWindow::ExportPageTweaks(const std::string& host)
{
    if (!fTweaksExport) {
        BMessenger target(this);
        fTweaksExport = std::make_unique<BFilePanel>(B_SAVE_PANEL, &target, nullptr, 0, false);
        fTweaksExport->Window()->SetTitle("Summit: Export page tweaks");
        // The name before the folder: the panel looks at it then to enable Save.
        fTweaksExport->SetSaveText("site.summit-tweaks.json");
        if (BPath home; find_directory(B_USER_DIRECTORY, &home) == B_OK) fTweaksExport->SetPanelDirectory(home.Path());
    }
    BMessage chosen(kPageTweaksExport);
    chosen.AddString("host", host.c_str());
    fTweaksExport->SetMessage(&chosen);
    fTweaksExport->SetSaveText((host + ".summit-tweaks.json").c_str());
    fTweaksExport->Show();
}

// Files are read and written beside the window's thread.
void BrowserWindow::PageTweaksFileMessage(const BMessage& message)
{
    if (message.what == kPageTweaksExport) {
        const std::string host = message.GetString("host", ""), name = message.GetString("name", "");
        entry_ref directory;
        if (message.FindRef("directory", &directory) != B_OK || name.empty()) return;
        BPath path(&directory);
        if (path.Append(name.c_str()) != B_OK) return;
        const auto text = fShared->Read([&](const Profile& profile) {
            const auto found = profile.pageTweaks.find(host);
            return found == profile.pageTweaks.end() ? std::string() : WritePageTweakFile(host, found->second);
        });
        if (text.empty()) return;
        WorkOnFile(BMessenger(this), [text, name, path = std::string(path.Path())] {
            const auto error = WriteBookmarksFile(path, text);
            BMessage done(kFileWorkDone);
            if (!error.empty()) done.AddString("error", ("Could not export the tweaks: " + error).c_str());
            else done.AddString("text", ("Exported the tweaks to " + name + ".").c_str());
            return done;
        });
        return;
    }
    if (entry_ref ref; message.FindRef("refs", &ref) == B_OK) {
        WorkOnFile(BMessenger(this), [path = std::string(BPath(&ref).Path())] {
            std::string text(kMaximumPageTweakFile + 1, '\0');
            std::ifstream file(path, std::ios::binary);
            file.read(text.data(), text.size());
            text.resize(size_t(std::max<std::streamsize>(file.gcount(), 0)));
            BMessage read(kPageTweaksImport);
            read.AddString("text", text.c_str());
            return read;
        });
        return;
    }
    if (!message.HasString("text")) return; // Cancel
    const auto file = ReadPageTweakFile(message.GetString("text", ""));
    if (!file) {
        fStatus->SetText("Not imported: this is no file of page tweaks.");
        return;
    }
    const bool replaces = fShared->Read([&](const Profile& profile) { return profile.pageTweaks.contains(file->host) && !(profile.pageTweaks.at(file->host) == file->tweak); });
    if (replaces && !message.HasInt32("which")) {
        auto* alert = new BAlert("Import page tweaks", (file->host + " has tweaks already. Replace them with those of the file?").c_str(), "Cancel", "Replace");
        alert->SetShortcut(0, B_ESCAPE);
        alert->Go(new BInvoker(new BMessage(message), this));
        return;
    }
    if (message.GetInt32("which", 1) != 1) return;
    fShared->Change([&](Profile& profile) -> uint32 {
        if (profile.pageTweaks.size() >= kMaximumPageTweaks && !profile.pageTweaks.contains(file->host)) return 0;
        profile.pageTweaks[file->host] = file->tweak;
        return SharedProfile::kSettingsChanged;
    });
    const std::string notice = "Imported the tweaks of " + file->host + (file->tweak.script.empty() ? "." : ". Its script does not run until you allow it.");
    fStatus->SetText(notice.c_str());
    if (auto* tab = ActiveTab()) {
        // Longer than the page's own reaction to the new look.
        tab->notice = notice;
        tab->noticeUntil = system_time() + 10 * 1000000LL;
    }
}

bool BrowserWindow::PageTweaksMessage(BMessage& message)
{
    switch (message.what) {
    case kPageTweaksExport: case kPageTweaksImport: PageTweaksFileMessage(message); return true;
    case kTogglePageTweaks: TogglePageTweaksPanel(); return true;
    case kPageTweaksClosed: {
        BMessenger panel;
        if (message.FindMessenger("panel", &panel) != B_OK || panel != fTweaksPanel) return true;
        fTweaksPanel = {};
        if (message.GetBool("deactivated", false)) fTweaksPanelClosedAt = system_time();
        return true;
    }
    case kPageTweakChange: PageTweakChange(message); return true;
    case B_WEBKIT_JAVASCRIPT_RESULT: {
        const uint64 identifier = message.GetUInt64("identifier", 0);
        if (identifier != kTweakCountsQuery && identifier != kEditTextQuery && identifier != kScriptQuery) return false;
        BMessenger view;
        Tab* tab = message.FindMessenger("view", &view) == B_OK ? FindTab(view) : nullptr;
        if (identifier == kScriptQuery) {
            if (tab && message.GetUInt64("generation", 0) == tab->loadGeneration) {
                tab->tweakError = message.GetString("result", message.GetString("error", "Script failed"));
                if (tab->id == fTweaksPanelTab) SendPageTweaksState();
            }
            return true;
        }
        if (!tab || tab->id != fTweaksPanelTab) return true;
        const std::string result = message.GetString("result", "");
        if (identifier == kEditTextQuery) tab->editingGeneration = result == "on" ? int64(tab->loadGeneration) : -1;
        else fTweakCounts = result.size() < 10000 ? result : std::string();
        SendPageTweaksState();
        return true;
    }
    }
    return false;
}

} // namespace summit
#endif
