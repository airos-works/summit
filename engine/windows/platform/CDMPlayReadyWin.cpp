/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
// Encrypted Media Extensions with Windows' own PlayReady (#1059,
// docs/encrypted-media.md). Summit ships no part of it, no key and no
// certificate, and sees neither a content key nor a clear picture.
#include "config.h"
#include "CDMPlayReadyWin.h"

#if ENABLE(ENCRYPTED_MEDIA)

#include "CDMFactory.h"
#include "CDMInstanceSession.h"
#include "CDMKeySystemConfiguration.h"
#include "CDMPrivate.h"
#include "CDMRestrictions.h"
#include "MIMEType.h"
#include "PlayReadyOptionsWin.h"
#include "ProtectedSamplesWin.h"
#include "SharedBuffer.h"
#include "SummitDecoder.h"
#include <wtf/FileSystem.h>
#include <wtf/MainThread.h>
#include <wtf/NeverDestroyed.h>
#include <wtf/TZoneMallocInlines.h>
#include <wtf/UUID.h>
#include <wtf/text/MakeString.h>
#include <wtf/text/StringToIntegerConversion.h>
#include <pal/crypto/CryptoDigest.h>
#include <windows.h>

namespace WebCore {

using SummitPlayReady::KeyID;
using SummitPlayReady::Module;
using SummitPlayReady::hardwareEnabled;

static constexpr size_t maximumMessageSize = 1024 * 1024;

WorkQueue& playReadyQueueWin()
{
    static NeverDestroyed<Ref<WorkQueue>> queue = [] {
        Ref queue = WorkQueue::create("Summit protected media"_s);
        // Media Foundation's protected objects live in the multithreaded
        // apartment. It stays for as long as this thread does.
        queue->dispatch([] { CoInitializeEx(nullptr, COINIT_MULTITHREADED); });
        return queue;
    }();
    return queue.get();
}

static std::vector<uint8_t> bytesOf(const SharedBuffer& buffer)
{
    auto data = buffer.makeContiguous();
    auto bytes = data->span();
    return { bytes.begin(), bytes.end() };
}

// #pragma mark - Module

PlayReadyModuleWin::~PlayReadyModuleWin()
{
    if (!m_module && m_temporaryStore.isNull())
        return;
    playReadyQueueWin().dispatch([module = WTF::move(m_module), store = WTF::move(m_temporaryStore).isolatedCopy()]() mutable {
        module = nullptr;
        if (!store.isNull())
            FileSystem::deleteNonEmptyDirectory(store.impl());
    });
}

// A private window's folder, gone with its MediaKeys object. A process that
// ended without cleaning up left its own: the next one removes it.
static String makeTemporaryStore()
{
    std::array<wchar_t, MAX_PATH + 1> path { };
    auto length = GetTempPathW(path.size(), path.data());
    if (!length || length >= path.size())
        return { };
    String parent = FileSystem::pathByAppendingComponent(String(path.data(), length), "SummitProtected"_s);
    for (auto& entry : FileSystem::listDirectory(parent.impl())) {
        String name { entry.get() };
        auto process = parseIntegerAllowingTrailingJunk<DWORD>(name);
        if (!process || *process == GetCurrentProcessId())
            continue;
        if (HANDLE handle = OpenProcess(SYNCHRONIZE, FALSE, *process)) {
            bool runs = WaitForSingleObject(handle, 0) == WAIT_TIMEOUT;
            CloseHandle(handle);
            if (runs)
                continue;
        } else if (GetLastError() != ERROR_INVALID_PARAMETER)
            continue;
        FileSystem::deleteNonEmptyDirectory(String(FileSystem::pathByAppendingComponent(parent, name)).impl());
    }
    return FileSystem::pathByAppendingComponent(parent, makeString(GetCurrentProcessId(), '-', WTF::UUID::createVersion4()));
}

bool PlayReadyModuleWin::open(const String& store, bool hardware)
{
    if (m_module)
        return true;
    // Windows keeps what it knows of a site under this name: a digest of
    // WebKit's random salt for the site, which goes with the site's data and
    // is another one in a private window. Never without it.
    if (m_identity.isEmpty())
        return false;
    auto digest = PAL::Crypto::CryptoDigest::create(PAL::Crypto::CryptoDigest::Algorithm::SHA_256);
    digest->addBytes(byteCast<uint8_t>("Summit PlayReady 1"_span8));
    auto identity = makeUTF8CString(m_identity);
    digest->addBytes(byteCast<uint8_t>(identity.span()));
    std::wstring origin;
    for (auto byte : digest->computeHash().span().first(16)) {
        origin += L"0123456789ABCDEF"[byte >> 4];
        origin += L"0123456789ABCDEF"[byte & 15];
    }
    auto directory = store;
    if (directory.isEmpty()) {
        m_temporaryStore = makeTemporaryStore();
        directory = m_temporaryStore;
    } else // One of the site's own, for each page it is part of.
        directory = FileSystem::pathByAppendingComponent(directory, String(origin.data(), origin.size()));
    if (directory.isEmpty() || !FileSystem::makeAllDirectories(directory.impl()))
        return false;
    m_module = Module::create(origin, directory.wideCharacters().span().data(), hardware);
    return !!m_module;
}

void PlayReadyModuleWin::setKeysChanged(uint64_t session, unsigned usable)
{
    ASSERT(isMainThread());
    if (usable)
        m_sessionKeys.set(session, usable);
    else
        m_sessionKeys.remove(session);
    unsigned total = 0;
    for (auto count : m_sessionKeys.values())
        total += count;
    m_usableKeys = total;
    Ref protectedThis { *this };
    for (auto* owner : copyToVector(m_observers.keys())) {
        if (auto* observer = m_observers.get(owner))
            (*observer)();
    }
}

// #pragma mark - Session

static CDMKeyStatus status(SummitPlayReady::KeyStatus status)
{
    using SummitPlayReady::KeyStatus;
    switch (status) {
    case KeyStatus::Usable: return CDMKeyStatus::Usable;
    case KeyStatus::Expired: return CDMKeyStatus::Expired;
    case KeyStatus::OutputDownscaled: return CDMKeyStatus::OutputDownscaled;
    case KeyStatus::OutputRestricted: return CDMKeyStatus::OutputRestricted;
    case KeyStatus::Pending: return CDMKeyStatus::StatusPending;
    case KeyStatus::Released: return CDMKeyStatus::Released;
    case KeyStatus::InternalError: break;
    }
    return CDMKeyStatus::InternalError;
}

static CDMMessageType messageType(SummitPlayReady::MessageType type)
{
    using SummitPlayReady::MessageType;
    switch (type) {
    case MessageType::LicenseRequest: return CDMMessageType::LicenseRequest;
    case MessageType::LicenseRenewal: return CDMMessageType::LicenseRenewal;
    case MessageType::LicenseRelease: return CDMMessageType::LicenseRelease;
    case MessageType::IndividualizationRequest: return CDMMessageType::IndividualizationRequest;
    }
    return CDMMessageType::LicenseRequest;
}

using Keys = std::vector<std::pair<KeyID, SummitPlayReady::KeyStatus>>;

static CDMInstanceSession::KeyStatusVector statuses(const Keys& keys)
{
    CDMInstanceSession::KeyStatusVector result;
    for (auto& [id, value] : keys)
        result.append({ SharedBuffer::create(std::span<const uint8_t> { id }), status(value) });
    return result;
}

// The queue's side of a session holds only this, and the main thread asks it
// for the session, which may be gone.
class PlayReadySessionWin final : public CDMInstanceSession, public CanMakeWeakPtr<PlayReadySessionWin> {
public:
    explicit PlayReadySessionWin(PlayReadyModuleWin& module)
        : m_module(module) { }
    ~PlayReadySessionWin() final { close({ }); }

private:
    void setClient(WeakPtr<CDMInstanceSessionClient>&& client) final { m_client = WTF::move(client); }
    void clearClient() final { m_client = nullptr; }
    void requestLicense(LicenseType, KeyGroupingStrategy, const String&, Ref<SharedBuffer>&&, LicenseCallback&&) final;
    void updateLicense(const String&, LicenseType, Ref<SharedBuffer>&&, LicenseUpdateCallback&&) final;
    void loadSession(LicenseType, const String&, const String&, LoadSessionCallback&& callback) final
    {
        callback(std::nullopt, std::nullopt, std::nullopt, Failed, SessionLoadFailure::NoSessionData);
    }
    void closeSession(const String&, CloseSessionCallback&& callback) final { close(WTF::move(callback)); }
    void removeSessionData(const String&, LicenseType, RemoveSessionDataCallback&& callback) final { callback({ }, nullptr, Failed); }
    void storeRecordOfKeyUsage(const String&) final { }

