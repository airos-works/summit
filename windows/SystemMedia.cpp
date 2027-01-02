#include "MainThread.h"
#include "MediaPanel.h"
#include "Script.h"
#include "core/LinkPrivacy.h"
#include "core/Address.h"
#include "core/MediaControls.h"
#include <WebKit/WKData.h>
#include <nlohmann/json.hpp>
#include <roapi.h>
#include <shcore.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <systemmediatransportcontrolsinterop.h>
#include <wincrypt.h>
#include <propkey.h>
#include <propsys.h>
#include <windows.media.h>
#include <windows.storage.streams.h>
#include <wrl/client.h>
#include <wrl/event.h>
#include <wrl/implements.h>
#include <wrl/wrappers/corewrappers.h>

namespace summit::win {
namespace {
namespace wm = ABI::Windows::Media;
namespace wf = ABI::Windows::Foundation;
namespace streams = ABI::Windows::Storage::Streams;
using Microsoft::WRL::Callback;
using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::FtmBase;
using Microsoft::WRL::Implements;
using Microsoft::WRL::RuntimeClassFlags;
using Microsoft::WRL::Wrappers::HStringReference;
constexpr wchar_t kClass[] = L"SummitSystemMedia", kWorld[] = L"summit-media";
constexpr UINT_PTR kPoll = 1;

struct Shown {
    std::wstring title, artist;
    bool paused = false, play = false, pause = false, next = false, previous = false, seekable = false;
    bool operator==(const Shown&) const = default;
};

// Windows calls from threads of its own.
template<typename Handler, typename Call> ComPtr<Handler> agile(Call call)
{
    return Callback<Implements<RuntimeClassFlags<ClassicCom>, Handler, FtmBase>>(std::move(call));
}

class SystemMedia {
public:
    SystemMedia();
    ~SystemMedia();
    void changed();
    bool awake(const Tab& tab) const { return tab.id == fTab && GetTickCount64() < fAwake; }

private:
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    Tab* player() const;
    bool open();
    void ask(Tab&, const char* command = "", int64_t value = 0);
    void show(const Tab&, const nlohmann::json&);
    void hide();
    void press(wm::SystemMediaTransportControlsButton);
    void picture(const std::string& dataURL);
    void timeline(double time, double duration, bool seekable);

