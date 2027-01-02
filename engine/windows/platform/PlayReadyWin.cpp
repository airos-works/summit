/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include <initguid.h>
#include "PlayReadyWin.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <deque>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <utility>

#include <windows.h>
#include <audiosessiontypes.h>
#include <d3d11.h>
#include <d3d10.h>
#include <mfapi.h>
#include <mfcontentdecryptionmodule.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfmediaengine.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <propvarutil.h>
#include <shlwapi.h>
#include <windows.foundation.collections.h>
#include <windows.media.protection.h>
#include <wrl.h>
#include <wrl/wrappers/corewrappers.h>

#ifdef SUMMIT_PLAYREADY_TRACE
void summitPlayReadyTrace(const char*, long);
#endif

namespace SummitPlayReady {
namespace {

using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Make;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;
using Microsoft::WRL::WinRtClassicComMix;
using Microsoft::WRL::Wrappers::HStringReference;
namespace Protection = ABI::Windows::Media::Protection;
namespace Collections = ABI::Windows::Foundation::Collections;

// tests/PlayReadyPlay.cpp prints each step.
#ifdef SUMMIT_PLAYREADY_TRACE
#define TRACE_RESULT(call, result) summitPlayReadyTrace(#call, result)
#else
#define TRACE_RESULT(call, result) do { } while (0)
#endif
#define CHECK_RESULT(call) do { HRESULT hr_ = (call); TRACE_RESULT(call, hr_); if (FAILED(hr_)) return hr_; } while (0)

// Windows 11's name, which takes a robustness, and Windows 10's, which makes
// the software module and takes none.
constexpr const wchar_t* keySystem = L"com.microsoft.playready.recommendation";
constexpr const wchar_t* olderKeySystem = L"com.microsoft.playready.software";

DEFINE_PROPERTYKEY(OriginId, 0x1218a3e2, 0xcfb0, 0x4c98, 0x90, 0xe5, 0x5f, 0x58, 0x18, 0xd4, 0xb6, 0x7e, PID_FIRST_USABLE);
// What the protected process needs to make an object of a Windows Runtime
// class: an activation object of this class, with the name and the stream.
constexpr GUID storeActivate { 0x2df7b51e, 0x797b, 0x4d06, { 0xbe, 0x71, 0xd1, 0x4a, 0x52, 0xcf, 0x84, 0x21 } };
constexpr GUID className { 0x77631a31, 0xe5e7, 0x4785, { 0xbf, 0x17, 0x20, 0xf5, 0x7b, 0x22, 0x48, 0x02 } };
constexpr GUID objectStream { 0x3e73735c, 0xe6c0, 0x481d, { 0x82, 0x60, 0xee, 0x5d, 0xb1, 0x34, 0x3b, 0x5f } };

bool startMediaFoundation()
{
    static bool started = SUCCEEDED(MFStartup(MF_VERSION));
    return started;
}

HRESULT setText(IPropertyStore* store, REFPROPERTYKEY key, const wchar_t* text, bool bstr = false)
{
    PROPVARIANT value;
    PropVariantInit(&value);
    if (bstr) {
        value.vt = VT_BSTR;
        value.bstrVal = SysAllocString(text);
    } else
        CHECK_RESULT(InitPropVariantFromString(text, &value));
    HRESULT result = store->SetValue(key, value);
    PropVariantClear(&value);
    return result;
}

HRESULT setNumber(IPropertyStore* store, REFPROPERTYKEY key, ULONG number)
{
    PROPVARIANT value;
    InitPropVariantFromUInt32(number, &value);
    return store->SetValue(key, value);
}

// One capability with this robustness.
HRESULT setCapability(IPropertyStore* store, REFPROPERTYKEY key, const wchar_t* robustness)
{
    ComPtr<IPropertyStore> capability;
    CHECK_RESULT(PSCreateMemoryPropertyStore(IID_PPV_ARGS(&capability)));
    if (robustness && *robustness)
        CHECK_RESULT(setText(capability.Get(), MF_EME_ROBUSTNESS, robustness, true));
    PROPVARIANT list;
    PropVariantInit(&list);
    list.vt = VT_VARIANT | VT_VECTOR;
    list.capropvar.pElems = static_cast<PROPVARIANT*>(CoTaskMemAlloc(sizeof(PROPVARIANT)));
    if (!list.capropvar.pElems)
        return E_OUTOFMEMORY;
    list.capropvar.cElems = 1;
    PropVariantInit(list.capropvar.pElems);
    list.capropvar.pElems->vt = VT_UNKNOWN;
    list.capropvar.pElems->punkVal = capability.Detach();
    HRESULT result = store->SetValue(key, list);
    PropVariantClear(&list);
    return result;
}

HRESULT access(const wchar_t* system, const wchar_t* robustness, bool persistent, ComPtr<IMFContentDecryptionModuleAccess>& result)
{
    if (!startMediaFoundation())
        return E_FAIL;
    ComPtr<IMFMediaEngineClassFactory4> engines;
    CHECK_RESULT(CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&engines)));
    ComPtr<IMFContentDecryptionModuleFactory> factory;
    CHECK_RESULT(engines->CreateContentDecryptionModuleFactory(system, IID_PPV_ARGS(&factory)));
    ComPtr<IPropertyStore> configuration;
    CHECK_RESULT(PSCreateMemoryPropertyStore(IID_PPV_ARGS(&configuration)));
    CHECK_RESULT(setCapability(configuration.Get(), MF_EME_VIDEOCAPABILITIES, robustness));
    CHECK_RESULT(setNumber(configuration.Get(), MF_EME_PERSISTEDSTATE, persistent ? MF_MEDIAKEYS_REQUIREMENT_REQUIRED : MF_MEDIAKEYS_REQUIREMENT_OPTIONAL));
    CHECK_RESULT(setNumber(configuration.Get(), MF_EME_DISTINCTIVEID, MF_MEDIAKEYS_REQUIREMENT_REQUIRED));
    IPropertyStore* configurations[] = { configuration.Get() };
    return factory->CreateContentDecryptionModuleAccess(system, configurations, 1, &result);
}

HRESULT access(const wchar_t* robustness, bool persistent, ComPtr<IMFContentDecryptionModuleAccess>& result)
{
    HRESULT status = access(keySystem, robustness, persistent, result);
    if (SUCCEEDED(status) || (*robustness && wcscmp(robustness, L"150") && wcscmp(robustness, L"2000")))
        return status;
    return access(olderKeySystem, L"", persistent, result);
}

