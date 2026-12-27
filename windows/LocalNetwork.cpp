// A page of a public site that wants to connect to a device on the local
// network or to a program on this computer asks first (#909). The engine
// holds the request until the answer is known (engine/windows/local-network.patch).
#include "SiteQuestions.h"
#include <WebKit/WKPage.h>
#include <WebKit/WKPreferencesRef.h>
#include <WebKit/WKPreferencesRefPrivate.h>
#include <WebKit/WKQueryPermissionResultCallback.h>
#include <WebKit/WKSecurityOriginRef.h>
#include <memory>

namespace summit::win {
namespace {
using Callback = void (*)(WKPageRef, bool thisComputer, WKSecurityOriginRef requesting, WKSecurityOriginRef top, WKQueryPermissionResultCallbackRef);
using SetCallback = void (*)(Callback);

std::wstring content(bool thisComputer, bool own, const std::string& origin)
{
    if (thisComputer)
        return L"Allow it for a site that works with an application on this computer. "
               L"Pages also use such connections to find out which programs you run.";
    // A local page needs one of its own files, and the copy an earlier
    // version kept does not say where it came from (#864).
    if (own && origin.starts_with("http:"))
        return L"Summit could not verify the local network address of a cached file this page needs. "
               L"Choose Allow to fetch a fresh copy from this site over unencrypted HTTP.";
    return L"Allow it for a site that works with your router, printer, media server or other devices at home. "
           L"Pages also use such connections to find out what is on your network.";
}

void asked(WKPageRef page, bool thisComputer, WKSecurityOriginRef requesting, WKSecurityOriginRef top, WKQueryPermissionResultCallbackRef reply)
{
    WKRetain(reply);
    // The question's answer is copied about, the engine's is given once.
    auto answer = [held = std::make_shared<Owned<WKQueryPermissionResultCallbackRef>>(adopt(reply))](bool allowed) {
        if (allowed) WKQueryPermissionResultCallbackCompleteWithGranted(held->get());
        else WKQueryPermissionResultCallbackCompleteWithDenied(held->get());
    };
    const auto origin = utf8(string(adopt(WKSecurityOriginCopyToString(top)).get()));
    int64_t asking = 0;
    if (auto* app = Application::shared)
        for (const auto& window : app->windows)
            for (const auto& tab : window->tabs)
                if (tab->page == page) asking = tab->id;
    if (!asking || origin.empty()) return answer(false);
    const bool own = utf8(string(adopt(WKSecurityOriginCopyToString(requesting)).get())) == origin;
    askSite(asking, { thisComputer ? "loopback-network" : "local-network", origin,
        L"Allow " + siteInQuestion(origin) + (thisComputer ? L" to connect to programs on this computer?" : L" to connect to devices on your local network?"),
        content(thisComputer, own, origin), true, false, answer });
}
}

void Application::startLocalNetwork()
{
    HMODULE engine = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&WKPageGetTypeID), &engine);
    const auto set = engine ? reinterpret_cast<SetCallback>(GetProcAddress(engine, "WKSummitSetLocalNetworkCallback")) : nullptr;
    if (!set) return;
    set(asked);
    WKPreferencesSetBoolValueForKeyForTesting(preferences.get(), true, wkString(L"LocalNetworkAccessEnabled").get());
}
}
