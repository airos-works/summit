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

// Containers (Firefox's contextualIdentities, #1032).
// A persistent store that keeps everything in directory, a full path, and that
// extensions name "firefox-container-<container>". Null when that container
// has a store. Release it with WKRelease.
SUMMIT_EXTENSION_API WKWebsiteDataStoreRef WKSummitCreateContainerStore(const char* directory, uint32_t container);
// The profile's containers: their list is containers.json in directory, where
// each has the folder <container>. The factory answers with a container's
// store, always the same one, which the embedder keeps. Changes reach the sink
// as "wxct" with "event" (created, updated, removed) and "container". Call once,
// after WKSummitExtensionsInitialize. False when there is no list.
SUMMIT_EXTENSION_API bool WKSummitExtensionsSetContainers(const char* directory,
    WKWebsiteDataStoreRef (*factory)(uint32_t container, void*), void* context);
// Pages made with the store get the extensions. Only for the store that the
// factory answers with for a container in the list: any other one, such as a
// private or a Tor window's, is refused (false). A removed container's store
// is let go of by itself.
SUMMIT_EXTENSION_API bool WKSummitExtensionsAttachContainer(WKWebsiteDataStoreRef, bool attach);
}

#undef SUMMIT_EXTENSION_API