// Lets the module make its objects in the protected process. Windows gives a
// packaged app one of these; a program without a package brings its own.
class Host final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IMFPMPHostApp> {
public:
    explicit Host(ComPtr<IMFPMPHost>&& host)
        : m_host(std::move(host))
    {
    }

    STDMETHODIMP LockProcess() final { return m_host->LockProcess(); }
    STDMETHODIMP UnlockProcess() final { return m_host->UnlockProcess(); }
    STDMETHODIMP ActivateClassById(LPCWSTR id, IStream* stream, REFIID interfaceID, void** result) final
    {
        ComPtr<IMFAttributes> attributes;
        CHECK_RESULT(MFCreateAttributes(&attributes, 2));
        CHECK_RESULT(attributes->SetString(className, id));
        if (stream) {
            STATSTG stat { };
            CHECK_RESULT(stream->Stat(&stat, STATFLAG_NONAME));
            if (stat.cbSize.QuadPart > 16 * 1024 * 1024)
                return E_INVALIDARG;
            std::vector<BYTE> data(stat.cbSize.LowPart);
            ULONG size = 0;
            CHECK_RESULT(stream->Read(data.data(), static_cast<ULONG>(data.size()), &size));
            CHECK_RESULT(attributes->SetBlob(objectStream, data.data(), size));
        }
        ComPtr<IStream> serialized;
        CHECK_RESULT(CreateStreamOnHGlobal(nullptr, TRUE, &serialized));
        CHECK_RESULT(MFSerializeAttributesToStream(attributes.Get(), 0, serialized.Get()));
        CHECK_RESULT(serialized->Seek({ }, STREAM_SEEK_SET, nullptr));
        ComPtr<IMFActivate> activate;
        CHECK_RESULT(m_host->CreateObjectByCLSID(storeActivate, serialized.Get(), IID_PPV_ARGS(&activate)));
        CHECK_RESULT(activate->ActivateObject(interfaceID, result));
        return S_OK;
    }

private:
    ComPtr<IMFPMPHost> m_host;
};

class SessionCallbacks final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IMFContentDecryptionModuleSessionCallbacks> {
public:
    explicit SessionCallbacks(Module::Session&& session)
        : m_session(std::move(session))
    {
    }

    STDMETHODIMP KeyMessage(MF_MEDIAKEYSESSION_MESSAGETYPE type, const BYTE* data, DWORD size, LPCWSTR) final
    {
        auto kind = MessageType::LicenseRequest;
        if (type == MF_MEDIAKEYSESSION_MESSAGETYPE_LICENSE_RENEWAL)
            kind = MessageType::LicenseRenewal;
        else if (type == MF_MEDIAKEYSESSION_MESSAGETYPE_LICENSE_RELEASE)
            kind = MessageType::LicenseRelease;
        else if (type == MF_MEDIAKEYSESSION_MESSAGETYPE_INDIVIDUALIZATION_REQUEST)
            kind = MessageType::IndividualizationRequest;
        m_session.message(kind, std::vector<uint8_t>(data, data + size));
        return S_OK;
    }

    STDMETHODIMP KeyStatusChanged() final
    {
        m_session.keysChanged();
        return S_OK;
    }

private:
    Module::Session m_session;
};

KeyID bytes(const GUID& id)
{
    return { uint8_t(id.Data1 >> 24), uint8_t(id.Data1 >> 16), uint8_t(id.Data1 >> 8), uint8_t(id.Data1),
        uint8_t(id.Data2 >> 8), uint8_t(id.Data2), uint8_t(id.Data3 >> 8), uint8_t(id.Data3),
        id.Data4[0], id.Data4[1], id.Data4[2], id.Data4[3], id.Data4[4], id.Data4[5], id.Data4[6], id.Data4[7] };
}

GUID guid(const KeyID& id)
{
    GUID result { DWORD(id[0]) << 24 | DWORD(id[1]) << 16 | DWORD(id[2]) << 8 | id[3], WORD(id[4] << 8 | id[5]), WORD(id[6] << 8 | id[7]), { } };
    std::memcpy(result.Data4, id.data() + 8, 8);
    return result;
}

KeyStatus status(MF_MEDIAKEY_STATUS status)
{
    switch (status) {
    case MF_MEDIAKEY_STATUS_USABLE: return KeyStatus::Usable;
    case MF_MEDIAKEY_STATUS_EXPIRED: return KeyStatus::Expired;
    case MF_MEDIAKEY_STATUS_OUTPUT_DOWNSCALED: return KeyStatus::OutputDownscaled;
    case MF_MEDIAKEY_STATUS_OUTPUT_NOT_ALLOWED:
    case MF_MEDIAKEY_STATUS_OUTPUT_RESTRICTED: return KeyStatus::OutputRestricted;
    case MF_MEDIAKEY_STATUS_STATUS_PENDING: return KeyStatus::Pending;
    case MF_MEDIAKEY_STATUS_RELEASED: return KeyStatus::Released;
    default: return KeyStatus::InternalError;
    }
}

class SystemModule final : public Module {
public:
    explicit SystemModule(ComPtr<IMFContentDecryptionModule>&& module)
        : m_module(std::move(module))
    {
    }

    ~SystemModule()
    {
        for (auto& entry : m_sessions)
            entry.second->Close();
    }

    HRESULT start()
    {
        ComPtr<IMFPMPHost> host;
        CHECK_RESULT(service(IID_PPV_ARGS(&host)));
        CHECK_RESULT(m_module->SetPMPHostApp(Make<Host>(std::move(host)).Get()));
        return S_OK;
    }

    HRESULT service(REFIID interfaceID, void** result)
    {
        ComPtr<IMFGetService> services;
        CHECK_RESULT(m_module.As(&services));
        return services->GetService(MF_CONTENTDECRYPTIONMODULE_SERVICE, interfaceID, result);
    }

    IMFContentDecryptionModule* module() { return m_module.Get(); }

    // The same authority must come back for a stream, and it must live as
    // long as its decryptor.
    HRESULT authority(DWORD stream, REFIID interfaceID, IUnknown** result)
    {
        std::lock_guard lock(m_lock);
        if (auto known = m_authorities.find(stream); known != m_authorities.end())
            return known->second.CopyTo(result);
        if (!m_input)
            CHECK_RESULT(m_module->CreateTrustedInput(nullptr, 0, &m_input));
        ComPtr<IUnknown> authority;
        CHECK_RESULT(m_input->GetInputTrustAuthority(stream, interfaceID, &authority));
        m_authorities[stream] = authority;
        return authority.CopyTo(result);
    }

