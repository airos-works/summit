// Run with the URL printed by tests/windows/proxy-script.py.
#include "windows/SystemProxy.h"
#include <windows.h>
#include <winhttp.h>
#include <cstdio>

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    summit::network::ProxySettings proxy;
    if (!WindowsMediaMayConnect(proxy, false) || WindowsMediaMayConnect(proxy, true)) return 1;
    proxy.mode = "none";
    if (!WindowsMediaMayConnect(proxy, true)) return 1;
    proxy.mode = "manual";
    if (WindowsMediaMayConnect(proxy, false, ERROR_WINHTTP_AUTODETECTION_FAILED)) return 1;
    proxy.mode = "pac";
    proxy.pacURL = "wpad:";
    if (WindowsMediaMayConnect(proxy, false) || WindowsMediaMayConnect(proxy, false, ERROR_WINHTTP_INTERNAL_ERROR)
        || WindowsMediaMayConnect(proxy, true, ERROR_WINHTTP_AUTODETECTION_FAILED)
        || !WindowsMediaMayConnect(proxy, false, ERROR_WINHTTP_AUTODETECTION_FAILED)) return 1;
    proxy.pacURL = argv[1];
    if (WindowsMediaMayConnect(proxy, false, ERROR_WINHTTP_AUTODETECTION_FAILED)) return 1;
    auto through = WindowsRequestRoute(proxy, "https://through.example/page");
    auto direct = WindowsRequestRoute(proxy, "http://direct.example/");
    auto helper = WindowsSyncRoute(proxy, {}, { "through.example", "direct.example" });
    auto conflict = WindowsSyncRoute(proxy, {}, { "through.example", "second.example" });
    auto without = WindowsSyncRoute(proxy, {}, { "direct.example" });
    proxy.pacURL += ".missing";
    auto missing = WindowsRequestRoute(proxy, "https://through.example/");
    auto refused = WindowsSyncRoute(proxy, {}, { "direct.example" });
    if (!through || through->proxy != "http://127.0.0.1:3128" || !direct || !direct->proxy.empty() || missing) return 1;
    if (!helper.refuse.empty() || helper.proxy != through->proxy || helper.direct != std::vector<std::string> { "direct.example" }) return 1;
    // Exceptions without a proxy are an error for the helper.
    if (!without.refuse.empty() || !without.proxy.empty() || !without.direct.empty()) return 1;
    if (conflict.refuse.empty() || refused.refuse.empty()) return 1;
    std::puts("PASS proxy, direct, missing script, sync routes and conflicting proxies");
}
