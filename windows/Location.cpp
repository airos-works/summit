// The location for websites (#942): Windows' location service, asked only
// while a page that the person allowed watches for it.
#include "SiteQuestions.h"
#include "MainThread.h"
#include <WebKit/WKContext.h>
#include <WebKit/WKGeolocationManager.h>
#include <WebKit/WKGeolocationPermissionRequest.h>
#include <WebKit/WKGeolocationPosition.h>
#include <WebKit/WKSecurityOriginRef.h>
#include <ctime>
#include <roapi.h>
#include <shellapi.h>
#include <windows.devices.geolocation.h>
#include <wrl/client.h>
#include <wrl/event.h>
#include <wrl/implements.h>
#include <wrl/wrappers/corewrappers.h>

namespace summit::win {
namespace {
namespace geo = ABI::Windows::Devices::Geolocation;
namespace wf = ABI::Windows::Foundation;
using Microsoft::WRL::Callback;
using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::FtmBase;
using Microsoft::WRL::Implements;
using Microsoft::WRL::RuntimeClassFlags;
using Microsoft::WRL::Wrappers::HStringReference;

template<typename Handler, typename Call> ComPtr<Handler> agile(Call call)
{
    return Callback<Implements<RuntimeClassFlags<ClassicCom>, Handler, FtmBase>>(std::move(call));
}

struct Position {
    double latitude = 0, longitude = 0, accuracy = 0;
    std::optional<double> altitude, altitudeAccuracy, heading, speed;
};

// Main thread only.
WKGeolocationManagerRef manager = nullptr;
ComPtr<geo::IGeolocator> locator;
EventRegistrationToken moved {}, status {};
bool precise = false;
unsigned turn = 0; // what an earlier request brings is old

void failed()
{
    if (manager) WKGeolocationManagerProviderDidFailToDeterminePosition(manager);
}

void report(const Position& at)
{
    const auto position = adopt(WKGeolocationPositionCreate_b(double(std::time(nullptr)), at.latitude, at.longitude, at.accuracy, bool(at.altitude), at.altitude.value_or(0),
        bool(at.altitudeAccuracy), at.altitudeAccuracy.value_or(0), bool(at.heading), at.heading.value_or(0), bool(at.speed), at.speed.value_or(0)));
    if (manager) WKGeolocationManagerProviderDidChangePosition(manager, position.get());
}

std::optional<double> value(wf::IReference<double>* reference)
{
    double number = 0;
    if (!reference || FAILED(reference->get_Value(&number)) || number != number) return std::nullopt;
    return number;
}

std::optional<Position> read(geo::IPositionChangedEventArgs* event)
{
    ComPtr<geo::IGeoposition> position;
    ComPtr<geo::IGeocoordinate> place;
    Position at;
    if (!event || FAILED(event->get_Position(&position)) || !position || FAILED(position->get_Coordinate(&place)) || !place
        || FAILED(place->get_Latitude(&at.latitude)) || FAILED(place->get_Longitude(&at.longitude)) || FAILED(place->get_Accuracy(&at.accuracy))) return std::nullopt;
    ComPtr<wf::IReference<double>> number;
    if (SUCCEEDED(place->get_Altitude(&number))) at.altitude = value(number.Get());
    if (SUCCEEDED(place->get_AltitudeAccuracy(number.ReleaseAndGetAddressOf()))) at.altitudeAccuracy = value(number.Get());
    if (SUCCEEDED(place->get_Heading(number.ReleaseAndGetAddressOf()))) at.heading = value(number.Get());
    if (SUCCEEDED(place->get_Speed(number.ReleaseAndGetAddressOf()))) at.speed = value(number.Get());
    return at;
}

void close()
{
    ++turn;
    if (!locator) return;
    locator->remove_PositionChanged(moved);
    locator->remove_StatusChanged(status);
    locator.Reset();
}

void watch()
{
    close();
    const auto mine = turn;
    ComPtr<IInspectable> made;
    if (FAILED(RoActivateInstance(HStringReference(RuntimeClass_Windows_Devices_Geolocation_Geolocator).Get(), &made)) || FAILED(made.As(&locator))) return failed();
    locator->put_DesiredAccuracy(precise ? geo::PositionAccuracy_High : geo::PositionAccuracy_Default);
    locator->put_ReportInterval(5000);
    using Moved = wf::ITypedEventHandler<geo::Geolocator*, geo::PositionChangedEventArgs*>;
    using Status = wf::ITypedEventHandler<geo::Geolocator*, geo::StatusChangedEventArgs*>;
    const auto there = locator->add_PositionChanged(agile<Moved>([mine](geo::IGeolocator*, geo::IPositionChangedEventArgs* event) {
        if (const auto at = read(event)) onMain([mine, at = *at] { if (mine == turn) report(at); });
        return S_OK;
    }).Get(), &moved);
    locator->add_StatusChanged(agile<Status>([mine](geo::IGeolocator*, geo::IStatusChangedEventArgs* event) {
        geo::PositionStatus now = geo::PositionStatus_Initializing;
        if (event && SUCCEEDED(event->get_Status(&now))
            && (now == geo::PositionStatus_NoData || now == geo::PositionStatus_Disabled || now == geo::PositionStatus_NotAvailable))
            onMain([mine] { if (mine == turn) failed(); });
        return S_OK;
    }).Get(), &status);
    if (FAILED(there)) failed();
}

// Windows may ask the person itself the first time.
void start()
{
    close();
    const auto mine = turn;
    ComPtr<geo::IGeolocatorStatics> statics;
    ComPtr<wf::IAsyncOperation<geo::GeolocationAccessStatus>> access;
    if (FAILED(RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Devices_Geolocation_Geolocator).Get(), IID_PPV_ARGS(&statics)))
        || FAILED(statics->RequestAccessAsync(&access))) return failed();
    using Answered = wf::IAsyncOperationCompletedHandler<geo::GeolocationAccessStatus>;
    const auto registered = access->put_Completed(agile<Answered>([mine](wf::IAsyncOperation<geo::GeolocationAccessStatus>* operation, wf::AsyncStatus) {
        geo::GeolocationAccessStatus answer = geo::GeolocationAccessStatus_Unspecified;
        const bool allowed = SUCCEEDED(operation->GetResults(&answer)) && answer == geo::GeolocationAccessStatus_Allowed;
        onMain([mine, allowed] {
            if (mine != turn) return;
            if (allowed) return watch();
            failed();
            auto* app = Application::shared;
            if (!app) return;
            for (const auto& window : app->windows)
                if (window->hwnd == GetForegroundWindow()) window->showToast(L"Windows doesn’t let Summit know your location. See Windows Settings, Privacy & security, Location.");
        });
        return S_OK;
    }).Get());
    if (FAILED(registered)) failed();
}
}

