// Protected video and audio (#1059, docs/encrypted-media.md): the question
// before a site may use Windows' PlayReady, and the notice when a site wants
// a DRM system that Summit for Windows does not have.
#include "Browser.h"
#include "SiteQuestions.h"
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
    return keySystem == "com.microsoft.playready" || keySystem == "com.microsoft.playready.recommendation";
}

// Licences come through the page, and so through the proxy. But Windows sets
// PlayReady up for each new site with connections of its own from the web
// process, which go around the proxy (seen 25 December 2026): none of it then.
bool behindProxy(const Window& window)
{
    // Match Application::applyProxy, including a private session's own
    // network process even when ordinary windows connect directly.
    if (window.privateMode && window.app.profile.OwnPrivateProxy()) return true;
    const auto& mode = window.app.proxyApplied.mode;
    if (mode != "system") return mode != "none";
    // Windows has none: the engine follows the environment (Application::takeProxy).
    for (const auto* name : { L"http_proxy", L"https_proxy", L"all_proxy" })
        if (GetEnvironmentVariableW(name, nullptr, 0) > 1) return true;
    return false;
}

void decide(Tab& tab, WKSecurityOriginRef topOrigin, const std::string& keySystem, WKMediaKeySystemPermissionCallbackRef callback)
{
    auto& window = tab.window;
    if (window.tor || window.closing) {
        WKMediaKeySystemPermissionCallbackComplete(callback, false);
        return;
    }
    // Clear Key is part of the engine: it knows nothing of the computer.
    if (keySystem == "org.w3.clearkey") {
        WKMediaKeySystemPermissionCallbackComplete(callback, true);
        return;
    }
    const auto origin = utf8(string(adopt(WKSecurityOriginCopyToString(topOrigin)).get()));
    const bool playReady = isPlayReady(keySystem), proxied = behindProxy(window);
    if (!playReady || proxied || origin.empty()) {
        WKMediaKeySystemPermissionCallbackComplete(callback, false);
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
    WKRetain(callback);
    auto held = std::make_shared<Owned<WKMediaKeySystemPermissionCallbackRef>>(adopt(callback));
    SiteQuestion question { permission, origin };
    question.instruction = L"Allow " + siteInQuestion(origin) + L" to play protected video and audio?";
    question.content = L"The site then uses PlayReady, which is part of Windows. Windows sets it up for this site over the internet, and the site gets an identifier of its own for this browser. "
                       L"Clearing the site’s data removes it.";
    question.reply = [held, id = tab.id](bool allowed) {
        auto* app = Application::shared;
        auto* tab = allowed && app ? app->findTab(id) : nullptr;
        // The dialog runs a message loop. The route can change while it
        // is up, or while a background tab waits to show it.
        const bool grant = tab && !tab->window.closing && !tab->window.tor && !behindProxy(tab->window);
        if (grant && !std::exchange(tab->drmKeySystem, {}).empty()) tab->window.noticeChanged(*tab);
        WKMediaKeySystemPermissionCallbackComplete(held->get(), grant);
    };
    askSite(tab.id, std::move(question));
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