    // For the next player.
    void forgetAuthorities()
    {
        std::lock_guard lock(m_lock);
        m_authorities.clear();
    }

    uint64_t createSession(Session&& callbacks) final
    {
        ComPtr<IMFContentDecryptionModuleSession> session;
        if (FAILED(m_module->CreateSession(MF_MEDIAKEYSESSION_TYPE_TEMPORARY, Make<SessionCallbacks>(std::move(callbacks)).Get(), &session)))
            return 0;
        std::lock_guard lock(m_lock);
        m_sessions[++m_last] = std::move(session);
        return m_last;
    }

    bool generateRequest(uint64_t id, const std::vector<uint8_t>& data) final
    {
        auto session = find(id);
        if (!session)
            return false;
        HRESULT result = session->GenerateRequest(L"cenc", data.data(), static_cast<DWORD>(data.size()));
        TRACE_RESULT(GenerateRequest, result);
        return SUCCEEDED(result);
    }

    std::wstring sessionID(uint64_t id) final
    {
        auto session = find(id);
        LPWSTR text = nullptr;
        if (!session || FAILED(session->GetSessionId(&text)) || !text)
            return { };
        std::wstring result(text);
        CoTaskMemFree(text);
        return result;
    }

    bool update(uint64_t id, const std::vector<uint8_t>& licence) final
    {
        auto session = find(id);
        if (!session)
            return false;
        HRESULT result = session->Update(licence.data(), static_cast<DWORD>(licence.size()));
        TRACE_RESULT(Update, result);
        return SUCCEEDED(result);
    }

    std::vector<std::pair<KeyID, KeyStatus>> keys(uint64_t id) final
    {
        std::vector<std::pair<KeyID, KeyStatus>> result;
        auto session = find(id);
        MFMediaKeyStatus* statuses = nullptr;
        UINT count = 0;
        if (!session || FAILED(session->GetKeyStatuses(&statuses, &count)))
            return result;
        for (UINT i = 0; i < count; ++i) {
            if (statuses[i].cbKeyId == sizeof(GUID)) {
                GUID key;
                std::memcpy(&key, statuses[i].pbKeyId, sizeof(key));
                result.push_back({ bytes(key), status(statuses[i].eMediaKeyStatus) });
            }
            CoTaskMemFree(statuses[i].pbKeyId);
        }
        CoTaskMemFree(statuses);
        return result;
    }

    double expiration(uint64_t id) final
    {
        auto session = find(id);
        double value = 0;
        if (!session || FAILED(session->GetExpiration(&value)) || !value)
            return std::numeric_limits<double>::quiet_NaN();
        return value;
    }

    void close(uint64_t id) final
    {
        auto session = find(id);
        if (!session)
            return;
        {
            std::lock_guard lock(m_lock);
            m_sessions.erase(id);
        }
        session->Close();
    }

    bool setServerCertificate(const std::vector<uint8_t>& certificate) final
    {
        return SUCCEEDED(m_module->SetServerCertificate(certificate.data(), static_cast<DWORD>(certificate.size())));
    }

private:
    ComPtr<IMFContentDecryptionModuleSession> find(uint64_t id)
    {
        std::lock_guard lock(m_lock);
        auto session = m_sessions.find(id);
        return session == m_sessions.end() ? nullptr : session->second;
    }

    std::mutex m_lock;
    ComPtr<IMFContentDecryptionModule> m_module;
    ComPtr<IMFTrustedInput> m_input;
    std::map<DWORD, ComPtr<IUnknown>> m_authorities;
    std::map<uint64_t, ComPtr<IMFContentDecryptionModuleSession>> m_sessions;
    uint64_t m_last { 0 };
};

// ---- What the media engine plays ----

HRESULT mediaType(const Track& track, ComPtr<IMFMediaType>& type)
{
    CHECK_RESULT(MFCreateMediaType(&type));
    if (track.isVideo()) {
        CHECK_RESULT(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
        CHECK_RESULT(type->SetGUID(MF_MT_SUBTYPE, track.codec == Track::Codec::H264 ? MFVideoFormat_H264 : MFVideoFormat_HEVC));
        CHECK_RESULT(MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, track.width, track.height));
        return MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    }
    std::vector<uint8_t> format(sizeof(HEAACWAVEINFO) + track.config.size());
    HEAACWAVEINFO header { };
    header.wfx.wFormatTag = WAVE_FORMAT_MPEG_HEAAC;
    header.wfx.nChannels = static_cast<WORD>(track.channels);
    header.wfx.nSamplesPerSec = track.sampleRate;
    header.wfx.wBitsPerSample = 16;
    header.wfx.nAvgBytesPerSec = track.sampleRate * track.channels * 2;
    header.wfx.nBlockAlign = 1;
    header.wfx.cbSize = static_cast<WORD>(format.size() - sizeof(WAVEFORMATEX));
    header.wAudioProfileLevelIndication = 0xfe;
    std::memcpy(format.data(), &header, sizeof(header));
    if (!track.config.empty())
        std::memcpy(format.data() + sizeof(header), track.config.data(), track.config.size());
    return MFInitMediaTypeFromWaveFormatEx(type.Get(), reinterpret_cast<const WAVEFORMATEX*>(format.data()), static_cast<UINT32>(format.size()));
}

HRESULT makeSample(const Sample& source, IUnknown* token, ComPtr<IMFSample>& sample)
{
    CHECK_RESULT(MFCreateSample(&sample));
    if (source.key)
        CHECK_RESULT(sample->SetUINT32(MFSampleExtension_CleanPoint, 1));
    CHECK_RESULT(sample->SetSampleTime(source.time));
    CHECK_RESULT(sample->SetSampleDuration(source.duration));
    ComPtr<IMFMediaBuffer> buffer;
    CHECK_RESULT(MFCreateMemoryBuffer(static_cast<DWORD>(source.data.size()), &buffer));
    BYTE* data = nullptr;
    CHECK_RESULT(buffer->Lock(&data, nullptr, nullptr));
    std::memcpy(data, source.data.data(), source.data.size());
    buffer->Unlock();
    CHECK_RESULT(buffer->SetCurrentLength(static_cast<DWORD>(source.data.size())));
    CHECK_RESULT(sample->AddBuffer(buffer.Get()));
    if (token)
        CHECK_RESULT(sample->SetUnknown(MFSampleExtension_Token, token));
    if (!source.encrypted)
        return S_OK;

    CHECK_RESULT(sample->SetUINT32(MFSampleExtension_Encryption_ProtectionScheme, source.cbcs ? MF_SAMPLE_ENCRYPTION_PROTECTION_SCHEME_AES_CBC : MF_SAMPLE_ENCRYPTION_PROTECTION_SCHEME_AES_CTR));
    if (source.cbcs && source.skipBlocks) {
        CHECK_RESULT(sample->SetUINT32(MFSampleExtension_Encryption_CryptByteBlock, source.cryptBlocks));
        CHECK_RESULT(sample->SetUINT32(MFSampleExtension_Encryption_SkipByteBlock, source.skipBlocks));
    }
    CHECK_RESULT(sample->SetGUID(MFSampleExtension_Content_KeyID, guid(source.keyID)));
    CHECK_RESULT(sample->SetBlob(MFSampleExtension_Encryption_SampleID, source.iv.data(), static_cast<UINT32>(source.iv.size())));
    if (source.subsamples.empty())
        return S_OK;
    static_assert(sizeof(Subsample) == 2 * sizeof(DWORD));
    return sample->SetBlob(MFSampleExtension_Encryption_SubSample_Mapping, reinterpret_cast<const UINT8*>(source.subsamples.data()), static_cast<UINT32>(source.subsamples.size() * sizeof(Subsample)));
}