void Application::startLocation()
{
    manager = WKContextGetGeolocationManager(context.get());
    WKGeolocationProviderV1 provider {};
    provider.base.version = 1;
    provider.startUpdating = [](WKGeolocationManagerRef, const void*) { start(); };
    provider.stopUpdating = [](WKGeolocationManagerRef, const void*) { close(); };
    provider.setEnableHighAccuracy = [](WKGeolocationManagerRef, bool enabled, const void*) {
        if (std::exchange(precise, enabled) != enabled && locator) watch();
    };
    WKGeolocationManagerSetProvider(manager, &provider.base);
}

void endLocation()
{
    close();
    if (manager) WKGeolocationManagerSetProvider(manager, nullptr);
    manager = nullptr;
}

void configureLocation(WKPageUIClientV16& ui)
{
    ui.decidePolicyForGeolocationPermissionRequest = [](WKPageRef, WKFrameRef, WKSecurityOriginRef from, WKGeolocationPermissionRequestRef request, const void* info) {
        auto& tab = *static_cast<Tab*>(const_cast<void*>(info));
        auto& window = tab.window;
        // Never apply the top-level site's answer to a different origin.
        const auto origin = utf8(string(adopt(WKSecurityOriginCopyToString(from)).get()));
        if (origin.empty() || ProtocolOrigin(tab.arrivedURL()) != origin)
            return WKGeolocationPermissionRequestDeny(request);
        // Tor windows never ask: it would say what Tor hides.
        const auto known = siteAnswer(tab, "geolocation", origin);
        if (known && !*known) return WKGeolocationPermissionRequestDeny(request);
        const bool off = !windowsAllows(L"location");
        if (known && !off) return WKGeolocationPermissionRequestAllow(request);
        const auto site = siteInQuestion(origin);
        if (off) {
            // Windows' own settings come first: the page would only get an error.
            WKGeolocationPermissionRequestDeny(request);
            if (!window.onScreen(tab) || window.minimized || !tab.siteDismissed.insert("windows-location").second) return;
            onMain([id = tab.id, site] {
                auto* tab = Application::shared ? Application::shared->findTab(id) : nullptr;
                if (!tab || !IsWindowEnabled(tab->window.hwnd) || !tab->window.onScreen(*tab)
                    || siteInQuestion(ProtocolOrigin(tab->arrivedURL())) != site) return;
                const auto parent = tab->window.hwnd;
                const auto text = site + L" asked to know your location, but Windows privacy settings don’t let desktop apps know it.\n\nOpen Windows Settings to change that?";
                if (MessageBoxW(parent, text.c_str(), L"Summit", MB_YESNO | MB_ICONINFORMATION) == IDYES)
                    ShellExecuteW(parent, L"open", L"ms-settings:privacy-location", nullptr, nullptr, SW_SHOWNORMAL);
            });
            return;
        }
        WKRetain(request);
        askSite(tab.id, { "geolocation", origin, L"Allow " + site + L" to know your location?",
            L"Summit gets it from Windows’ location service, which can use the Wi-Fi networks nearby and your network address.", false, false,
            [held = std::make_shared<Owned<WKGeolocationPermissionRequestRef>>(adopt(request))](bool allowed) {
                if (allowed) WKGeolocationPermissionRequestAllow(held->get());
                else WKGeolocationPermissionRequestDeny(held->get());
            } });
    };
}
}