    HWND fWindow = nullptr;
    ComPtr<wm::ISystemMediaTransportControls> fControls;
    ComPtr<wm::ISystemMediaTransportControls2> fTimeline;
    EventRegistrationToken fPressed {}, fMoved {};
    int64_t fTab = 0;
    bool fFailed = false, fOn = false;
    // The controls hold a picture, or know that there is none, for this tab.
    int64_t fPictureOf = 0;
    ULONGLONG fAwake = 0;
    double fDuration = 0;
    Shown fShown;
};
std::unique_ptr<SystemMedia> systemMedia;

SystemMedia::SystemMedia()
{
    WNDCLASSW type {};
    type.lpfnWndProc = procedure;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = kClass;
    RegisterClassW(&type);
}

SystemMedia::~SystemMedia()
{
    hide();
    if (fControls) fControls->remove_ButtonPressed(fPressed);
    if (fTimeline) fTimeline->remove_PlaybackPositionChangeRequested(fMoved);
    if (fWindow) DestroyWindow(fWindow);
}

LRESULT CALLBACK SystemMedia::procedure(HWND window, UINT message, WPARAM w, LPARAM l)
{
    if (message == WM_TIMER && w == kPoll && systemMedia) {
        systemMedia->changed();
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}

// Windows takes the name and the icon from the Start menu entry with the
// window's application ID, else it says "Unknown app". The installer's entry
// has none of its own, so its ID is the path that it starts: Summit.exe above
// this version's folder. Only this window says so; the taskbar keeps its own
// grouping.
void nameWindow(HWND window)
{
    wchar_t path[MAX_PATH];
    const auto length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (!length || length >= MAX_PATH) return;
    const fs::path program(path);
    auto id = (program.parent_path().parent_path() / program.filename()).wstring();
    ComPtr<IPropertyStore> store;
    if (GetFileAttributesW(id.c_str()) == INVALID_FILE_ATTRIBUTES || FAILED(SHGetPropertyStoreForWindow(window, IID_PPV_ARGS(&store)))) return;
    PROPVARIANT value {};
    value.vt = VT_LPWSTR;
    value.pwszVal = id.data();
    store->SetValue(PKEY_AppUserModel_ID, value);
}

// Only when something plays for the first time: starting Summit costs nothing.
bool SystemMedia::open()
{
    if (fControls || fFailed) return !fFailed;
    fFailed = true;
    // Never shown. The controls belong to a window, and Summit's may close.
    fWindow = CreateWindowExW(WS_EX_TOOLWINDOW, kClass, L"Summit", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (fWindow) nameWindow(fWindow);
    ComPtr<ISystemMediaTransportControlsInterop> interop;
    if (!fWindow || FAILED(RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Media_SystemMediaTransportControls).Get(), IID_PPV_ARGS(&interop)))
        || FAILED(interop->GetForWindow(fWindow, IID_PPV_ARGS(&fControls)))) return false;
    const auto pressed = agile<wf::ITypedEventHandler<wm::SystemMediaTransportControls*, wm::SystemMediaTransportControlsButtonPressedEventArgs*>>(
        [](wm::ISystemMediaTransportControls*, wm::ISystemMediaTransportControlsButtonPressedEventArgs* args) {
            wm::SystemMediaTransportControlsButton button;
            if (SUCCEEDED(args->get_Button(&button))) onMain([button] { if (systemMedia) systemMedia->press(button); });
            return S_OK;
        });
    if (FAILED(fControls->add_ButtonPressed(pressed.Get(), &fPressed))) return false;
    if (SUCCEEDED(fControls.As(&fTimeline))) {
        const auto moved = agile<wf::ITypedEventHandler<wm::SystemMediaTransportControls*, wm::PlaybackPositionChangeRequestedEventArgs*>>(
            [](wm::ISystemMediaTransportControls*, wm::IPlaybackPositionChangeRequestedEventArgs* args) {
                wf::TimeSpan to;
                if (SUCCEEDED(args->get_RequestedPlaybackPosition(&to))) onMain([to = double(to.Duration) / 1e7] {
                    if (!systemMedia || systemMedia->fDuration <= 0) return;
                    if (auto* tab = tabWithID(systemMedia->fTab)) systemMedia->ask(*tab, "seek", std::clamp<int64_t>(int64_t(10000 * to / systemMedia->fDuration), 0, 10000));
                });
                return S_OK;
            });
        fTimeline->add_PlaybackPositionChangeRequested(moved.Get(), &fMoved);
    }
    fFailed = false;
    return true;
}

// The tab that began to sound last; one that is paused only while none plays.
Tab* SystemMedia::player() const
{
    Tab* found = nullptr;
    for (const auto& window : Application::shared->windows) {
        if (window->closing) continue;
        for (const auto& tab : window->tabs) {
            if (!tab->page || tab->failed || tab->lockedAway() || !tab->media.heard || !(tab->audible || tab->media.known)) continue;
            if (!found || std::pair(tab->audible, tab->media.heard) > std::pair(found->audible, found->media.heard)) found = tab.get();
        }
    }
    return found;
}

void SystemMedia::changed()
{
    auto* tab = player();
    if (!tab) return hide();
    if (tab->id != fTab) {
        fTab = tab->id;
        fPictureOf = 0;
    }
    ask(*tab);
    // The page tells of a new track or a jump by nothing.
    if (tab->audible && open()) SetTimer(fWindow, kPoll, 2000, nullptr);
    else if (fWindow) KillTimer(fWindow, kPoll);
}

void SystemMedia::ask(Tab& tab, const char* command, int64_t value)
{
    // Only fixed command names and whole numbers enter the script.
    const auto script = std::string("JSON.stringify(") + kSystemMediaControls + "(" + kMediaControls + ",'" + command + "'," + std::to_string(value)
        + (fPictureOf == tab.id || tab.unrecorded() ? ",false))" : ",true))");
    askWorld(tab, kWorld, script, [visit = tab.visit](Tab& tab, std::optional<std::string> answer) {
        if (!systemMedia || systemMedia->fTab != tab.id || tab.visit != visit || !answer) return;
        const auto data = nlohmann::json::parse(*answer, nullptr, false);
        if (data.is_object()) systemMedia->show(tab, data);
    });
}

void SystemMedia::show(const Tab& tab, const nlohmann::json& data)
{
    auto flag = [&](const char* name) {
        const auto found = data.find(name);
        return found != data.end() && found->is_boolean() && found->get<bool>();
    };
    auto number = [&](const char* name) {
        const auto found = data.find(name);
        return found != data.end() && found->is_number() ? found->get<double>() : -1;
    };
    auto text = [&](const char* name) {
        const auto found = data.find(name);
        return found != data.end() && found->is_string() ? DisplayText(found->get<std::string>(), 200) : std::string();
    };
    // Sound without a player that could be steered (a frame of another site,
    // Web Audio), a player that ended, and the short sound of a message.
    const double duration = number("duration");
    if (!(flag("play") || flag("pause")) || (duration > 0 && duration < 5 && !flag("session"))) return hide();
    if (!open()) return;
    Shown now;
    now.paused = flag("player") ? flag("paused") : !tab.audible;
    now.play = flag("play");
    now.pause = flag("pause");
    const bool secret = tab.unrecorded() || tab.window.tor;
    if (secret) now.title = L"Summit is playing"; // and nothing of the page
    else {
        now.title = wide(text("title"));
        if (now.title.empty()) now.title = wide(DisplayText(tab.record.title, 200));
        if (now.title.empty()) {
            // A sound file opened by its address.
            const auto path = tab.record.url.substr(0, tab.record.url.find_first_of("?#"));
            now.title = wide(DisplayText(linkprivacy::PercentDecode(path.substr(path.rfind('/') + 1)), 200));
        }
        now.artist = wide(text("artist"));
        if (now.artist.empty()) now.artist = wide(AddressHost(tab.record.url));
        now.next = flag("next");
        now.previous = flag("previous");
        now.seekable = flag("seekable") && duration > 0;
    }
    const auto newPicture = data.find("picture");
    const bool pictured = !secret && newPicture != data.end() && newPicture->is_string();
    if (!fOn || !(now == fShown) || pictured || (secret && fPictureOf != tab.id)) {
        ComPtr<wm::ISystemMediaTransportControlsDisplayUpdater> updater;
        ComPtr<wm::IMusicDisplayProperties> music;
        if (FAILED(fControls->get_DisplayUpdater(&updater))) return;
        if (!fOn) updater->ClearAll();
        updater->put_Type(wm::MediaPlaybackType_Music);
        if (SUCCEEDED(updater->get_MusicProperties(&music))) {
            music->put_Title(HStringReference(now.title.c_str(), UINT32(now.title.size())).Get());
            music->put_Artist(HStringReference(now.artist.c_str(), UINT32(now.artist.size())).Get());
        }
        fPictureOf = tab.id;
        if (secret) picture({});
        else if (pictured) picture(newPicture->get<std::string>());
        fControls->put_IsPlayEnabled(now.play);
        fControls->put_IsPauseEnabled(now.pause);
        fControls->put_IsNextEnabled(now.next);
        fControls->put_IsPreviousEnabled(now.previous);
        fControls->put_PlaybackStatus(now.paused ? wm::MediaPlaybackStatus_Paused : wm::MediaPlaybackStatus_Playing);
        fControls->put_IsEnabled(TRUE);
        updater->Update();
        fShown = now;
        fOn = true;
    }
    timeline(number("time"), duration, now.seekable);
}

// The engine's PNG, which it loaded for the page. Windows fetches nothing.
void SystemMedia::picture(const std::string& dataURL)
{
    ComPtr<wm::ISystemMediaTransportControlsDisplayUpdater> updater;
    if (FAILED(fControls->get_DisplayUpdater(&updater))) return;
    constexpr std::string_view start = "data:image/png;base64,";
    ComPtr<streams::IRandomAccessStreamReference> reference;
    if (dataURL.starts_with(start)) {
        const auto body = std::string_view(dataURL).substr(start.size());
        DWORD size = 0;
        std::vector<BYTE> bytes;
        if (CryptStringToBinaryA(body.data(), DWORD(body.size()), CRYPT_STRING_BASE64, nullptr, &size, nullptr, nullptr)) bytes.resize(size);
        if (size && CryptStringToBinaryA(body.data(), DWORD(body.size()), CRYPT_STRING_BASE64, bytes.data(), &size, nullptr, nullptr)) {
            ComPtr<IStream> memory;
            memory.Attach(SHCreateMemStream(bytes.data(), size));
            ComPtr<streams::IRandomAccessStream> stream;
            ComPtr<streams::IRandomAccessStreamReferenceStatics> make;
            if (memory && SUCCEEDED(CreateRandomAccessStreamOverStream(memory.Get(), BSOS_DEFAULT, IID_PPV_ARGS(&stream)))
                && SUCCEEDED(RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Storage_Streams_RandomAccessStreamReference).Get(), IID_PPV_ARGS(&make))))
                make->CreateFromStream(stream.Get(), &reference);
        }
    }
    updater->put_Thumbnail(reference.Get());
}