    void close(CloseSessionCallback&&);
    void messageReceived(SummitPlayReady::MessageType, Vector<uint8_t>&&, String&& publicID);
    void requestFailed();
    void keysReceived(const Keys&);

    const Ref<PlayReadyModuleWin> m_module;
    WeakPtr<CDMInstanceSessionClient> m_client;
    LicenseCallback m_licenseCallback;
    String m_publicID;
    uint64_t m_session { 0 };
    bool m_requested { false };
    bool m_closed { false };
};

void PlayReadySessionWin::requestLicense(LicenseType type, KeyGroupingStrategy, const String& initType, Ref<SharedBuffer>&& init, LicenseCallback&& callback)
{
    auto data = init->makeContiguous();
    auto box = SummitProtected::playReadyHeader(data->span());
    if (m_requested || type != LicenseType::Temporary || initType != "cenc"_s || box.empty()) {
        callback(SharedBuffer::create(), emptyString(), false, Failed);
        return;
    }
    m_requested = true;
    m_licenseCallback = WTF::move(callback);
    // The first message answers the page's generateRequest(), as Windows
    // makes it on a thread of its own after this returns.
    playReadyQueueWin().dispatch([weakThis = WeakPtr { *this }, module = m_module, box = std::vector<uint8_t>(box.begin(), box.end())] {
        auto number = std::make_shared<std::atomic<uint64_t>>(0);
        auto& system = module->module();
        uint64_t session = system ? system->createSession({
            [weakThis, module, number](SummitPlayReady::MessageType type, std::vector<uint8_t>&& message) {
                if (message.empty() || message.size() > maximumMessageSize)
                    return;
                playReadyQueueWin().dispatch([weakThis, module, number, type, message = Vector<uint8_t>(std::span { message })]() mutable {
                    auto id = module->module()->sessionID(*number);
                    callOnMainThread([weakThis, type, message = WTF::move(message), id = String(id.data(), id.size())]() mutable {
                        if (RefPtr protectedThis = weakThis.get())
                            protectedThis->messageReceived(type, WTF::move(message), WTF::move(id));
                    });
                });
            },
            [weakThis, module, number] {
                playReadyQueueWin().dispatch([weakThis, module, number] {
                    callOnMainThread([weakThis, keys = module->module()->keys(*number)] {
                        if (RefPtr protectedThis = weakThis.get())
                            protectedThis->keysReceived(keys);
                    });
                });
            } }) : 0;
        *number = session;
        callOnMainThread([weakThis, module, session] {
            if (RefPtr protectedThis = weakThis.get(); protectedThis && !protectedThis->m_closed) {
                protectedThis->m_session = session;
                return;
            }
            // Closed meanwhile.
            if (session)
                playReadyQueueWin().dispatch([module, session] { module->module()->close(session); });
        });
        if (session && system->generateRequest(session, box))
            return;
        callOnMainThread([weakThis] {
            if (RefPtr protectedThis = weakThis.get())
                protectedThis->requestFailed();
        });
    });
}

void PlayReadySessionWin::requestFailed()
{
    if (auto callback = std::exchange(m_licenseCallback, nullptr))
        callback(SharedBuffer::create(), emptyString(), false, Failed);
}

void PlayReadySessionWin::messageReceived(SummitPlayReady::MessageType type, Vector<uint8_t>&& message, String&& publicID)
{
    auto buffer = SharedBuffer::create(WTF::move(message));
    if (auto callback = std::exchange(m_licenseCallback, nullptr)) {
        m_publicID = publicID.isEmpty() ? WTF::UUID::createVersion4().toString() : WTF::move(publicID);
        callback(WTF::move(buffer), m_publicID, type == SummitPlayReady::MessageType::IndividualizationRequest, Succeeded);
        return;
    }
    if (RefPtr client = m_client.get(); client && !m_closed)
        client->sendMessage(messageType(type), WTF::move(buffer));
}

void PlayReadySessionWin::keysReceived(const Keys& keys)
{
    if (m_closed || !m_session)
        return;
    m_module->setKeysChanged(m_session, std::ranges::count_if(keys, [](auto& key) {
        return key.second == SummitPlayReady::KeyStatus::Usable || key.second == SummitPlayReady::KeyStatus::OutputDownscaled;
    }));
    if (RefPtr client = m_client.get())
        client->updateKeyStatuses(statuses(keys));
}

void PlayReadySessionWin::updateLicense(const String& id, LicenseType type, Ref<SharedBuffer>&& response, LicenseUpdateCallback&& callback)
{
    if (m_closed || !m_session || id != m_publicID || type != LicenseType::Temporary) {
        callback(false, std::nullopt, std::nullopt, std::nullopt, Failed);
        return;
    }
    playReadyQueueWin().dispatch([protectedThis = Ref { *this }, module = m_module, session = m_session, licence = bytesOf(response), callback = WTF::move(callback)]() mutable {
        auto& system = module->module();
        bool accepted = system->update(session, licence);
        auto keys = system->keys(session);
        double expiration = system->expiration(session);
        callOnMainThread([protectedThis = WTF::move(protectedThis), accepted, keys = WTF::move(keys), expiration, callback = WTF::move(callback)]() mutable {
            if (!accepted) {
                callback(false, std::nullopt, std::nullopt, std::nullopt, Failed);
                return;
            }
            // Windows also says when a key's status changes later.
            protectedThis->keysReceived(keys);
            callback(false, statuses(keys), expiration, std::nullopt, Succeeded);
        });
    });
}

void PlayReadySessionWin::close(CloseSessionCallback&& callback)
{
    requestFailed();
    auto session = std::exchange(m_session, 0);
    if (std::exchange(m_closed, true) || !session) {
        if (callback)
            callback();
        return;
    }
    m_module->setKeysChanged(session, 0);
    playReadyQueueWin().dispatch([module = m_module, session, callback = WTF::move(callback)]() mutable {
        module->module()->close(session);
        if (callback)
            callOnMainThread(WTF::move(callback));
    });
}

// #pragma mark - Instance

static constexpr auto hardwareKeySystem = "com.microsoft.playready.recommendation.3000"_s;

static bool requestsHardware(const String& keySystem, const CDMKeySystemConfiguration& configuration)
{
    return keySystem == hardwareKeySystem || std::ranges::any_of(configuration.videoCapabilities,
        [](auto& capability) { return capability.robustness == "3000"_s; });
}

void CDMInstancePlayReadyWin::initializeWithConfiguration(const CDMKeySystemConfiguration& configuration, AllowDistinctiveIdentifiers identifiers, AllowPersistentState, SuccessCallback&& callback)
{
    // The site was allowed it: only now is PlayReady loaded.
    bool hardware = requestsHardware(m_keySystem, configuration);
    if (identifiers == AllowDistinctiveIdentifiers::No || (hardware && !hardwareEnabled())) {
        callback(SuccessValue::Failed);
        return;
    }
    playReadyQueueWin().dispatch([module = m_module, hardware, store = m_store.isolatedCopy(), callback = WTF::move(callback)]() mutable {
        bool opened = module->open(store, hardware);
        callOnMainThread([opened, callback = WTF::move(callback)]() mutable {
            callback(opened ? SuccessValue::Succeeded : SuccessValue::Failed);
        });
    });
}

void CDMInstancePlayReadyWin::setServerCertificate(Ref<SharedBuffer>&& certificate, SuccessCallback&& callback)
{
    if (!certificate->size() || certificate->size() > maximumMessageSize) {
        callback(SuccessValue::Failed);
        return;
    }
    playReadyQueueWin().dispatch([module = m_module, data = bytesOf(certificate), callback = WTF::move(callback)]() mutable {
        bool accepted = module->module() && module->module()->setServerCertificate(data);
        callOnMainThread([accepted, callback = WTF::move(callback)]() mutable {
            callback(accepted ? SuccessValue::Succeeded : SuccessValue::Failed);
        });
    });
}

RefPtr<CDMInstanceSession> CDMInstancePlayReadyWin::createSession()
{
    return adoptRef(new PlayReadySessionWin(m_module));
}

// #pragma mark - What a page may ask for

bool isPlayReadyWin(const String& name)
{
    return name == "com.microsoft.playready"_s || name == "com.microsoft.playready.recommendation"_s
        || (name == hardwareKeySystem && hardwareEnabled());
}

// Some editions of Windows come without it. Only looks whether it is there.
static bool isInstalled()
{
    static const bool installed = [] {
        std::array<wchar_t, MAX_PATH> path { };
        auto length = GetSystemDirectoryW(path.data(), path.size());
        if (!length || length >= path.size())
            return false;
        auto file = makeString(String(path.data(), length), "\\Windows.Media.Protection.PlayReady.dll"_s);
        return FileSystem::fileExists(file.impl());
    }();
    return installed;
}

static bool supportsCodec(const String& codec, bool audio)
{
    if (audio)
        return codec == "mp4a.40.2"_s || codec == "mp4a.40.5"_s || codec == "mp4a.40.29"_s;
    if (codec.startsWith("avc1."_s) || codec.startsWith("avc3."_s))
        return true;
    // Without a graphics chip that decodes it, Windows needs a paid package.
    if (codec.startsWith("hvc1.1."_s) || codec.startsWith("hev1.1."_s)) {
        static const bool decodes = SummitMedia::VideoDevice::adapterDecodes(AV_CODEC_ID_HEVC, false, 1920, 1080);
        return decodes;
    }
    return false;
}

class CDMPrivatePlayReadyWin final : public CDMPrivate {
    WTF_MAKE_TZONE_ALLOCATED(CDMPrivatePlayReadyWin);
    WTF_OVERRIDE_DELETE_FOR_CHECKED_PTR(CDMPrivatePlayReadyWin);
public:
    CDMPrivatePlayReadyWin(const String& keySystem, const String& identity)
        : m_keySystem(keySystem)
        , m_identity(identity) { }