class Source;

class Stream final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IMFMediaStream> {
public:
    HRESULT open(Source*, DWORD id, const Track&, std::function<void()>&& needsSamples);

    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) final { return m_events->GetEvent(flags, event); }
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) final { return m_events->BeginGetEvent(callback, state); }
    STDMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) final { return m_events->EndGetEvent(result, event); }
    STDMETHODIMP QueueEvent(MediaEventType type, REFGUID extended, HRESULT status, const PROPVARIANT* value) final { return m_events->QueueEventParamVar(type, extended, status, value); }

    STDMETHODIMP GetMediaSource(IMFMediaSource**) final;
    STDMETHODIMP GetStreamDescriptor(IMFStreamDescriptor** result) final { return m_descriptor.CopyTo(result); }
    STDMETHODIMP RequestSample(IUnknown* token) final
    {
        {
            std::lock_guard lock(m_lock);
            if (!m_source)
                return MF_E_SHUTDOWN;
            m_requests.push_back(token);
        }
        serve();
        return S_OK;
    }

    void append(Sample&& sample)
    {
        {
            std::lock_guard lock(m_lock);
            m_samples.push_back(std::move(sample));
            m_last = false;
        }
        serve();
    }

    void endOfStream()
    {
        {
            std::lock_guard lock(m_lock);
            m_last = true;
        }
        serve();
    }

    size_t queued()
    {
        std::lock_guard lock(m_lock);
        return m_samples.size();
    }

    // The samples to come belong to the start at this position. The start of
    // an earlier seek may still come before it.
    void flush(int64_t position)
    {
        std::lock_guard lock(m_lock);
        m_target = position;
        m_samples.clear();
        m_last = false;
        m_ended = false;
        m_flushed = m_selected;
    }

    // The engine sought: whatever position it named, no other start comes.
    void settle()
    {
        {
            std::lock_guard lock(m_lock);
            if (!std::exchange(m_flushed, false))
                return;
        }
        serve();
    }

    void started(bool seeked, const PROPVARIANT* position)
    {
        {
            std::lock_guard lock(m_lock);
            if (position->vt == VT_I8)
                m_start = position->hVal.QuadPart;
            constexpr int64_t tolerance = 500000; // 50 ms
            if (position->vt == VT_I8 && std::abs(*m_start - m_target) <= tolerance)
                m_flushed = false;
            m_ended = false;
            m_running = true;
            m_selected = true;
            m_events->QueueEventParamVar(seeked ? MEStreamSeeked : MEStreamStarted, GUID_NULL, S_OK, position);
        }
        serve();
    }

    void paused()
    {
        std::lock_guard lock(m_lock);
        m_running = false;
        m_events->QueueEventParamVar(MEStreamPaused, GUID_NULL, S_OK, nullptr);
    }

    void stopped()
    {
        std::lock_guard lock(m_lock);
        m_running = false;
        m_requests.clear();
        m_events->QueueEventParamVar(MEStreamStopped, GUID_NULL, S_OK, nullptr);
    }

    void shutDown()
    {
        std::lock_guard lock(m_lock);
        m_source = nullptr;
        m_samples.clear();
        m_requests.clear();
        m_events->Shutdown();
    }

    bool isSelected() const { return m_selected; }
    void deselect() { m_selected = false; }
    bool isEncrypted() const { return m_encrypted; }
    bool ended() const { return m_ended; }

private:
    void serve();

    std::mutex m_lock;
    Source* m_source { nullptr };
    ComPtr<IMFMediaEventQueue> m_events;
    ComPtr<IMFStreamDescriptor> m_descriptor;
    std::function<void()> m_needsSamples;
    std::deque<ComPtr<IUnknown>> m_requests;
    std::deque<Sample> m_samples;
    std::optional<int64_t> m_start;
    int64_t m_target { 0 };
    bool m_encrypted { false };
    std::atomic<bool> m_selected { false };
    std::atomic<bool> m_ended { false };
    bool m_running { false };
    bool m_flushed { false };
    bool m_last { false };
};

// IMFMediaSource over the caller's queues. The media engine drives it from
// Media Foundation's work queue.
class Source final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IMFMediaSource, IMFTrustedInput, IMFGetService, IMFRateSupport, IMFRateControl> {
public:
    HRESULT open(std::shared_ptr<SystemModule> module, const std::vector<Track>& tracks, std::function<void(size_t)> needsSamples)
    {
        m_module = std::move(module);
        CHECK_RESULT(MFCreateEventQueue(&m_events));
        for (size_t i = 0; i < tracks.size(); ++i) {
            auto stream = Make<Stream>();
            CHECK_RESULT(stream->open(this, static_cast<DWORD>(i), tracks[i], [needsSamples, i] { needsSamples(i); }));
            m_streams.push_back(std::move(stream));
        }
        return S_OK;
    }

    Stream* stream(size_t index) { return index < m_streams.size() ? m_streams[index].Get() : nullptr; }
    size_t size() const { return m_streams.size(); }

    void flush(int64_t position)
    {
        m_finished = false;
        for (auto& stream : m_streams)
            stream->flush(position);
    }

    void settle()
    {
        for (auto& stream : m_streams)
            stream->settle();
    }

    void streamEnded()
    {
        for (auto& stream : m_streams) {
            if (stream->isSelected() && !stream->ended())
                return;
        }
        if (!m_finished.exchange(true))
            m_events->QueueEventParamVar(MEEndOfPresentation, GUID_NULL, S_OK, nullptr);
    }

