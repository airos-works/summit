/* Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#include <cstdint>
#if defined(BUILDING_WEBKIT)
#include "WKBase.h"
#define SUMMIT_EXTENSION_API __declspec(dllexport)
#else
#include <WebKit/WKBase.h>
#define SUMMIT_EXTENSION_API __declspec(dllimport)
#endif

// Private UI-thread interface between Summit.exe and WebKit2.dll. The
// embedder owns the event sink until Disconnect. Event JSON is borrowed
// for that call. Release the returned WKString with WKRelease.
extern "C" {
SUMMIT_EXTENSION_API bool WKSummitExtensionsInitialize(WKWebsiteDataStoreRef, const char* directory,
    void (*sink)(const char*, void*), void* context);
SUMMIT_EXTENSION_API void WKSummitExtensionsDisconnect();
SUMMIT_EXTENSION_API uint64_t WKSummitExtensionsPageIdentifier(WKPageRef);
SUMMIT_EXTENSION_API WKStringRef WKSummitExtensionsCopyResponse(const char* json);
}

#undef SUMMIT_EXTENSION_API
