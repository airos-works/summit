// Protected video and audio (#1059, docs/encrypted-media.md): the question
// before a site may use Windows' PlayReady, and the notice when a site wants
// a DRM system that Summit for Windows does not have.
#include "Browser.h"
#include "AutoProxyWin.h"
#include "MainThread.h"
#include "PlayReadyOptionsWin.h"
#include "SiteQuestions.h"
#include "SystemProxy.h"
#include <WebKit/WKMediaKeySystemPermissionCallback.h>
#include <WebKit/WKSecurityOriginRef.h>
#include <WebKit/WKString.h>
#include <charconv>
#include <filesystem>
#include <memory>
#include <thread>

namespace summit::win {
namespace {
constexpr const char* permission = "protected-media";

bool isPlayReady(const std::string& keySystem)
{
    // An unavailable system also comes here for the refusal notice. Never
    // turn a probe of the disabled hardware name into a site permission.
    return keySystem == "com.microsoft.playready" || keySystem == "com.microsoft.playready.recommendation"
        || (keySystem == "com.microsoft.playready.recommendation.3000" && SummitPlayReady::hardwareEnabled());
}

// Licences come through the page, and so through the proxy. But Windows sets
// PlayReady up for each new site with connections of its own from the web
// process, which go around the proxy (seen 25 December 2026): none of it then.
bool behindProxy(const Window& window, DWORD discoveryError = 0)
{
    // Match Application::applyProxy, including a private session's own
    // network process even when ordinary windows connect directly.
    if (window.privateMode && window.app.profile.OwnPrivateProxy()) return true;
    bool environment = false;
    for (const auto* name : { L"http_proxy", L"https_proxy", L"all_proxy" })
        if (GetEnvironmentVariableW(name, nullptr, 0) > 1) environment = true;
    return !WindowsMediaMayConnect(window.app.proxyApplied, environment, discoveryError);
}

// Share an in-flight lookup, but never cache a direct route across requests.
// Keep the callbacks, including the WebKit references they own, on the UI thread.
void checkRoute(Tab& tab, std::function<void(Tab*, bool)> reply)
{
    const auto& window = tab.window;
    const auto& proxy = window.app.proxyApplied;
    if (proxy.mode != "pac" || proxy.pacURL != "wpad:" || (window.privateMode && window.app.profile.OwnPrivateProxy())) {
        reply(&tab, behindProxy(window));
        return;
    }
    static std::vector<std::function<void(DWORD)>> waiting;
    waiting.emplace_back([id = tab.id, visit = tab.visit, reply = std::move(reply)](DWORD error) {
        auto* app = Application::shared;
        auto* current = app ? app->findTab(id) : nullptr;
        if (!current || current->visit != visit || current->window.closing || current->window.tor)
            return reply(nullptr, true);
        reply(current, behindProxy(current->window, error));
    });
    if (waiting.size() == 1) {
        std::thread([] {
            const DWORD error = SummitAutoProxy::discover();
            onMain([error] {
                for (auto& complete : std::exchange(waiting, {})) complete(error);
            });
        }).detach();
    }
}

using Permission = std::shared_ptr<Owned<WKMediaKeySystemPermissionCallbackRef>>;

void decideOnRoute(Tab& tab, const std::string& origin, const std::string& keySystem, Permission held, bool proxied)
{
    auto& window = tab.window;
    const bool playReady = isPlayReady(keySystem);
    if (!playReady || proxied || origin.empty()) {
        WKMediaKeySystemPermissionCallbackComplete(held->get(), false);
        // Players try one system after another: one that plays with
        // PlayReady needs no notice about Widevine.
        const bool plays = !proxied && siteAnswer(tab, permission, origin) == true;
        // If the player tried Widevine first, show why its PlayReady
        // fallback failed. Respect a notice the user already dismissed.
        const bool replace = playReady && proxied && tab.drmKeySystem != "-" && !isPlayReady(tab.drmKeySystem);
        if (!plays && (tab.drmKeySystem.empty() || replace) && !keySystem.empty() && keySystem.size() < 200) {
            tab.drmKeySystem = keySystem;
            window.noticeChanged(tab);
        }
        return;
    }
    SiteQuestion question { permission, origin };
    question.instruction = L"Allow " + siteInQuestion(origin) + L" to play protected video and audio?";
    question.content = L"The site then uses PlayReady, which is part of Windows. Windows sets it up for this site over the internet, and the site gets an identifier of its own for this browser. "
                       L"Clearing the site’s data removes it.";
    question.reply = [held, id = tab.id, visit = tab.visit](bool allowed) {
        auto* app = Application::shared;
        auto* tab = allowed && app ? app->findTab(id) : nullptr;
        // The dialog runs a message loop. The route can change while it
        // is up, or while a background tab waits to show it.
        if (!tab || tab->visit != visit || tab->window.closing || tab->window.tor)
            return WKMediaKeySystemPermissionCallbackComplete(held->get(), false);
        checkRoute(*tab, [held](Tab* current, bool proxied) {
            const bool grant = current && !proxied;
            if (grant && !std::exchange(current->drmKeySystem, {}).empty()) current->window.noticeChanged(*current);
            WKMediaKeySystemPermissionCallbackComplete(held->get(), grant);
        });
    };
    askSite(tab.id, std::move(question));
}

void decide(Tab& tab, WKSecurityOriginRef topOrigin, const std::string& keySystem, WKMediaKeySystemPermissionCallbackRef callback)
{
    if (tab.window.tor || tab.window.closing) return WKMediaKeySystemPermissionCallbackComplete(callback, false);
    // Clear Key is part of the engine: it knows nothing of the computer.
    if (keySystem == "org.w3.clearkey") return WKMediaKeySystemPermissionCallbackComplete(callback, true);
    const auto origin = utf8(string(adopt(WKSecurityOriginCopyToString(topOrigin)).get()));
    WKRetain(callback);
    auto held = std::make_shared<Owned<WKMediaKeySystemPermissionCallbackRef>>(adopt(callback));
    if (!isPlayReady(keySystem) || origin.empty())
        return decideOnRoute(tab, origin, keySystem, held, behindProxy(tab.window));
    checkRoute(tab, [held, origin, keySystem](Tab* current, bool proxied) {
        if (!current) return WKMediaKeySystemPermissionCallbackComplete(held->get(), false);
        decideOnRoute(*current, origin, keySystem, held, proxied);
    });
}
}

// A private window's store of PlayReady is a folder PROCESS-UUID that its web
// process removes, if it still can when the window closes (CDMPlayReadyWin.cpp).
// Those of ended processes go here, on a thread: Windows' own protected process
// can hold a file for a while longer.
void removeProtectedStores()
{
    std::thread([] {
        namespace fs = std::filesystem;
        std::error_code error;
        const auto parent = fs::temp_directory_path(error) / L"SummitProtected";
        if (error) return;
        for (const DWORD wait : { 0, 2000, 10000, 60000 }) {
            Sleep(wait);
            bool left = false;
            std::error_code failed;
            for (fs::directory_iterator it(parent, failed), end; !failed && it != end; it.increment(failed)) {
                const auto name = utf8(it->path().filename().native());
                DWORD process = 0;
                if (std::from_chars(name.data(), name.data() + name.size(), process).ec != std::errc {} || !process) continue;
                if (HANDLE handle = OpenProcess(SYNCHRONIZE, FALSE, process)) {
                    const bool runs = WaitForSingleObject(handle, 0) == WAIT_TIMEOUT;
                    CloseHandle(handle);
                    if (runs) {
                        left = true;
                        continue;
                    }
                } else if (GetLastError() != ERROR_INVALID_PARAMETER) continue;
                std::error_code kept;
                fs::remove_all(it->path(), kept);
                left |= bool(kept);
            }
            if (!left) return;
        }
    }).detach();
}

std::wstring protectedMediaNotice(const Window& window, const std::string& site, const std::string& keySystem)
{
    const auto system = keySystem.starts_with("com.widevine") ? std::string("Widevine")
        : keySystem.starts_with("com.apple.fps") ? std::string("FairPlay")
        : keySystem.starts_with("com.microsoft.playready") || keySystem.starts_with("com.youtube.playready") ? std::string("PlayReady")
        : DisplayText(keySystem, 60);
    return wide(site + " wants to play protected video (" + system + " DRM). "
        + (isPlayReady(keySystem) && behindProxy(window) ? "Summit doesn’t play it while you use a proxy, as Windows would connect around the proxy for it."
            : "Summit for Windows only has PlayReady, so it may not play here."));
}

void Tab::configureProtectedMedia(WKPageUIClientV16& ui)
{
    // The only question of this client that does not say whose it is.
    ui.decidePolicyForMediaKeySystemPermissionRequest = [](WKPageRef page, WKSecurityOriginRef topOrigin, WKStringRef keySystem,
        WKMediaKeySystemPermissionCallbackRef callback) {
        if (auto* app = Application::shared)
            for (const auto& window : app->windows)
                for (const auto& tab : window->tabs)
                    if (tab->page == page) return decide(*tab, topOrigin, utf8(string(keySystem)), callback);
        WKMediaKeySystemPermissionCallbackComplete(callback, false);
    };
}
}
