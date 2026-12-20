/* Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause */

#include "ExtensionsWin.h"

bool WKSummitExtensionsInitialize(WKWebsiteDataStoreRef dataStore,
    const char* directory, void (*sink)(const char*, void*), void* context)
{
    if (!dataStore || !toImpl(dataStore)->isPersistent() || !directory || !*directory || !sink)
        return false;
    auto path = String::fromUTF8(directory);
    if (path.isEmpty() || !FileSystem::makeAllDirectories(path.impl()))
        return false;
    NativeBrowserTarget::setEmbedderSink(sink, context);
    initialize(*toImpl(dataStore), path);
    return host().dataStore == toImpl(dataStore);
}

void WKSummitExtensionsDisconnect()
{
    NativeBrowserTarget::setEmbedderSink(nullptr, nullptr);
}

uint64_t WKSummitExtensionsPageIdentifier(WKPageRef page)
{
    return page && &toImpl(page)->websiteDataStore() == host().dataStore
        ? toImpl(page)->identifier().toUInt64() : 0;
}

WKStringRef WKSummitExtensionsCopyResponse(const char* json)
{
    if (!json || !host().controller)
        return nullptr;
    RefPtr value = JSON::Value::parseJSON(String::fromUTF8(json));
    RefPtr request = value ? value->asObject() : nullptr;
    return request ? toCopiedAPI(handle(*request)) : nullptr;
}
