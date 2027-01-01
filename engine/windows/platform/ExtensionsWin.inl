/* Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause */

#include "ExtensionsWin.h"
#include "WebsiteDataStoreConfiguration.h"

static bool isContainerStoreWin(const WebsiteDataStore& store)
{
    return host().containerDataStores.containsIf([&](auto& each) { return each.get() == &store; });
}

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
    if (!page)
        return 0;
    auto& store = toImpl(page)->websiteDataStore();
    return &store == host().dataStore || isContainerStoreWin(store) ? toImpl(page)->identifier().toUInt64() : 0;
}

WKStringRef WKSummitExtensionsCopyResponse(const char* json)
{
    if (!json || !host().controller)
        return nullptr;
    RefPtr value = JSON::Value::parseJSON(String::fromUTF8(json));
    RefPtr request = value ? value->asObject() : nullptr;
    return request ? toCopiedAPI(handle(*request)) : nullptr;
}

WKWebsiteDataStoreRef WKSummitCreateContainerStore(const char* directory, uint32_t container)
{
    auto path = directory ? String::fromUTF8(directory) : String();
    if (path.isEmpty() || !container)
        return nullptr;
    auto session = webExtensionContainerSessionID(container);
    if (WebsiteDataStore::existingDataStoreForSessionID(session))
        return nullptr;
    Ref configuration = WebsiteDataStoreConfiguration::createWithBaseDirectories(path, path);
    configuration->setCookieStorageFile(FileSystem::pathByAppendingComponent(path, "Cookies.sqlite"_s));
    // As in WKSummitWebsiteDataStoreConfigurationCreate: the curl network process has no use for these two.
    configuration->setAlternativeServicesDirectory({ });
    configuration->setHSTSStorageDirectory({ });
    return toAPILeakingRef(WebsiteDataStore::create(WTF::move(configuration), session));
}

bool WKSummitExtensionsSetContainers(const char* directory, WKWebsiteDataStoreRef (*factory)(uint32_t, void*), void* context)
{
    auto& h = host();
    if (!h.controller || !directory || !*directory || !factory || h.controller->nativeContainersHaiku())
        return false;
    auto containers = ContextualIdentitiesHaiku::createInDirectory(String::fromUTF8(directory), [factory, context](const String&, uint32_t identifier) -> RefPtr<WebsiteDataStore> {
        RefPtr store = toImpl(factory(identifier, context));
        // Extensions reach the cookies of what is answered here.
        if (!store || !store->isPersistent() || store->sessionID() != webExtensionContainerSessionID(identifier))
            return nullptr;
        return store;
    });
    if (!containers)
        return false;
    containers->addObserver([](ContextualIdentitiesHaiku::Change change, const ContextualIdentitiesHaiku::Identity& identity) {
        if (change == ContextualIdentitiesHaiku::Change::Removed) {
            host().containerDataStores.removeAllMatching([&](auto& each) {
                return each->sessionID() == webExtensionContainerSessionID(identity.identifier);
            });
        }
        NativeBrowserCommand message(summitContainersChangedWPE);
        const char* event = change == ContextualIdentitiesHaiku::Change::Created ? "created" : change == ContextualIdentitiesHaiku::Change::Updated ? "updated" : "removed";
        if (message.AddString("event", event) == B_OK && message.AddUInt32("container", identity.identifier) == B_OK)
            NativeBrowserTarget { browserTarget }.SendMessage(&message);
    });
    h.controller->setNativeContainersHaiku(WTF::move(containers));
    return true;
}

bool WKSummitExtensionsAttachContainer(WKWebsiteDataStoreRef dataStore, bool attach)
{
    auto& h = host();
    RefPtr store = toImpl(dataStore);
    if (!store)
        return false;
    if (!attach)
        return h.containerDataStores.removeAllMatching([&](auto& each) { return each == store; });
    // Not left to the embedder: extensions run in the pages of this store.
    auto container = store->isPersistent() ? webExtensionContainerIdentifier(store->sessionID()) : std::nullopt;
    if (!container || !h.controller || !h.controller->nativeContainersHaiku()
        || h.controller->nativeContainersHaiku()->dataStore(*container) != store)
        return false;
    if (!isContainerStoreWin(*store))
        h.containerDataStores.append(WTF::move(store));
    return true;
}