void SystemMedia::timeline(double time, double duration, bool seekable)
{
    fDuration = seekable ? duration : 0;
    if (!fTimeline) return;
    ComPtr<IInspectable> made;
    ComPtr<wm::ISystemMediaTransportControlsTimelineProperties> properties;
    if (FAILED(RoActivateInstance(HStringReference(RuntimeClass_Windows_Media_SystemMediaTransportControlsTimelineProperties).Get(), &made)) || FAILED(made.As(&properties))) return;
    auto span = [](double seconds) { return wf::TimeSpan { int64_t(std::max(0., seconds) * 1e7) }; };
    properties->put_StartTime(span(0));
    properties->put_MinSeekTime(span(0));
    properties->put_EndTime(span(fDuration));
    properties->put_MaxSeekTime(span(fDuration));
    properties->put_Position(span(fDuration ? std::min(time, duration) : 0));
    fTimeline->UpdateTimelineProperties(properties.Get());
}

void SystemMedia::hide()
{
    fPictureOf = 0;
    if (fWindow) KillTimer(fWindow, kPoll);
    if (!std::exchange(fOn, false)) return;
    fShown = {};
    ComPtr<wm::ISystemMediaTransportControlsDisplayUpdater> updater;
    if (SUCCEEDED(fControls->get_DisplayUpdater(&updater))) {
        updater->ClearAll();
        updater->Update();
    }
    timeline(0, 0, false);
    fControls->put_PlaybackStatus(wm::MediaPlaybackStatus_Closed);
    fControls->put_IsEnabled(FALSE);
}

