/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#if ENABLE(ENCRYPTED_MEDIA)

#include "CDMInstance.h"
#include "PlayReadyWin.h"
#include <wtf/Forward.h>
#include <wtf/Lock.h>
#include <wtf/ThreadSafeRefCounted.h>
#include <wtf/WorkQueue.h>

namespace WebCore {

class CDMFactory;
struct CDMKeySystemConfiguration;

// Whether any of these could work, decided without loading PlayReady: the
// site has not been allowed it yet.
bool isPlayReadyWin(const String& keySystem);
bool canRequestPlayReadyWin(const String& keySystem, const Vector<CDMKeySystemConfiguration>&);
CDMFactory& playReadyFactoryWin();

// Everything of PlayReady and its player happens here, not on the page's
// thread: some calls start processes and take a second.
WorkQueue& playReadyQueueWin();

// What the player needs of a MediaKeys object, and which it may outlive.
class PlayReadyModuleWin final : public ThreadSafeRefCounted<PlayReadyModuleWin> {
public:
    static Ref<PlayReadyModuleWin> create(const String& identity) { return adoptRef(*new PlayReadyModuleWin(identity)); }
    ~PlayReadyModuleWin();

    // On the queue.
    bool open(const String& store, bool hardware);
    const std::shared_ptr<SummitPlayReady::Module>& module() const { return m_module; }

    // On any thread.
    bool hasUsableKey() const { return m_usableKeys; }

    // On the main thread.
    void setKeysChanged(uint64_t session, unsigned usable);
    using Observer = Function<void()>;
    void addObserver(const void* owner, Observer&& observer) { m_observers.set(owner, makeUnique<Observer>(WTF::move(observer))); }
    void removeObserver(const void* owner) { m_observers.remove(owner); }

private:
    explicit PlayReadyModuleWin(const String& identity)
        : m_identity(identity.isolatedCopy()) { }

    const String m_identity;
    String m_temporaryStore;
    std::shared_ptr<SummitPlayReady::Module> m_module;
    std::atomic<unsigned> m_usableKeys { 0 };
    HashMap<uint64_t, unsigned> m_sessionKeys;
    HashMap<const void*, std::unique_ptr<Observer>> m_observers;
};

class CDMInstancePlayReadyWin final : public CDMInstance {
public:
    CDMInstancePlayReadyWin(const String& keySystem, const String& identity)
        : m_keySystem(keySystem)
        , m_module(PlayReadyModuleWin::create(identity)) { }

    PlayReadyModuleWin& module() const { return m_module.get(); }

private:
    ImplementationType implementationType() const final { return ImplementationType::PlayReady; }
    void initializeWithConfiguration(const CDMKeySystemConfiguration&, AllowDistinctiveIdentifiers, AllowPersistentState, SuccessCallback&&) final;
    void setServerCertificate(Ref<SharedBuffer>&&, SuccessCallback&&) final;
    void setStorageDirectory(const String& directory) final { m_store = directory; }
    const String& keySystem() const final { return m_keySystem; }
    RefPtr<CDMInstanceSession> createSession() final;

    const String m_keySystem;
    String m_store;
    const Ref<PlayReadyModuleWin> m_module;
};

} // namespace WebCore

SPECIALIZE_TYPE_TRAITS_CDM_INSTANCE(WebCore::CDMInstancePlayReadyWin, WebCore::CDMInstance::ImplementationType::PlayReady)

#endif
