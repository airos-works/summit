/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#include <windows.h>
#include <winhttp.h>
#include <optional>
#include <string>

namespace SummitAutoProxy {

// A setting to look for a script is common even on direct networks.
// Discovery can block. Only ERROR_WINHTTP_AUTODETECTION_FAILED means no
// script on this network. Success means a script exists.
inline DWORD discover()
{
    LPWSTR url = nullptr;
    if (!WinHttpDetectAutoProxyConfigUrl(WINHTTP_AUTO_DETECT_TYPE_DHCP | WINHTTP_AUTO_DETECT_TYPE_DNS_A, &url))
        return GetLastError();
    GlobalFree(url);
    return ERROR_SUCCESS;
}

// An empty answer means DIRECT. Failure to fetch or evaluate a configured
// script must never be treated as permission for a direct request (#879).
inline std::optional<std::string> resolve(const wchar_t* script, const wchar_t* address)
{
    const bool detect = !wcscmp(script, L"wpad:");
    if (!*script || !*address)
        return std::nullopt;
    // WinHTTP caches the downloaded script and WPAD discovery per session.
    // Never send the user's Windows credentials to a script server.
    struct Session {
        HINTERNET handle = WinHttpOpen(L"Summit", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0);
        Session() { if (handle) WinHttpSetTimeouts(handle, 5000, 5000, 5000, 10000); }
        ~Session() { if (handle) WinHttpCloseHandle(handle); }
    };
    static Session session;
    if (!session.handle)
        return std::nullopt;
    WINHTTP_AUTOPROXY_OPTIONS options { };
    if (detect) {
        options.dwFlags = WINHTTP_AUTOPROXY_AUTO_DETECT;
        options.dwAutoDetectFlags = WINHTTP_AUTO_DETECT_TYPE_DHCP | WINHTTP_AUTO_DETECT_TYPE_DNS_A;
    } else {
        options.dwFlags = WINHTTP_AUTOPROXY_CONFIG_URL;
        options.lpszAutoConfigUrl = script;
    }
    WINHTTP_PROXY_INFO result { };
    if (!WinHttpGetProxyForUrl(session.handle, address, &options, &result)) {
        if (detect && GetLastError() == ERROR_WINHTTP_AUTODETECTION_FAILED)
            return std::string();
        return std::nullopt;
    }
    std::wstring server = result.lpszProxy ? result.lpszProxy : L"";
    GlobalFree(result.lpszProxy);
    GlobalFree(result.lpszProxyBypass);
    if (result.dwAccessType == WINHTTP_ACCESS_TYPE_NO_PROXY)
        return std::string();
    if (result.dwAccessType != WINHTTP_ACCESS_TYPE_NAMED_PROXY)
        return std::nullopt;
    // WinHTTP supplies a semicolon-separated list of proxy authorities.
    // Use only the first. A failed proxy must not fall back to DIRECT.
    if (auto end = server.find(L';'); end != std::wstring::npos)
        server.resize(end);
    if (server.empty() || server.find_first_not_of(L"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.-_[]:") != std::wstring::npos)
        return std::nullopt;
    return "http://" + std::string(server.begin(), server.end());
}

}