void SystemMedia::press(wm::SystemMediaTransportControlsButton button)
{
    auto* tab = tabWithID(fTab);
    if (!tab || !fOn) return;
    const char* command = button == wm::SystemMediaTransportControlsButton_Play ? "play" : button == wm::SystemMediaTransportControlsButton_Pause ? "pause"
        : button == wm::SystemMediaTransportControlsButton_Next ? "next" : button == wm::SystemMediaTransportControlsButton_Previous ? "previous" : nullptr;
    if (!command) return;
    // A paused page in the background may sleep (#692).
    fAwake = GetTickCount64() + 10000;
    tab->window.app.updateFreezing();
    ask(*tab, command);
    if (fWindow) SetTimer(fWindow, kPoll, 700, nullptr); // what came of it
}
}

void systemMediaChanged()
{
    if (!Application::shared) return;
    if (!systemMedia) {
        // Nothing has sounded yet.
        if (std::ranges::none_of(Application::shared->windows, [](const auto& window) {
                return std::ranges::any_of(window->tabs, [](const auto& tab) { return tab->media.heard; });
            })) return;
        systemMedia = std::make_unique<SystemMedia>();
    }
    systemMedia->changed();
}

bool systemMediaAwake(const Tab& tab) { return systemMedia && systemMedia->awake(tab); }
void endSystemMedia() { systemMedia.reset(); }
}
