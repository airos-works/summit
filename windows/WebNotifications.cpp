// Notifications of websites (#942): Notification and a service worker's
// showNotification() as Windows notifications with the site's name. A click
// goes back to the tab. The engine refuses them in private and Tor windows.
#include "SiteQuestions.h"
#include "ExtensionDesk.h"
#include "MainThread.h"
#include <WebKit/WKArray.h>
#include <WebKit/WKContext.h>
#include <WebKit/WKDictionary.h>
#include <WebKit/WKMutableDictionary.h>
#include <WebKit/WKNotification.h>
#include <WebKit/WKNotificationManager.h>
#include <WebKit/WKNotificationPermissionRequest.h>
#include <WebKit/WKNotificationProvider.h>
#include <WebKit/WKNumber.h>
#include <WebKit/WKSecurityOriginRef.h>
#include <roapi.h>
#include <wincodec.h>
#include <windows.data.xml.dom.h>
#include <windows.ui.notifications.h>
#include <wrl/client.h>
#include <wrl/event.h>
#include <wrl/implements.h>
#include <wrl/wrappers/corewrappers.h>

namespace summit::win {
namespace {
namespace ui = ABI::Windows::UI::Notifications;
namespace xml = ABI::Windows::Data::Xml::Dom;
using Microsoft::WRL::Callback;
using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::FtmBase;
using Microsoft::WRL::Implements;
using Microsoft::WRL::RuntimeClassFlags;
using Microsoft::WRL::Wrappers::HStringReference;
using Activated = ABI::Windows::Foundation::ITypedEventHandler<ui::ToastNotification*, IInspectable*>;
using Dismissed = ABI::Windows::Foundation::ITypedEventHandler<ui::ToastNotification*, ui::ToastDismissedEventArgs*>;

// Windows calls from threads of its own.
template<typename Handler, typename Call> ComPtr<Handler> agile(Call call)
{
    return Callback<Implements<RuntimeClassFlags<ClassicCom>, Handler, FtmBase>>(std::move(call));
}

// The name and the icon that Windows shows, and the entry in its settings.
// The installer takes the key away again.
constexpr wchar_t kApplication[] = L"airOS.Summit";
constexpr wchar_t kKey[] = L"Software\\Classes\\AppUserModelId\\airOS.Summit";
constexpr size_t kMost = 200;

struct Posted {
    ComPtr<ui::IToastNotification> toast;
    WKNotificationManagerRef manager = nullptr;
    int64_t tab = 0;
    std::string origin, tag;
};
// Main thread only.
std::map<uint64_t, Posted> posted;
std::map<std::string, bool> applied;
ComPtr<ui::IToastNotifier> notifier;
bool failed = false;

bool open()
{
    if (notifier || failed) return !failed;
    failed = true;
    auto* app = Application::shared;
    if (!app) return false;
    const auto picture = (app->path.parent_path() / L"Notification.png").wstring();
    if (GetFileAttributesW(picture.c_str()) == INVALID_FILE_ATTRIBUTES)
        if (const auto icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, 64, 64, 0))) {
            savePicture(icon, nullptr, picture);
            DestroyIcon(icon);
        }
    auto set = [](const wchar_t* name, const std::wstring& value) {
        return RegSetKeyValueW(HKEY_CURRENT_USER, kKey, name, REG_SZ, value.c_str(), DWORD((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    };
    if (!set(L"DisplayName", L"Summit")) return false;
    set(L"IconUri", picture);
    ComPtr<ui::IToastNotificationManagerStatics> manager;
    if (FAILED(RoGetActivationFactory(HStringReference(RuntimeClass_Windows_UI_Notifications_ToastNotificationManager).Get(), IID_PPV_ARGS(&manager)))
        || FAILED(manager->CreateToastNotifierWithId(HStringReference(kApplication).Get(), &notifier))) return false;
    failed = false;
    return true;
}

// Whether Windows shows them: its own switch, or the one for Summit.
bool windowsShows()
{
    ui::NotificationSetting setting = ui::NotificationSetting_Enabled;
    // Unknown until the first one: then there is nothing against it.
    return !open() || FAILED(notifier->get_Setting(&setting)) || setting == ui::NotificationSetting_Enabled;
}

std::wstring escaped(const std::wstring& text)
{
    std::wstring result;
    for (size_t i = 0; i < text.size() && result.size() < 2000; ++i) {
        const auto c = text[i];
        if (c == L'&') result += L"&amp;";
        else if (c == L'<') result += L"&lt;";
        else if (c == L'>') result += L"&gt;";
        else if (c == L'"') result += L"&quot;";
        else if (c >= 0xD800 && c < 0xDC00 && i + 1 < text.size() && text[i + 1] >= 0xDC00 && text[i + 1] < 0xE000) {
            result += c;
            result += text[++i];
        } else if ((c >= 0x20 && c < 0xD800) || (c >= 0xE000 && c < 0xFFFE) || c == L'\n' || c == L'\t') result += c;
    }
    return result;
}

void toldClosed(uint64_t id, const Posted& one)
{
    WKTypeRef number = WKUInt64Create(id);
    const auto ids = adopt(WKArrayCreateAdoptingValues(&number, 1));
    WKNotificationManagerProviderDidCloseNotifications(one.manager, ids.get());
}

void hide(uint64_t id, bool tell)
{
    const auto found = posted.find(id);
    if (found == posted.end()) return;
    const auto one = std::move(found->second);
    posted.erase(found);
    if (notifier) notifier->Hide(one.toast.Get());
    if (tell) toldClosed(id, one);
}

void clicked(uint64_t id)
{
    auto* app = Application::shared;
    const auto found = posted.find(id);
    if (!app || found == posted.end()) return;
    const auto one = found->second;
    auto* tab = app->findTab(one.tab);
    // A worker's belongs to no tab: one of its site.
    if (!one.tab)
        for (const auto& window : app->windows)
            for (const auto& candidate : window->tabs)
                if (!tab && !candidate->apart() && !window->closing && ProtocolOrigin(candidate->record.url) == one.origin) tab = candidate.get();
    if (tab && !tab->window.closing) {
        auto& window = tab->window;
        if (IsIconic(window.hwnd)) ShowWindow(window.hwnd, SW_RESTORE);
        window.showTab(tab->id);
        SetForegroundWindow(GetLastActivePopup(window.hwnd));
    } else if (!one.tab)
        if (auto* window = app->openAsked(false, one.origin + "/")) SetForegroundWindow(window->hwnd);
    WKNotificationManagerProviderDidClickNotification(one.manager, id);
    // Windows takes it away with the click; the page closes it when it likes.
    if (posted.contains(id)) hide(id, true);
}

// Makes the notification and hears of it, on the main thread: activated with
// the button's arguments, and dismissed when the person took it away.
ComPtr<ui::IToastNotification> make(const std::wstring& content, std::function<void(std::wstring)> activated, std::function<void()> dismissed)
{
    ComPtr<IInspectable> made;
    ComPtr<xml::IXmlDocumentIO> io;
    ComPtr<xml::IXmlDocument> document;
    ComPtr<ui::IToastNotificationFactory> factory;
    ComPtr<ui::IToastNotification> toast;
    if (FAILED(RoActivateInstance(HStringReference(RuntimeClass_Windows_Data_Xml_Dom_XmlDocument).Get(), &made)) || FAILED(made.As(&io))
        || FAILED(made.As(&document)) || FAILED(io->LoadXml(HStringReference(content.c_str(), UINT32(content.size())).Get()))
        || FAILED(RoGetActivationFactory(HStringReference(RuntimeClass_Windows_UI_Notifications_ToastNotification).Get(), IID_PPV_ARGS(&factory)))
        || FAILED(factory->CreateToastNotification(document.Get(), &toast))) return {};
    EventRegistrationToken token {};
    toast->add_Activated(agile<Activated>([activated](ui::IToastNotification*, IInspectable* event) {
        std::wstring arguments;
        ComPtr<ui::IToastActivatedEventArgs> details;
        HSTRING text = nullptr;
        if (event && SUCCEEDED(event->QueryInterface(IID_PPV_ARGS(&details))) && SUCCEEDED(details->get_Arguments(&text))) {
            UINT32 length = 0;
            const auto* start = WindowsGetStringRawBuffer(text, &length);
            arguments.assign(start, length);
            WindowsDeleteString(text);
        }
        onMain([activated, arguments] { activated(arguments); });
        return S_OK;
    }).Get(), &token);
    toast->add_Dismissed(agile<Dismissed>([dismissed](ui::IToastNotification*, ui::IToastDismissedEventArgs* event) {
        ui::ToastDismissalReason reason = ui::ToastDismissalReason_TimedOut;
        if (event && SUCCEEDED(event->get_Reason(&reason)) && reason == ui::ToastDismissalReason_UserCanceled) onMain(dismissed);
        return S_OK;
    }).Get(), &token);
    return toast;
}

// Those of extensions.
struct Desk {
    ComPtr<ui::IToastNotification> toast;
    DeskNotification what;
};
std::map<uint64_t, Desk> desks;

// The person took it away. One that only moved to the notification center can
// still be clicked there.
void dismissed(uint64_t id)
{
    const auto found = posted.find(id);
    if (found == posted.end()) return;
    const auto one = std::move(found->second);
    posted.erase(found);
    toldClosed(id, one);
}

void show(WKPageRef page, WKNotificationRef notification, const void* info)
{
    auto* app = Application::shared;
    const auto manager = static_cast<WKNotificationManagerRef>(info);
    const auto id = WKNotificationGetID(notification);
    Posted one { nullptr, manager, 0, utf8(string(adopt(WKSecurityOriginCopyToString(WKNotificationGetSecurityOrigin(notification))).get())),
        utf8(string(adopt(WKNotificationCopyTag(notification)).get())) };
    auto refuse = [&] { toldClosed(id, one); };
    if (!app || !open()) return refuse();
    if (page) {
        for (const auto& window : app->windows)
            for (const auto& tab : window->tabs)
                if (tab->page == page && !tab->apart()) one.tab = tab->id;
        if (!one.tab) return refuse();
    }
    // One with the tag of an earlier one takes its place.
    std::vector<uint64_t> old;
    if (!one.tag.empty())
        for (const auto& [other, earlier] : posted)
            if (earlier.origin == one.origin && earlier.tag == one.tag) old.push_back(other);
    if (posted.size() >= kMost) old.push_back(posted.begin()->first);
    for (const auto other : old) hide(other, true);

    auto title = string(adopt(WKNotificationCopyTitle(notification)).get());
    const auto body = string(adopt(WKNotificationCopyBody(notification)).get());
    if (title.empty()) title = siteInQuestion(one.origin);
    std::wstring content = L"<toast launch=\"site\"><visual><binding template=\"ToastGeneric\"><text>" + escaped(title) + L"</text>";
    if (!body.empty()) content += L"<text>" + escaped(body) + L"</text>";
    content += L"<text placement=\"attribution\">" + escaped(siteInQuestion(one.origin)) + L"</text>";
    if (const auto picture = siteIconFile(one.origin + "/"); !picture.empty())
        content += L"<image placement=\"appLogoOverride\" src=\"" + escaped(picture) + L"\"/>";
    content += L"</binding></visual>";
    if (WKNotificationGetAlert(notification) & kWKNotificationAlertSilent) content += L"<audio silent=\"true\"/>";
    content += L"</toast>";

    one.toast = make(content, [id](std::wstring) { clicked(id); }, [id] { dismissed(id); });
    if (!one.toast || FAILED(notifier->Show(one.toast.Get()))) return refuse();
    posted[id] = std::move(one);
    WKNotificationManagerProviderDidShowNotification(manager, id);
}

}

uint64_t showDeskNotification(DeskNotification what)
{
    static uint64_t last = 0;
    if (!open()) return 0;
    if (desks.size() >= kMost) hideDeskNotification(desks.begin()->first);
    const auto id = ++last;
    std::wstring content = L"<toast launch=\"self\"><visual><binding template=\"ToastGeneric\"><text>" + escaped(what.title.empty() ? what.source : what.title) + L"</text>";
    if (!what.text.empty()) content += L"<text>" + escaped(what.text) + L"</text>";
    content += L"<text placement=\"attribution\">" + escaped(what.source) + L"</text></binding></visual>";
    std::wstring buttons;
    for (size_t i = 0; i < what.buttons.size(); ++i)
        if (!what.buttons[i].empty()) buttons += L"<action content=\"" + escaped(what.buttons[i]) + L"\" arguments=\"" + std::to_wstring(i) + L"\"/>";
    if (!buttons.empty()) content += L"<actions>" + buttons + L"</actions>";
    if (what.silent) content += L"<audio silent=\"true\"/>";
    content += L"</toast>";
    // Windows takes it away with a click and when the person does.
    const auto gone = [id](bool byPerson) {
        const auto one = desks.extract(id);
        if (!one.empty()) one.mapped().what.closed(byPerson);
    };
    auto toast = make(content, [id, gone](std::wstring arguments) {
        const auto found = desks.find(id);
        if (found == desks.end()) return;
        const auto clicked = found->second.what.clicked;
        clicked(arguments == L"self" || arguments.empty() ? -1 : _wtoi(arguments.c_str()));
        gone(true);
    }, [gone] { gone(true); });
    if (!toast || FAILED(notifier->Show(toast.Get()))) return 0;
    desks[id] = { std::move(toast), std::move(what) };
    return id;
}

void hideDeskNotification(uint64_t id)
{
    const auto one = desks.extract(id);
    if (!one.empty() && notifier) notifier->Hide(one.mapped().toast.Get());
}

namespace {
// The answers a new web process starts with.
WKDictionaryRef permissions(const void*)
{
    const auto result = WKMutableDictionaryCreate();
    for (const auto& [origin, allowed] : applied)
        WKDictionarySetItem(result, wkString(wide(origin)).get(), adopt(WKBooleanCreate(allowed)).get());
    return result;
}

std::map<std::string, bool> saved(const Profile& profile)
{
    const auto list = profile.sitePermissions.find("notifications");
    return list == profile.sitePermissions.end() ? std::map<std::string, bool>() : std::map<std::string, bool>(list->second.begin(), list->second.end());
}
}

void Application::startWebNotifications()
{
    applied = saved(profile);
    for (const auto manager : { WKContextGetNotificationManager(context.get()), WKNotificationManagerGetSharedServiceWorkerNotificationManager() }) {
        WKNotificationProviderV0 provider {};
        provider.base.clientInfo = manager;
        provider.show = show;
        provider.cancel = [](WKNotificationRef notification, const void*) { hide(WKNotificationGetID(notification), true); };
        provider.didDestroyNotification = [](WKNotificationRef, const void*) { };
        provider.addNotificationManager = provider.removeNotificationManager = [](WKNotificationManagerRef, const void*) { };
        provider.notificationPermissions = permissions;
        provider.clearNotifications = [](WKArrayRef ids, const void*) {
            for (size_t i = 0; i < WKArrayGetSize(ids); ++i)
                hide(WKUInt64GetValue(static_cast<WKUInt64Ref>(WKArrayGetItemAtIndex(ids, i))), false);
        };
        WKNotificationManagerSetProvider(manager, &provider.base);
    }
}

// Open pages hear of an answer that was given, changed, taken back or over.
void Application::syncNotificationSites()
{
    if (!context) return;
    const auto now = saved(profile);
    if (now == applied) return;
    const auto before = std::exchange(applied, now);
    for (const auto manager : { WKContextGetNotificationManager(context.get()), WKNotificationManagerGetSharedServiceWorkerNotificationManager() }) {
        for (const auto& [origin, allowed] : now)
            if (const auto old = before.find(origin); old == before.end() || old->second != allowed)
                WKNotificationManagerProviderDidUpdateNotificationPolicy(manager, adopt(WKSecurityOriginCreateFromString(wkString(wide(origin)).get())).get(), allowed);
        for (const auto& [origin, allowed] : before) {
            if (now.contains(origin)) continue;
            WKTypeRef gone = WKSecurityOriginCreateFromString(wkString(wide(origin)).get());
            WKNotificationManagerProviderDidRemoveNotificationPolicies(manager, adopt(WKArrayCreateAdoptingValues(&gone, 1)).get());
        }
    }
}

// A click would find nobody.
void endWebNotifications()
{
    for (const auto& [id, one] : posted)
        if (notifier) notifier->Hide(one.toast.Get());
    posted.clear();
    for (const auto& [id, one] : desks)
        if (notifier) notifier->Hide(one.toast.Get());
    desks.clear();
    notifier.Reset();
}

namespace {
// The engine tells the page "denied" from then on, reloads included. That is
// right for a no that is kept; after a question that was only closed the page
// sees "default" again (#1278).
void refuseNotifications(WKNotificationPermissionRequestRef request, int64_t id, const std::string& origin)
{
    WKNotificationPermissionRequestDeny(request);
    auto* app = Application::shared;
    const auto* tab = app ? app->findTab(id) : nullptr;
    if (!app || !app->context || saved(app->profile).contains(origin) || (tab && tab->siteAnswers.contains("notifications " + origin))) return;
    WKTypeRef gone = WKSecurityOriginCreateFromString(wkString(wide(origin)).get());
    WKNotificationManagerProviderDidRemoveNotificationPolicies(WKContextGetNotificationManager(app->context.get()), adopt(WKArrayCreateAdoptingValues(&gone, 1)).get());
}
}

void Tab::configureSiteQuestions(WKPageUIClientV13& ui)
{
    configureLocation(ui);
    ui.decidePolicyForNotificationPermissionRequest = [](WKPageRef, WKSecurityOriginRef from, WKNotificationPermissionRequestRef request, const void* info) {
        auto& tab = *static_cast<Tab*>(const_cast<void*>(info));
        const auto origin = utf8(string(adopt(WKSecurityOriginCopyToString(from)).get()));
        auto known = tab.apart() ? std::optional(false) : siteAnswer(tab, "notifications", origin);
        if (known && !*known && !tab.apart()) return refuseNotifications(request, tab.id, origin);
        // No site may ask (#730); those that were allowed were allowed.
        if (!known && tab.window.app.profile.blockNotificationRequests) known = false;
        if (known) return *known ? WKNotificationPermissionRequestAllow(request) : WKNotificationPermissionRequestDeny(request);
        WKRetain(request);
        askSite(tab.id, { "notifications", origin, L"Allow " + siteInQuestion(origin) + L" to show you notifications?",
            L"They appear as Windows notifications while Summit runs. You can change your answer in Settings, under Sites.", true, true,
            [held = std::make_shared<Owned<WKNotificationPermissionRequestRef>>(adopt(request)), id = tab.id, origin](bool allowed) {
                if (auto* app = Application::shared) app->syncNotificationSites();
                if (!allowed) return refuseNotifications(held->get(), id, origin);
                WKNotificationPermissionRequestAllow(held->get());
                auto* tab = Application::shared ? Application::shared->findTab(id) : nullptr;
                if (tab && !windowsShows()) tab->window.showToast(L"Notifications are switched off for Summit in Windows Settings.");
            } });
    };
}
}
