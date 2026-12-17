#include "Vpn.h"
#if SUMMIT_MODERN_WEBKIT
#include <Application.h>
#include <Entry.h>
#include <MessageRunner.h>
#include <Roster.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <strings.h>

namespace summit {
namespace {
// The Proton VPN app's tray protocol (its src/ui/Messages.h).
constexpr uint32 kGetTrayState = 'gtry', kTrayState = 'tray', kQuickConnect = 'qcon', kDisconnect = 'dcon',
    kConnectCode = 'ccod', kShowWindow = 'show';
constexpr uint32 kPoll = 'vpol';
// How often the app is asked: a change made in the app (or the Deskbar, or
// proton-vpn-cli) shows within this; half a second while it connects.
constexpr bigtime_t kIdleInterval = 3000000, kBusyInterval = 500000;
// The country list changes with the plan and the server list: asked again
// at most every ten minutes, and when the menu opens.
constexpr bigtime_t kCountriesInterval = 600000000;
}

std::string VpnCountryName(const VpnState& state, const std::string& code)
{
    for (const auto& [known, name] : state.countries)
        if (known == code && !name.empty()) return name;
    return code;
}

std::string VpnSummary(const VpnState& state)
{
    if (!state.installed) return "Proton VPN is not installed";
    if (!state.running) return "Proton VPN is not running";
    if (!state.answered) return "Proton VPN";
    if (!state.loggedIn) return "Proton VPN: not signed in";
    std::string where = state.exitCountry.empty() ? state.server : VpnCountryName(state, state.exitCountry);
    if (!state.server.empty() && where != state.server) where += " (" + state.server + ")";
    switch (state.connection) {
    case VpnState::Connected: return where.empty() ? "Connected" : "Connected to " + where;
    case VpnState::Connecting: return state.reconnecting ? "Reconnecting…" : where.empty() ? "Connecting…" : "Connecting to " + where + "…";
    case VpnState::Disconnecting: return "Disconnecting…";
    case VpnState::Error: return "Proton VPN could not connect";
    case VpnState::Disconnected: break;
    }
    return "Not connected";
}

VpnService& VpnService::Default()
{
    static VpnService* service = [] {
        auto* created = new VpnService;
        created->Run();
        return created;
    }();
    return *service;
}

VpnService::VpnService() : BLooper("vpn", B_LOW_PRIORITY)
{
}

void VpnService::AddListener(const BMessenger& listener)
{
    BMessage add('vpad');
    add.AddMessenger("listener", listener);
    PostMessage(&add);
}

void VpnService::RemoveListener(const BMessenger& listener)
{
    BMessage remove('vprm');
    remove.AddMessenger("listener", listener);
    PostMessage(&remove);
}

VpnState VpnService::State() const
{
    std::lock_guard lock(fLock);
    return fState;
}

void VpnService::Refresh(bool countries)
{
    BMessage poll(kPoll);
    poll.AddBool("countries", countries);
    PostMessage(&poll);
}

void VpnService::Send(uint32 what, const char* code)
{
    BMessage command(what);
    if (code) command.AddString("code", code);
    BMessenger app(kAppSignature);
    if (app.IsValid()) app.SendMessage(&command, static_cast<BHandler*>(nullptr), 1000000);
}

void VpnService::Connect(const std::string& code)
{
    if (be_roster->IsRunning(kAppSignature)) {
        if (code.empty()) Send(kQuickConnect);
        else Send(kConnectCode, code.c_str());
    } else {
        // The app connects once it has loaded its session (its argv).
        const std::string target = code.empty() ? "FASTEST" : code;
        const char* argv[] = { "--connect", target.c_str() };
        status_t status = be_roster->Launch(kAppSignature, 2, const_cast<char**>(argv));
        if (status != B_OK && status != B_ALREADY_RUNNING)
            std::fprintf(stderr, "Summit: cannot start Proton VPN (%s)\n", strerror(status));
    }
    Refresh();
}

void VpnService::Disconnect()
{
    Send(kDisconnect);
    Refresh();
}

void VpnService::ShowApp()
{
    if (be_roster->IsRunning(kAppSignature)) Send(kShowWindow);
    else be_roster->Launch(kAppSignature);
}

void VpnService::Poll(bool countries)
{
    VpnState next = State();
    entry_ref ref;
    next.installed = be_roster->FindApp(kAppSignature, &ref) == B_OK;
    next.running = next.installed && be_roster->IsRunning(kAppSignature);
    if (!next.running) {
        // Nothing is known of a VPN the app does not run.
        VpnState idle;
        idle.installed = next.installed;
        idle.countries = std::move(next.countries);
        idle.countryChoice = next.countryChoice;
        SetState(std::move(idle));
        return;
    }
    if (!countries && system_time() - fCountriesAt > kCountriesInterval) countries = true;
    BMessage request(kGetTrayState);
    if (countries) request.AddBool("countries", true);
    // The reply comes to this looper (kTrayState); the app answers at once.
    BMessenger app(kAppSignature);
    if (app.SendMessage(&request, BMessenger(this), 500000) == B_OK && countries) fCountriesAt = system_time();
    {
        std::lock_guard lock(fLock);
        fState.installed = next.installed;
        fState.running = next.running;
    }
}

void VpnService::Answered(const BMessage& reply)
{
    VpnState next = State();
    next.installed = next.running = next.answered = true;
    next.connection = static_cast<VpnState::Connection>(std::clamp<int32>(reply.GetInt32("state", 0), 0, 4));
    next.reconnecting = reply.GetBool("reconnecting", false);
    next.loggedIn = reply.GetBool("logged_in", false);
    next.server = reply.GetString("server", "");
    next.exitCountry = reply.GetString("exit_country", "");
    next.city = reply.GetString("city", "");
    next.address = reply.GetString("exit_ip", "");
    next.countryChoice = reply.GetBool("country_choice", false);
    if (reply.HasString("country") || reply.GetBool("countries", false)) {
        next.countries.clear();
        const char* code = nullptr;
        for (int32 i = 0; reply.FindString("country", i, &code) == B_OK; ++i)
            next.countries.emplace_back(code, reply.GetString("country_name", i, code));
    }
    if (!next.loggedIn) next.countries.clear();
    SetState(std::move(next));
}

void VpnService::SetState(VpnState&& next)
{
    bool changed, exitChanged;
    {
        std::lock_guard lock(fLock);
        const VpnState& was = fState;
        changed = was.installed != next.installed || was.running != next.running || was.answered != next.answered
            || was.loggedIn != next.loggedIn || was.connection != next.connection || was.reconnecting != next.reconnecting
            || was.server != next.server || was.exitCountry != next.exitCountry || was.city != next.city || was.address != next.address
            || was.countryChoice != next.countryChoice || was.countries != next.countries;
        // Up, down, or up elsewhere: not the first answer, which only says
        // how things were when Summit started.
        exitChanged = was.answered && next.answered
            && (was.Up() != next.Up() || (next.Up() && was.server != next.server));
        if (was.Up() && !next.running) exitChanged = true; // the app quit while connected
        fState = std::move(next);
    }
    if (changed) {
        BMessage notice(kVpnChanged);
        notice.AddBool("exit_changed", exitChanged);
        for (auto& listener : fListeners) listener.SendMessage(&notice);
    }
    Schedule();
}

void VpnService::Schedule()
{
    const VpnState state = State();
    // The app is asked only while it runs: its start and end come from the
    // roster (B_SOME_APP_LAUNCHED, B_SOME_APP_QUIT). Without the app, the
    // check every 3 s woke this thread and the registrar for nothing (#621).
    if (!fListeners.empty() && !fWatchingRoster)
        fWatchingRoster = be_roster->StartWatching(BMessenger(this), B_REQUEST_LAUNCHED | B_REQUEST_QUIT) == B_OK;
    const bigtime_t interval = fListeners.empty() || (!state.running && fWatchingRoster) ? 0
        : state.Busy() || (state.running && !state.answered) ? kBusyInterval : kIdleInterval;
    if (interval == fPollInterval) return;
    fPollInterval = interval;
    fPoll.reset();
    if (interval) fPoll = std::make_unique<BMessageRunner>(BMessenger(this), BMessage(kPoll), interval);
}

void VpnService::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kPoll: Poll(message->GetBool("countries", false)); break;
    case kTrayState: Answered(*message); break;
    case B_SOME_APP_LAUNCHED:
    case B_SOME_APP_QUIT:
        if (!fListeners.empty() && !strcasecmp(message->GetString("be:signature", ""), kAppSignature)) Poll(false);
        break;
    case 'vpad': {
        BMessenger listener;
        if (message->FindMessenger("listener", &listener) == B_OK) {
            fListeners.push_back(listener);
            BMessage notice(kVpnChanged);
            listener.SendMessage(&notice);
            if (fListeners.size() == 1) Poll(false);
            Schedule();
        }
        break;
    }
    case 'vprm': {
        BMessenger listener;
        if (message->FindMessenger("listener", &listener) == B_OK)
            std::erase(fListeners, listener);
        std::erase_if(fListeners, [](const BMessenger& known) { return !known.IsValid(); });
        Schedule();
        break;
    }
    default: BLooper::MessageReceived(message);
    }
}

} // namespace summit
#endif