    // IMFMediaEventGenerator
    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) final { return m_events->GetEvent(flags, event); }
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) final { return m_events->BeginGetEvent(callback, state); }
    STDMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) final { return m_events->EndGetEvent(result, event); }
    STDMETHODIMP QueueEvent(MediaEventType type, REFGUID extended, HRESULT status, const PROPVARIANT* value) final { return m_events->QueueEventParamVar(type, extended, status, value); }

    // IMFMediaSource
    STDMETHODIMP GetCharacteristics(DWORD* characteristics) final
    {
        if (m_state == State::ShutDown)
            return MF_E_SHUTDOWN;
        *characteristics = MFMEDIASOURCE_CAN_SEEK;
        return S_OK;
    }

    STDMETHODIMP CreatePresentationDescriptor(IMFPresentationDescriptor** result) final
    {
        if (m_state == State::ShutDown)
            return MF_E_SHUTDOWN;
        std::vector<ComPtr<IMFStreamDescriptor>> owners;
        std::vector<IMFStreamDescriptor*> descriptors;
        for (auto& stream : m_streams) {
            ComPtr<IMFStreamDescriptor> descriptor;
            CHECK_RESULT(stream->GetStreamDescriptor(&descriptor));
            descriptors.push_back(descriptor.Get());
            owners.push_back(std::move(descriptor));
        }
        ComPtr<IMFPresentationDescriptor> presentation;
        CHECK_RESULT(MFCreatePresentationDescriptor(static_cast<DWORD>(descriptors.size()), descriptors.data(), &presentation));
        for (DWORD i = 0; i < descriptors.size(); ++i)
            CHECK_RESULT(presentation->SelectStream(i));
        *result = presentation.Detach();
        return S_OK;
    }

    STDMETHODIMP Start(IMFPresentationDescriptor* presentation, const GUID*, const PROPVARIANT* position) final
    {
        if (m_state == State::ShutDown)
            return MF_E_SHUTDOWN;
        bool seeked = (m_state == State::Started || m_state == State::Paused) && position->vt != VT_EMPTY;
        m_finished = false;
        DWORD count = 0;
        CHECK_RESULT(presentation->GetStreamDescriptorCount(&count));
        std::vector<Stream*> started;
        for (DWORD i = 0; i < count; ++i) {
            ComPtr<IMFStreamDescriptor> descriptor;
            BOOL selected = FALSE;
            DWORD id = 0;
            CHECK_RESULT(presentation->GetStreamDescriptorByIndex(i, &selected, &descriptor));
            CHECK_RESULT(descriptor->GetStreamIdentifier(&id));
            auto* stream = this->stream(id);
            if (!stream)
                continue;
            if (!selected) {
                stream->deselect();
                continue;
            }
            CHECK_RESULT(m_events->QueueEventParamUnk(stream->isSelected() ? MEUpdatedStream : MENewStream, GUID_NULL, S_OK, static_cast<IMFMediaStream*>(stream)));
            started.push_back(stream);
        }
        CHECK_RESULT(m_events->QueueEventParamVar(seeked ? MESourceSeeked : MESourceStarted, GUID_NULL, S_OK, position));
        m_state = State::Started;
        for (auto* stream : started)
            stream->started(seeked, position);
        return S_OK;
    }

    STDMETHODIMP Stop() final
    {
        if (m_state == State::ShutDown)
            return MF_E_SHUTDOWN;
        m_state = State::Stopped;
        CHECK_RESULT(m_events->QueueEventParamVar(MESourceStopped, GUID_NULL, S_OK, nullptr));
        for (auto& stream : m_streams) {
            if (stream->isSelected())
                stream->stopped();
        }
        return S_OK;
    }

    STDMETHODIMP Pause() final
    {
        if (m_state == State::ShutDown)
            return MF_E_SHUTDOWN;
        if (m_state != State::Started)
            return MF_E_INVALID_STATE_TRANSITION;
        m_state = State::Paused;
        CHECK_RESULT(m_events->QueueEventParamVar(MESourcePaused, GUID_NULL, S_OK, nullptr));
        for (auto& stream : m_streams) {
            if (stream->isSelected())
                stream->paused();
        }
        return S_OK;
    }

    STDMETHODIMP Shutdown() final
    {
        if (m_state.exchange(State::ShutDown) == State::ShutDown)
            return MF_E_SHUTDOWN;
        for (auto& stream : m_streams)
            stream->shutDown();
        m_events->Shutdown();
        return S_OK;
    }

    // IMFTrustedInput
    STDMETHODIMP GetInputTrustAuthority(DWORD id, REFIID interfaceID, IUnknown** result) final
    {
        if (m_state == State::ShutDown)
            return MF_E_SHUTDOWN;
        auto* stream = this->stream(id);
        if (!stream)
            return E_INVALIDARG;
        if (!stream->isEncrypted())
            return MF_E_NOT_PROTECTED;
        return m_module->authority(id, interfaceID, result);
    }

    // IMFGetService
    STDMETHODIMP GetService(REFGUID service, REFIID interfaceID, LPVOID* result) final
    {
        return service == MF_RATE_CONTROL_SERVICE ? QueryInterface(interfaceID, result) : MF_E_UNSUPPORTED_SERVICE;
    }

    // IMFRateSupport and IMFRateControl
    STDMETHODIMP GetSlowestRate(MFRATE_DIRECTION direction, BOOL, float* rate) final
    {
        *rate = 0;
        return direction == MFRATE_REVERSE ? MF_E_REVERSE_UNSUPPORTED : S_OK;
    }
    STDMETHODIMP GetFastestRate(MFRATE_DIRECTION direction, BOOL, float* rate) final
    {
        *rate = direction == MFRATE_REVERSE ? 0 : 8;
        return direction == MFRATE_REVERSE ? MF_E_REVERSE_UNSUPPORTED : S_OK;
    }
    STDMETHODIMP IsRateSupported(BOOL thin, float rate, float* nearest) final
    {
        if (nearest)
            *nearest = std::min(std::max(rate, 0.f), 8.f);
        if (thin)
            return MF_E_THINNING_UNSUPPORTED;
        return rate < 0 ? MF_E_REVERSE_UNSUPPORTED : rate > 8 ? MF_E_UNSUPPORTED_RATE : S_OK;
    }
    STDMETHODIMP SetRate(BOOL thin, float rate) final
    {
        CHECK_RESULT(IsRateSupported(thin, rate, nullptr));
        m_rate = rate;
        PROPVARIANT value;
        PropVariantInit(&value);
        value.vt = VT_R4;
        value.fltVal = rate;
        return m_events->QueueEventParamVar(MESourceRateChanged, GUID_NULL, S_OK, &value);
    }
    STDMETHODIMP GetRate(BOOL* thin, float* rate) final
    {
        if (thin)
            *thin = FALSE;
        *rate = m_rate;
        return S_OK;
    }

