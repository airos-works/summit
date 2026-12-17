#include "SinceLastVisit.h"

#include <WebKit/WKFrameInfoRef.h>
#include <WebKit/WKScriptMessageRef.h>
#include <WebKit/WKString.h>
#include <WebKit/WKURL.h>
#include <thread>

namespace summit::win {

WinSinceLastVisit::WinSinceLastVisit(Application& application)
    : app(application)
    , store(std::make_shared<sincelastvisit::Store>(app.path.parent_path() / L"since-last-visit"))
{
    // Pages not visited for longer than the setting, a while after start.
    std::thread([store = store, enabled = app.profile.sinceLastVisit.enabled, days = app.profile.sinceLastVisit.keepDays] {
        std::this_thread::sleep_for(std::chrono::seconds(20));
        if (enabled) store->Prune(sincelastvisit::Now(), days);
        else store->ForgetAll();
    }).detach();
}

void WinSinceLastVisit::install(WKUserContentControllerRef controller, Install add)
{
    if (!controller || !add) return;
    // Installed while the feature is off too: the script asks first and
    // does nothing more then, so turning it on needs no new window.
    auto script = adopt(WKStringCreateWithUTF8CString(sincelastvisit::kSinceLastVisitScript));
    auto name = adopt(WKStringCreateWithUTF8CString(sincelastvisit::kHandlerName));
    add(controller, name.get(), script.get(), message, this);
}

void WinSinceLastVisit::message(WKScriptMessageRef message, WKCompletionListenerRef listener, const void* context)
{
    auto& self = *static_cast<WinSinceLastVisit*>(const_cast<void*>(context));
    auto respond = [&](const std::string& text) {
        if (listener) WKCompletionListenerComplete(listener, adopt(WKStringCreateWithUTF8CString(text.c_str())).get());
    };
    auto frame = WKScriptMessageGetFrameInfo(message);
    auto page = frame && WKFrameInfoGetIsMainFrame(frame) ? WKFrameInfoGetPage(frame) : nullptr;
    auto body = WKScriptMessageGetBody(message);
    if (!page || !body || WKGetTypeID(body) != WKStringGetTypeID()) return respond("{}");
    // Only regular windows' pages get the script; a page that is not in one
    // (any more) is answered as unrecorded.
    bool recorded = false;
    for (const auto& window : self.app.windows)
        for (const auto& tab : window->tabs)
            if (tab->page == page && !window->privateMode) recorded = true;
    const auto url = urlString(adopt(WKPageCopyCommittedURL(page)).get());
    // A file of a few kilobytes, read and written here: the completion
    // listener is the UI thread's.
    auto outcome = sincelastvisit::Handle(*self.store, self.app.profile.sinceLastVisit, url,
        utf8(string(static_cast<WKStringRef>(body))), sincelastvisit::Now(), !recorded);
    respond(outcome.reply);
    // Turn Off for <site>, from the counter's menu.
    if (!outcome.turnOff.empty() && self.app.profile.sinceLastVisit.offSites.insert(outcome.turnOff).second)
        self.app.schedule();
}

void WinSinceLastVisit::forgetAll()
{
    std::thread([store = store] { store->ForgetAll(); }).detach();
}

void WinSinceLastVisit::prune(int days)
{
    std::thread([store = store, days] { store->Prune(sincelastvisit::Now(), days); }).detach();
}

void WinSinceLastVisit::menu(HMENU settings, bool enabled)
{
    const auto& preferences = app.profile.sinceLastVisit;
    auto add = [](HMENU menu, unsigned id, const std::wstring& text, bool on = true, bool checked = false) {
        AppendMenuW(menu, MF_STRING | (on ? 0 : MF_GRAYED) | (checked ? MF_CHECKED : 0), id, text.c_str());
    };
    auto root = CreatePopupMenu();
    AppendMenuW(settings, MF_POPUP, reinterpret_cast<UINT_PTR>(root), L"Since &Last Visit");
    add(root, SinceLastVisitToggle, L"Show what changed since my last visit", enabled, preferences.enabled);
    auto styles = CreatePopupMenu();
    for (size_t i = 0; i < std::size(sincelastvisit::kStyles); ++i)
        add(styles, SinceLastVisitStyle + unsigned(i), wide(sincelastvisit::kStyles[i].label), true,
            preferences.style == sincelastvisit::kStyles[i].id);
    AppendMenuW(root, MF_POPUP | (preferences.enabled ? 0 : MF_GRAYED), reinterpret_cast<UINT_PTR>(styles), L"Show changes");
    auto gaps = CreatePopupMenu();
    for (size_t i = 0; i < std::size(SinceLastVisitPreferences::kGapChoices); ++i)
        add(gaps, SinceLastVisitGap + unsigned(i), wide(sincelastvisit::GapLabel(SinceLastVisitPreferences::kGapChoices[i])), true,
            preferences.gapMinutes == SinceLastVisitPreferences::kGapChoices[i]);
    AppendMenuW(root, MF_POPUP | (preferences.enabled ? 0 : MF_GRAYED), reinterpret_cast<UINT_PTR>(gaps), L"A new visit after");
    auto keeps = CreatePopupMenu();
    for (size_t i = 0; i < std::size(SinceLastVisitPreferences::kKeepChoices); ++i)
        add(keeps, SinceLastVisitKeep + unsigned(i), wide(sincelastvisit::KeepLabel(SinceLastVisitPreferences::kKeepChoices[i])), true,
            preferences.keepDays == SinceLastVisitPreferences::kKeepChoices[i]);
    AppendMenuW(root, MF_POPUP, reinterpret_cast<UINT_PTR>(keeps), L"Remember pages for");
    // The sites where it is off: choosing one turns it on again there.
    offSites.assign(preferences.offSites.begin(), preferences.offSites.end());
    if (offSites.size() > SinceLastVisitSiteLimit) offSites.resize(SinceLastVisitSiteLimit);
    auto sites = CreatePopupMenu();
    if (offSites.empty()) add(sites, 0, L"None (turn it off for a site from the page’s counter)", false);
    for (size_t i = 0; i < offSites.size(); ++i)
        add(sites, SinceLastVisitSite + unsigned(i), L"Turn on again for " + wide(offSites[i]));
    AppendMenuW(root, MF_POPUP, reinterpret_cast<UINT_PTR>(sites), L"Sites where it is off");
    AppendMenuW(root, MF_SEPARATOR, 0, nullptr);
    add(root, SinceLastVisitForget, L"Forget remembered pages…", enabled);
}

bool WinSinceLastVisit::command(unsigned id)
{
    auto& preferences = app.profile.sinceLastVisit;
    if (id == SinceLastVisitToggle) preferences.enabled = !preferences.enabled;
    else if (id >= SinceLastVisitStyle && id - SinceLastVisitStyle < std::size(sincelastvisit::kStyles))
        preferences.style = sincelastvisit::kStyles[id - SinceLastVisitStyle].id;
    else if (id >= SinceLastVisitGap && id - SinceLastVisitGap < std::size(SinceLastVisitPreferences::kGapChoices))
        preferences.gapMinutes = SinceLastVisitPreferences::kGapChoices[id - SinceLastVisitGap];
    else if (id >= SinceLastVisitKeep && id - SinceLastVisitKeep < std::size(SinceLastVisitPreferences::kKeepChoices)) {
        preferences.keepDays = SinceLastVisitPreferences::kKeepChoices[id - SinceLastVisitKeep];
        prune(preferences.keepDays);
    } else if (id >= SinceLastVisitSite && id - SinceLastVisitSite < offSites.size())
        preferences.offSites.erase(offSites[id - SinceLastVisitSite]);
    else if (id == SinceLastVisitForget) {
        HWND owner = GetForegroundWindow();
        if (MessageBoxW(owner, L"Forget every page Since Last Visit remembers? The next visit to each page then shows no changes.",
                L"Summit", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES)
            forgetAll();
        return true;
    } else
        return false;
    app.schedule();
    return true;
}

}