    bool canRequest(const CDMKeySystemConfiguration& candidate)
    {
        CDMRestrictions restrictions;
        return getSupportedConfiguration(candidate, restrictions, LocalStorageAccess::Allowed).has_value();
    }

    Vector<String> supportedInitDataTypes() const final { return { "cenc"_s }; }
    Vector<String> supportedRobustnesses() const final
    {
        if (m_keySystem != "com.microsoft.playready"_s && hardwareEnabled())
            return { emptyString(), "150"_s, "2000"_s, "3000"_s };
        return { emptyString(), "150"_s, "2000"_s };
    }
    bool supportsConfiguration(const CDMKeySystemConfiguration& configuration) const final
    {
        if (configuration.audioCapabilities.isEmpty() && configuration.videoCapabilities.isEmpty())
            return false;
        bool hardware = requestsHardware(m_keySystem, configuration);
        if (hardware && (configuration.videoCapabilities.isEmpty() || !hardwareEnabled()))
            return false;
        auto supported = [hardware](const auto& capability, bool audio) {
            auto type = MIMEType::parse(capability.contentType);
            if (!type || !equalIgnoringASCIICase(type->essence(), audio ? "audio/mp4"_s : "video/mp4"_s))
                return false;
            auto codecs = type->codecs();
            if (codecs.size() != 1 || (audio && capability.robustness == "3000"_s))
                return false;
            if (hardware && !capability.encryptionScheme.isNull() && capability.encryptionScheme != "cenc"_s)
                return false;
            if (hardware && !audio)
                return codecs[0].startsWith("avc1."_s);
            return supportsCodec(codecs[0], audio);
        };
        return std::ranges::all_of(configuration.audioCapabilities, [&](auto& capability) { return supported(capability, true); })
            && std::ranges::all_of(configuration.videoCapabilities, [&](auto& capability) { return supported(capability, false); });
    }
    bool supportsConfigurationWithRestrictions(const CDMKeySystemConfiguration& configuration, const CDMRestrictions&) const final { return supportsConfiguration(configuration); }
    bool supportsSessionTypeWithConfiguration(const CDMSessionType& type, const CDMKeySystemConfiguration&) const final { return type == CDMSessionType::Temporary; }
    // A licence request names this site's own identity, encrypted for the
    // licence server, and Windows keeps state for the site in its folder.
    CDMRequirement distinctiveIdentifiersRequirement(const CDMKeySystemConfiguration&, const CDMRestrictions&) const final { return CDMRequirement::Required; }
    CDMRequirement persistentStateRequirement(const CDMKeySystemConfiguration&, const CDMRestrictions&) const final { return CDMRequirement::Required; }
    bool distinctiveIdentifiersAreUniquePerOriginAndClearable(const CDMKeySystemConfiguration&) const final { return true; }
    RefPtr<CDMInstance> createInstance() final { return adoptRef(new CDMInstancePlayReadyWin(m_keySystem, m_identity)); }
    void loadAndInitialize() final { }
    bool supportsServerCertificates() const final { return true; }
    bool supportsSessions() const final { return true; }
    bool supportsInitData(const String& type, const SharedBuffer& data) const final
    {
        return type == "cenc"_s && !SummitProtected::playReadyHeader(data.makeContiguous()->span()).empty();
    }
    RefPtr<SharedBuffer> sanitizeResponse(const SharedBuffer& response) const final
    {
        if (!response.size() || response.size() > maximumMessageSize)
            return nullptr;
        return response.makeContiguous();
    }
    std::optional<String> sanitizeSessionId(const String&) const final { return std::nullopt; }

private:
    const String m_keySystem;
    const String m_identity;
};

WTF_MAKE_TZONE_ALLOCATED_IMPL(CDMPrivatePlayReadyWin);

bool canRequestPlayReadyWin(const String& keySystem, const Vector<CDMKeySystemConfiguration>& candidates)
{
    if (!isPlayReadyWin(keySystem))
        return true;
    CDMPrivatePlayReadyWin cdm { keySystem, { } };
    return std::ranges::any_of(candidates, [&](auto& candidate) { return cdm.canRequest(candidate); });
}

class CDMFactoryPlayReadyWin final : public CDMFactory {
    WTF_MAKE_TZONE_ALLOCATED(CDMFactoryPlayReadyWin);
public:
    void ref() const final { }
    void deref() const final { }
    bool supportsKeySystem(const String& name) final { return isPlayReadyWin(name) && isInstalled(); }
    std::unique_ptr<CDMPrivate> createCDM(const String& name, const String& mediaKeysHashSalt, const CDMPrivateClient&) final
    {
        return makeUnique<CDMPrivatePlayReadyWin>(name, mediaKeysHashSalt);
    }
};

WTF_MAKE_TZONE_ALLOCATED_IMPL(CDMFactoryPlayReadyWin);

CDMFactory& playReadyFactoryWin()
{
    static NeverDestroyed<CDMFactoryPlayReadyWin> factory;
    return factory.get();
}

} // namespace WebCore

#endif // ENABLE(ENCRYPTED_MEDIA)