private:
    enum class State { Ready, Started, Paused, Stopped, ShutDown };

    std::shared_ptr<SystemModule> m_module;
    ComPtr<IMFMediaEventQueue> m_events;
    std::vector<ComPtr<Stream>> m_streams;
    std::atomic<State> m_state { State::Ready };
    std::atomic<bool> m_finished { false };
    std::atomic<float> m_rate { 1 };
};

HRESULT Stream::open(Source* source, DWORD id, const Track& track, std::function<void()>&& needsSamples)
{
    m_source = source;
    m_encrypted = track.encrypted;
    m_needsSamples = std::move(needsSamples);
    ComPtr<IMFMediaType> type;
    CHECK_RESULT(mediaType(track, type));
    CHECK_RESULT(MFCreateStreamDescriptor(id, 1, type.GetAddressOf(), &m_descriptor));
    if (m_encrypted)
        CHECK_RESULT(m_descriptor->SetUINT32(MF_SD_PROTECTED, 1));
    return MFCreateEventQueue(&m_events);
}

STDMETHODIMP Stream::GetMediaSource(IMFMediaSource** result)
{
    std::lock_guard lock(m_lock);
    if (!m_source)
        return MF_E_SHUTDOWN;
    return static_cast<IMFMediaSource*>(m_source)->QueryInterface(IID_PPV_ARGS(result));
}

void Stream::serve()
{
    ComPtr<Source> ended;
    bool hungry = false;
    {
        std::lock_guard lock(m_lock);
        while (m_source && m_running && !m_requests.empty()) {
            if (m_flushed) {
                // A seek is on its way, and an earlier one may still wait
                // for a picture. A tick says that none will come.
                if (m_start) {
                    PROPVARIANT time;
                    PropVariantInit(&time);
                    time.vt = VT_I8;
                    time.hVal.QuadPart = *m_start;
                    m_events->QueueEventParamVar(MEStreamTick, GUID_NULL, S_OK, &time);
                }
                break;
            }
            if (m_samples.empty()) {
                if (m_last && !m_ended) {
                    m_ended = true;
                    m_requests.clear();
                    m_events->QueueEventParamUnk(MEEndOfStream, GUID_NULL, S_OK, nullptr);
                    ended = m_source;
                }
                hungry = !m_last;
                break;
            }
            ComPtr<IMFSample> sample;
            HRESULT result = makeSample(m_samples.front(), m_requests.front().Get(), sample);
            m_samples.pop_front();
            m_requests.pop_front();
            if (FAILED(result)) {
                m_events->QueueEventParamVar(MEError, GUID_NULL, result, nullptr);
                break;
            }
            m_events->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, sample.Get());
        }
        hungry |= m_source && !m_last && m_samples.size() < 8;
    }
    if (ended)
        ended->streamEnded();
    if (hungry)
        m_needsSamples();
}

// Gives the media engine the source for the address it is told to load.
class Extension final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IMFMediaEngineExtension> {
public:
    static constexpr const wchar_t* address = L"summit-protected:";

    void setSource(IUnknown* source)
    {
        std::lock_guard lock(m_lock);
        m_source = source;
    }

    STDMETHODIMP CanPlayType(BOOL, BSTR, MF_MEDIA_ENGINE_CANPLAY* answer) final
    {
        *answer = MF_MEDIA_ENGINE_CANPLAY_NOT_SUPPORTED;
        return S_OK;
    }

    STDMETHODIMP BeginCreateObject(BSTR url, IMFByteStream*, MF_OBJECT_TYPE type, IUnknown** cancel, IMFAsyncCallback* callback, IUnknown* state) final
    {
        if (cancel)
            *cancel = nullptr;
        if (type != MF_OBJECT_MEDIASOURCE || !url || std::wcscmp(url, address))
            return MF_E_UNEXPECTED;
        ComPtr<IUnknown> source;
        {
            std::lock_guard lock(m_lock);
            source = m_source;
        }
        if (!source)
            return MF_E_SHUTDOWN;
        ComPtr<IMFAsyncResult> result;
        CHECK_RESULT(MFCreateAsyncResult(source.Get(), callback, state, &result));
        CHECK_RESULT(result->SetStatus(S_OK));
        return callback->Invoke(result.Get());
    }

    STDMETHODIMP CancelObjectCreation(IUnknown*) final { return S_OK; }

    STDMETHODIMP EndCreateObject(IMFAsyncResult* result, IUnknown** object) final
    {
        CHECK_RESULT(result->GetStatus());
        return result->GetObject(object);
    }

private:
    std::mutex m_lock;
    ComPtr<IUnknown> m_source;
};

// Tells the media engine which protected process holds the module, and lets
// the module answer when the decryptor asks for a key it doesn't have yet.
class Protector final : public RuntimeClass<RuntimeClassFlags<WinRtClassicComMix>, IMFContentProtectionManager, Protection::IMediaProtectionManager> {
    InspectableClass(L"Summit.ProtectionManager", BaseTrust)
public:
    HRESULT open(std::shared_ptr<SystemModule> module, std::function<void()>&& waiting)
    {
        m_module = std::move(module);
        m_waiting = std::move(waiting);
        CHECK_RESULT(RoActivateInstance(HStringReference(RuntimeClass_Windows_Foundation_Collections_PropertySet).Get(), &m_properties));
        ComPtr<Protection::IMediaProtectionPMPServer> server;
        CHECK_RESULT(m_module->service(IID_PPV_ARGS(&server)));
        ComPtr<Collections::IMap<HSTRING, IInspectable*>> map;
        CHECK_RESULT(m_properties.As(&map));
        boolean replaced = false;
        return map->Insert(HStringReference(L"Windows.Media.Protection.MediaProtectionPMPServer").Get(), server.Get(), &replaced);
    }

