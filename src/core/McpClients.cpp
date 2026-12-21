#include "McpClients.h"
#include <chrono>
#include <random>

namespace summit::mcp {
namespace {
thread_local Caller tCaller;
}

const Caller& CurrentCaller()
{
    return tCaller;
}

void SetCurrentCaller(Caller caller)
{
    tCaller = std::move(caller);
}

bool LocalAddress(const std::string& address)
{
    return address.starts_with("127.") || address == "::1" || address == "localhost" || address.empty();
}

int64_t SteadySeconds()
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

const char* ApprovalName(Approval approval)
{
    switch (approval) {
    case Approval::None: return "none";
    case Approval::Once: return "once";
    case Approval::ThirtyMinutes: return "30 minutes";
    case Approval::Always: return "always";
    case Approval::Denied: return "denied";
    }
    return "none";
}

Clients& Clients::Shared()
{
    static Clients clients;
    return clients;
}

std::string Clients::ClientKey(const Caller& caller)
{
    return (caller.client.empty() ? std::string("client") : caller.client) + "@" + caller.address;
}

std::string Clients::Begin(const std::string& client, const std::string& address, int64_t now)
{
    std::string id;
    {
        std::lock_guard lock(fLock);
        static std::random_device device;
        std::uniform_int_distribution<uint64_t> random;
        id = "summit-" + std::to_string(fNext++) + "-" + std::to_string(random(device) % 1000000000ULL);
        Session& session = fSessions[id];
        session.caller = {id, client.substr(0, 80), address};
        session.started = session.lastSeen = now;
    }
    Changed();
    return id;
}

void Clients::End(const std::string& id, bool stopped)
{
    std::vector<std::string> tabs;
    std::function<void(const std::vector<std::string>&)> ended;
    {
        std::lock_guard lock(fLock);
        ended = fEnded;
        auto it = fSessions.find(id);
        if (it == fSessions.end()) return;
        for (const auto& [tab, lean] : it->second.agentTabs) tabs.push_back(tab);
        fToolUse.erase(id);
        if (stopped) {
            // Stop: the client must be approved again, whatever it had.
            fAllowedUntil.erase(ClientKey(it->second.caller));
            it->second.approval = Approval::Denied;
            it->second.acted.clear();
            it->second.agentTabs.clear();
        } else fSessions.erase(it);
    }
    if (ended && !tabs.empty()) ended(tabs);
    Changed();
}

bool Clients::Exists(const std::string& id) const
{
    std::lock_guard lock(fLock);
    return fSessions.contains(id);
}

std::optional<Caller> Clients::Find(const std::string& id) const
{
    std::lock_guard lock(fLock);
    auto it = fSessions.find(id);
    if (it == fSessions.end()) return std::nullopt;
    return it->second.caller;
}

bool Clients::Touch(const std::string& id, int64_t now)
{
    std::lock_guard lock(fLock);
    auto it = fSessions.find(id);
    if (it == fSessions.end()) return false;
    it->second.lastSeen = now;
    return true;
}

void Clients::Expire(int64_t now)
{
    std::vector<std::string> idle;
    {
        std::lock_guard lock(fLock);
        for (const auto& [id, session] : fSessions)
            if (now - session.lastSeen >= kIdleSeconds) idle.push_back(id);
    }
    for (const auto& id : idle) End(id);
}

bool Clients::NeedsApproval(const std::string& id, bool askLocal, int64_t now) const
{
    std::lock_guard lock(fLock);
    auto it = fSessions.find(id);
    if (it == fSessions.end()) return false;
    const Session& session = it->second;
    if (session.approval == Approval::Once || session.approval == Approval::ThirtyMinutes || session.approval == Approval::Always)
        return false;
    if (session.approval == Approval::Denied) return true;
    const std::string key = ClientKey(session.caller);
    if (fAlways.contains(key)) return false;
    if (auto until = fAllowedUntil.find(key); until != fAllowedUntil.end() && now < until->second) return false;
    return askLocal || !LocalAddress(session.caller.address);
}

void Clients::Approve(const std::string& id, Approval approval, int64_t now)
{
    {
        std::lock_guard lock(fLock);
        auto it = fSessions.find(id);
        if (it == fSessions.end()) return;
        it->second.approval = approval;
        const std::string key = ClientKey(it->second.caller);
        if (approval == Approval::ThirtyMinutes) fAllowedUntil[key] = now + kApprovalSeconds;
        if (approval == Approval::Always) fAlways.insert(key);
    }
    Changed();
}

bool Clients::Denied(const std::string& id) const
{
    std::lock_guard lock(fLock);
    auto it = fSessions.find(id);
    return it != fSessions.end() && it->second.approval == Approval::Denied;
}

void Clients::SetAlwaysApproved(std::set<std::string> keys)
{
    std::lock_guard lock(fLock);
    fAlways = std::move(keys);
}

std::set<std::string> Clients::AlwaysApproved() const
{
    std::lock_guard lock(fLock);
    return fAlways;
}

void Clients::Acted(const std::string& id, const std::string& tab, int64_t now)
{
    bool fresh = false;
    {
        std::lock_guard lock(fLock);
        auto it = fSessions.find(id);
        if (it == fSessions.end() || tab.empty()) return;
        auto& last = it->second.acted[tab];
        fresh = now - last >= kDrivingSeconds;
        last = now;
    }
    if (fresh) Changed();
}

std::vector<Clients::Driving> Clients::DrivenTabs(int64_t now) const
{
    std::lock_guard lock(fLock);
    std::vector<Driving> driven;
    for (const auto& [id, session] : fSessions)
        for (const auto& [tab, when] : session.acted)
            if (now - when < kDrivingSeconds) driven.push_back({id, session.caller.client, tab, when});
    return driven;
}

void Clients::ToolStarted(const Caller& caller, int64_t now)
{
    bool fresh = false;
    {
        std::lock_guard lock(fLock);
        // Stopped or ended since the request came in.
        if (!caller.session.empty()) {
            auto it = fSessions.find(caller.session);
            if (it == fSessions.end() || it->second.approval == Approval::Denied) return;
        }
        const Activity before = ActiveLocked(now);
        ToolUse& use = fToolUse[caller.session];
        use.client = caller.client;
        use.last = now;
        ++use.running;
        fresh = !before || before.client != caller.client;
    }
    if (fresh) Changed();
}

void Clients::ToolFinished(const std::string& session, int64_t now)
{
    std::lock_guard lock(fLock);
    auto it = fToolUse.find(session);
    if (it == fToolUse.end()) return;
    if (it->second.running > 0) --it->second.running;
    it->second.last = now;
}

Clients::Activity Clients::ActiveLocked(int64_t now) const
{
    Activity activity;
    for (const auto& [session, use] : fToolUse) {
        const int64_t seconds = use.running ? kDrivingSeconds : kDrivingSeconds - (now - use.last);
        if (seconds > activity.seconds) activity = {seconds, use.client};
    }
    return activity;
}

Clients::Activity Clients::Active(int64_t now) const
{
    std::lock_guard lock(fLock);
    return ActiveLocked(now);
}

void Clients::AddAgentTab(const std::string& id, const std::string& tab, bool lean)
{
    {
        std::lock_guard lock(fLock);
        auto it = fSessions.find(id);
        if (it == fSessions.end()) return;
        it->second.agentTabs[tab] = lean;
    }
    Changed();
}

bool Clients::AgentTab(const std::string& tab, std::string* id, bool* lean) const
{
    std::lock_guard lock(fLock);
    for (const auto& [sessionID, session] : fSessions)
        if (auto it = session.agentTabs.find(tab); it != session.agentTabs.end()) {
            if (id) *id = sessionID;
            if (lean) *lean = it->second;
            return true;
        }
    return false;
}

std::vector<std::string> Clients::AgentTabs(const std::string& id) const
{
    std::lock_guard lock(fLock);
    std::vector<std::string> tabs;
    if (auto it = fSessions.find(id); it != fSessions.end())
        for (const auto& [tab, lean] : it->second.agentTabs) tabs.push_back(tab);
    return tabs;
}

int Clients::StopTab(const std::string& tab, int64_t now)
{
    std::vector<std::string> sessions;
    {
        std::lock_guard lock(fLock);
        for (const auto& [id, session] : fSessions) {
            if (session.approval == Approval::Denied) continue;
            const auto acted = session.acted.find(tab);
            if ((acted != session.acted.end() && now - acted->second < kDrivingSeconds) || session.agentTabs.contains(tab))
                sessions.push_back(id);
        }
    }
    for (const auto& id : sessions) End(id, true);
    return int(sessions.size());
}

void Clients::SetListeners(std::function<void()> changed, std::function<void(const std::vector<std::string>&)> ended)
{
    std::lock_guard lock(fLock);
    fChanged = std::move(changed);
    fEnded = std::move(ended);
}

void Clients::Reset()
{
    std::lock_guard lock(fLock);
    fSessions.clear();
    fAllowedUntil.clear();
    fToolUse.clear();
}

void Clients::Changed()
{
    std::function<void()> changed;
    {
        std::lock_guard lock(fLock);
        changed = fChanged;
    }
    if (changed) changed();
}
}