    STDMETHODIMP BeginEnableContent(IMFActivate* activate, IMFTopology*, IMFAsyncCallback* callback, IUnknown* state) final
    {
        ComPtr<IMFAsyncResult> result;
        CHECK_RESULT(MFCreateAsyncResult(nullptr, callback, state, &result));
        ComPtr<IUnknown> object;
        CHECK_RESULT(activate->ActivateObject(IID_PPV_ARGS(&object)));
        ComPtr<IMFContentEnabler> enabler;
        CHECK_RESULT(object.As(&enabler));
        GUID type { };
        CHECK_RESULT(enabler->GetEnableType(&type));
        if (type == MFENABLETYPE_MF_RebootRequired)
            return MF_E_REBOOT_REQUIRED;
        if (type == MFENABLETYPE_MF_UpdateRevocationInformation)
            return MF_E_GRL_VERSION_TOO_LOW;
        if (type == MFENABLETYPE_MF_UpdateUntrustedComponent)
            return HRESULT_FROM_WIN32(ERROR_INVALID_IMAGE_HASH);
        CHECK_RESULT(m_module->module()->SetContentEnabler(enabler.Get(), result.Get()));
        m_waiting();
        return S_OK;
    }

    STDMETHODIMP EndEnableContent(IMFAsyncResult*) final { return S_OK; }

    IFACEMETHODIMP add_ServiceRequested(Protection::IServiceRequestedEventHandler*, EventRegistrationToken*) final { return E_NOTIMPL; }
    IFACEMETHODIMP remove_ServiceRequested(EventRegistrationToken) final { return E_NOTIMPL; }
    IFACEMETHODIMP add_RebootNeeded(Protection::IRebootNeededEventHandler*, EventRegistrationToken*) final { return E_NOTIMPL; }
    IFACEMETHODIMP remove_RebootNeeded(EventRegistrationToken) final { return E_NOTIMPL; }
    IFACEMETHODIMP add_ComponentLoadFailed(Protection::IComponentLoadFailedEventHandler*, EventRegistrationToken*) final { return E_NOTIMPL; }
    IFACEMETHODIMP remove_ComponentLoadFailed(EventRegistrationToken) final { return E_NOTIMPL; }
    IFACEMETHODIMP get_Properties(Collections::IPropertySet** result) final { return m_properties.CopyTo(result); }

private:
    std::shared_ptr<SystemModule> m_module;
    std::function<void()> m_waiting;
    ComPtr<Collections::IPropertySet> m_properties;
};

class Notify final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IMFMediaEngineNotify> {
public:
    explicit Notify(std::function<void(DWORD, DWORD_PTR, DWORD)>&& handler)
        : m_handler(std::move(handler))
    {
    }

    void stop()
    {
        std::lock_guard lock(m_lock);
        m_handler = nullptr;
    }

    STDMETHODIMP EventNotify(DWORD event, DWORD_PTR first, DWORD second) final
    {
        std::lock_guard lock(m_lock);
        if (m_handler)
            m_handler(event, first, second);
        return S_OK;
    }

private:
    std::recursive_mutex m_lock;
    std::function<void(DWORD, DWORD_PTR, DWORD)> m_handler;
};

// The one device of this process for protected video.
HRESULT deviceManager(ComPtr<IMFDXGIDeviceManager>& manager)
{
    static std::mutex lock;
    static ComPtr<IMFDXGIDeviceManager> shared;
    std::lock_guard guard(lock);
    if (!shared) {
        UINT token = 0;
        ComPtr<IMFDXGIDeviceManager> created;
        CHECK_RESULT(MFCreateDXGIDeviceManager(&token, &created));
        ComPtr<ID3D11Device> device;
        UINT flags = D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS;
        HRESULT result = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, nullptr);
        // Without a graphics driver Windows draws in software.
        if (FAILED(result))
            CHECK_RESULT(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, nullptr));
        ComPtr<ID3D10Multithread> threads;
        CHECK_RESULT(device.As(&threads));
        threads->SetMultithreadProtected(TRUE);
        CHECK_RESULT(created->ResetDevice(device.Get(), token));
        shared = std::move(created);
    }
    manager = shared;
    return S_OK;
}

class SystemPlayer final : public Player {
public:
    ~SystemPlayer() { stop(); }

    HRESULT open(std::shared_ptr<SystemModule> module, std::vector<Track>&& tracks, Client&& client)
    {
        m_client = std::move(client);
        bool video = false;
        for (auto& track : tracks)
            video |= track.isVideo();

        ComPtr<IMFAttributes> attributes;
        CHECK_RESULT(MFCreateAttributes(&attributes, 6));
        m_notify = Make<Notify>([this](DWORD event, DWORD_PTR first, DWORD second) { notify(event, first, second); });
        m_extension = Make<Extension>();
        CHECK_RESULT(attributes->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, m_notify.Get()));
        CHECK_RESULT(attributes->SetUnknown(MF_MEDIA_ENGINE_EXTENSION, m_extension.Get()));
        CHECK_RESULT(attributes->SetUINT32(MF_MEDIA_ENGINE_CONTENT_PROTECTION_FLAGS, MF_MEDIA_ENGINE_ENABLE_PROTECTED_CONTENT));
        CHECK_RESULT(attributes->SetUINT32(MF_MEDIA_ENGINE_AUDIO_CATEGORY, AudioCategory_Media));
        if (video) {
            // Output protection is judged for the display this window is on.
            m_window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP | WS_DISABLED, 0, 0, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            if (!m_window)
                return HRESULT_FROM_WIN32(GetLastError());
            CHECK_RESULT(attributes->SetUINT64(MF_MEDIA_ENGINE_OPM_HWND, reinterpret_cast<UINT64>(m_window)));
            ComPtr<IMFDXGIDeviceManager> manager;
            CHECK_RESULT(deviceManager(manager));
            CHECK_RESULT(attributes->SetUnknown(MF_MEDIA_ENGINE_DXGI_MANAGER, manager.Get()));
        }
        ComPtr<IMFMediaEngineClassFactory> factory;
        CHECK_RESULT(CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
        ComPtr<IMFMediaEngine> engine;
        CHECK_RESULT(factory->CreateInstance(video ? 0 : MF_MEDIA_ENGINE_AUDIOONLY, attributes.Get(), &engine));
        CHECK_RESULT(engine.As(&m_engine));
        if (video)
            CHECK_RESULT(m_engine->EnableWindowlessSwapchainMode(TRUE));

        module->forgetAuthorities();
        m_protector = Make<Protector>();
        // Media Foundation's threads may still be in these while the player goes.
        CHECK_RESULT(m_protector->open(module, std::function(m_client.waitingForKey)));
        ComPtr<IMFMediaEngineProtectedContent> content;
        CHECK_RESULT(m_engine.As(&content));
        CHECK_RESULT(content->SetContentProtectionManager(m_protector.Get()));

        m_source = Make<Source>();
        CHECK_RESULT(m_source->open(std::move(module), tracks, m_client.needsSamples));
        m_extension->setSource(static_cast<IMFMediaSource*>(m_source.Get()));
        BSTR address = SysAllocString(Extension::address);
        HRESULT result = m_engine->SetSource(address);
        SysFreeString(address);
        return result;
    }

    void append(size_t track, Sample&& sample) final
    {
        if (auto* stream = m_source->stream(track))
            stream->append(std::move(sample));
    }
    void endOfStream(size_t track) final
    {
        if (auto* stream = m_source->stream(track))
            stream->endOfStream();
    }
    size_t queued(size_t track) final
    {
        auto* stream = m_source->stream(track);
        return stream ? stream->queued() : 0;
    }
    void play() final { m_engine->Play(); }
    void pause() final { m_engine->Pause(); }
    void seek(double time) final
    {
        m_source->flush(std::llround(time * 10000000));
        m_engine->SetCurrentTime(time);
    }
    void settle() final
    {
        if (!m_engine->IsSeeking())
            m_source->settle();
    }
    void setRate(double rate) final
    {
        m_engine->SetDefaultPlaybackRate(rate);
        m_engine->SetPlaybackRate(rate);
    }
    void setVolume(double volume) final { m_engine->SetVolume(volume); }
    double currentTime() final { return m_engine->GetCurrentTime(); }
    bool hasCurrentData() final { return m_engine->GetReadyState() >= MF_MEDIA_ENGINE_READY_HAVE_CURRENT_DATA && !m_engine->IsSeeking(); }
    bool ended() final { return m_engine->IsEnded(); }
    bool videoSize(unsigned& width, unsigned& height) final
    {
        DWORD x = 0;
        DWORD y = 0;
        if (FAILED(m_engine->GetNativeVideoSize(&x, &y)))
            return false;
        width = x;
        height = y;
        return x && y;
    }
    void setOutputSize(unsigned width, unsigned height) final
    {
        RECT rect { 0, 0, static_cast<LONG>(width), static_cast<LONG>(height) };
        m_engine->UpdateVideoStream(nullptr, &rect, nullptr);
    }
    void* surface() final
    {
        HANDLE handle = nullptr;
        return SUCCEEDED(m_engine->GetVideoSwapchainHandle(&handle)) ? handle : nullptr;
    }
    unsigned framesShown() final { return statistic(MF_MEDIA_ENGINE_STATISTIC_FRAMES_RENDERED); }
    unsigned framesDropped() final { return statistic(MF_MEDIA_ENGINE_STATISTIC_FRAMES_DROPPED); }

    void stop() final
    {
        if (m_notify)
            m_notify->stop();
        if (m_engine) {
            m_engine->Shutdown();
            m_engine.Reset();
        }
        if (m_extension)
            m_extension->setSource(nullptr);
        if (m_source)
            m_source->Shutdown();
        if (HWND window = std::exchange(m_window, nullptr))
            DestroyWindow(window);
    }

private:
    unsigned statistic(MF_MEDIA_ENGINE_STATISTIC which)
    {
        PROPVARIANT value;
        PropVariantInit(&value);
        return m_engine && SUCCEEDED(m_engine->GetStatistics(which, &value)) ? value.ulVal : 0;
    }

    void notify(DWORD event, DWORD_PTR first, DWORD second)
    {
        if (m_client.trace)
            m_client.trace(static_cast<int>(event));
        switch (event) {
        case MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA:
        case MF_MEDIA_ENGINE_EVENT_FORMATCHANGE:
            m_client.metadata();
            break;
        case MF_MEDIA_ENGINE_EVENT_CANPLAY:
        case MF_MEDIA_ENGINE_EVENT_CANPLAYTHROUGH:
        case MF_MEDIA_ENGINE_EVENT_PLAYING:
            m_client.canPlay();
            break;
        case MF_MEDIA_ENGINE_EVENT_WAITING:
            m_client.waiting();
            break;
        case MF_MEDIA_ENGINE_EVENT_SEEKED:
            m_client.seeked();
            break;
        case MF_MEDIA_ENGINE_EVENT_ENDED:
            m_client.ended();
            break;
        case MF_MEDIA_ENGINE_EVENT_ERROR:
            m_client.failed(static_cast<uint32_t>(first), static_cast<int32_t>(second));
            break;
        }
    }

    Client m_client;
    HWND m_window { nullptr };
    ComPtr<Notify> m_notify;
    ComPtr<Extension> m_extension;
    ComPtr<Protector> m_protector;
    ComPtr<Source> m_source;
    ComPtr<IMFMediaEngineEx> m_engine;
};

} // namespace

bool Module::supports(const wchar_t* robustness, bool persistent)
{
    ComPtr<IMFContentDecryptionModuleAccess> result;
    return SUCCEEDED(access(robustness, persistent, result));
}

std::shared_ptr<Module> Module::create(const std::wstring& origin, const std::wstring& store, bool hardware)
{
    ComPtr<IMFContentDecryptionModuleAccess> allowed;
    ComPtr<IPropertyStore> properties;
    ComPtr<IMFContentDecryptionModule> module;
    auto make = [&]() -> HRESULT {
        // A request for hardware security must never use the older software CDM.
        if (hardware)
            CHECK_RESULT(access(keySystem, L"3000", true, allowed));
        else
            CHECK_RESULT(access(L"", true, allowed));
        CHECK_RESULT(PSCreateMemoryPropertyStore(IID_PPV_ARGS(&properties)));
        CHECK_RESULT(setText(properties.Get(), OriginId, origin.c_str()));
        CHECK_RESULT(setText(properties.Get(), MF_CONTENTDECRYPTIONMODULE_STOREPATH, store.c_str()));
        CHECK_RESULT(allowed->CreateContentDecryptionModule(properties.Get(), &module));
        return S_OK;
    };
    if (FAILED(make()))
        return nullptr;
    auto result = std::make_shared<SystemModule>(std::move(module));
    return SUCCEEDED(result->start()) ? result : nullptr;
}

bool Player::hasSoundOutput()
{
    ComPtr<IMMDeviceEnumerator> devices;
    ComPtr<IMMDevice> device;
    return SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&devices)))
        && SUCCEEDED(devices->GetDefaultAudioEndpoint(eRender, eConsole, &device));
}

std::shared_ptr<Player> Player::create(std::shared_ptr<Module> module, std::vector<Track>&& tracks, Client&& client)
{
    auto player = std::make_shared<SystemPlayer>();
    if (FAILED(player->open(std::static_pointer_cast<SystemModule>(module), std::move(tracks), std::move(client))))
        return nullptr;
    return player;
}

} // namespace SummitPlayReady
