#include "Containers.h"
#include "Messages.h"
#include "core/Pins.h"
#include <WebKit/WebKitContext.h>
#include <OS.h>
#include <cstdio>
#include <cstring>

namespace summit {
Containers& Containers::Shared()
{
    static Containers containers;
    return containers;
}
void Containers::Sync(const std::shared_ptr<BWebKitContext>& profile)
{
    std::vector<BWebKitContainer> engine;
    std::vector<ContainerInfo> list;
    std::map<uint32, std::shared_ptr<BWebKitContext>> contexts;
    {
        std::lock_guard lock(fLock);
        contexts = fContexts;
    }
    const bool read = profile && profile->GetContainers(engine) == B_OK;
    if (read) {
        std::map<uint32, std::shared_ptr<BWebKitContext>> kept;
        std::set<uint32> temporary;
        {
            std::lock_guard lock(fLock);
            temporary = fTemporary;
        }
        for (const auto& container : engine) {
            list.push_back({container.identifier, container.name, container.color, container.icon, container.rgb,
                temporary.count(container.identifier) > 0});
            auto found = contexts.find(container.identifier);
            if (found != contexts.end()) { kept.insert(*found); continue; }
            // Its store and directories are made now, on this thread, so a
            // window can open a tab in it at once.
            auto context = std::make_shared<BWebKitContext>(profile, container.identifier);
            if (context->InitCheck() == B_OK) {
                if (fConfigure) fConfigure(*context, container.identifier);
                kept.emplace(container.identifier, std::move(context));
            }
            else std::fprintf(stderr, "Summit: container %u is not available: %s\n", unsigned(container.identifier),
                std::strerror(context->InitCheck()));
        }
        contexts = std::move(kept);
    } else contexts.clear();
    std::lock_guard lock(fLock);
    // Contexts of removed containers go when their last tab closes.
    if (profile) {
        const auto before = LastingNames();
        fNames.clear();
        for (const auto& container : list) fNames[container.id] = container.name;
        if (read) NoteContainerNames(fEarlierNames, before, LastingNames());
    }
    fList = std::move(list);
    fContexts = std::move(contexts);
}
std::map<uint32_t, std::string> Containers::LastingNames() const
{
    std::map<uint32_t, std::string> names;
    for (const auto& [id, name] : fNames) if (!fTemporary.contains(id)) names[id] = name;
    return names;
}
void Containers::SetEarlierNames(std::map<std::string, uint32_t> names)
{
    std::lock_guard lock(fLock);
    fEarlierNames = std::move(names);
}
std::map<std::string, uint32_t> Containers::EarlierNames() const
{
    std::lock_guard lock(fLock);
    return fEarlierNames;
}
std::shared_ptr<BWebKitContext> Containers::Context(uint32 id) const
{
    std::lock_guard lock(fLock);
    auto found = fContexts.find(id);
    return found == fContexts.end() ? nullptr : found->second;
}
std::vector<ContainerInfo> Containers::List() const
{
    std::lock_guard lock(fLock);
    return fList;
}
std::vector<std::shared_ptr<BWebKitContext>> Containers::Contexts() const
{
    std::lock_guard lock(fLock);
    std::vector<std::shared_ptr<BWebKitContext>> result;
    for (const auto& [id, context] : fContexts) result.push_back(context);
    return result;
}
void StoreRequests::Issue(uint64 key, const std::shared_ptr<BWebKitContext>& profile,
    const std::function<void(BWebKitContext&, uint64)>& issue)
{
    auto request = std::make_shared<Request>();
    request->key = key;
    std::vector<std::shared_ptr<BWebKitContext>> stores { profile };
    // A private profile has no containers.
    if (profile && !profile->IsPrivate())
        for (auto& context : Containers::Shared().Contexts()) stores.push_back(context);
    request->remaining = int(stores.size());
    // Registered before any store can answer.
    std::vector<uint64> identifiers;
    for (size_t i = 0; i < stores.size(); ++i) {
        identifiers.push_back(++fNext);
        fPending[fNext] = request;
    }
    for (size_t i = 0; i < stores.size(); ++i) issue(*stores[i], identifiers[i]);
}
std::optional<StoreRequests::Request> StoreRequests::Reply(const BMessage& message)
{
    auto found = fPending.find(message.GetUInt64("identifier", 0));
    if (found == fPending.end()) return std::nullopt;
    auto request = found->second;
    fPending.erase(found);
    if (const char* error = nullptr; request->error.empty() && message.FindString("error", &error) == B_OK) request->error = error;
    const char* site = nullptr;
    for (int32 i = 0; message.FindString("site", i, &site) == B_OK; ++i)
        request->sizes[site] += message.GetUInt64("size", i, 0);
    for (int32 i = 0; message.FindString("cookieDomain", i, &site) == B_OK; ++i)
        request->cookies.emplace_back(site, message.GetInt64("cookieDate", i, 0));
    if (--request->remaining > 0) return std::nullopt;
    return *request;
}
void Containers::SetTemporary(const std::set<uint32>& temporary, const BMessenger& application)
{
    std::lock_guard lock(fLock);
    fTemporary = temporary;
    fApplication = application;
    for (auto& info : fList) info.temporary = temporary.count(info.id) > 0;
}
bool Containers::IsTemporary(uint32 id) const
{
    std::lock_guard lock(fLock);
    return fTemporary.count(id) > 0;
}
void Containers::SetHeld(uint64 holder, std::set<uint32> held)
{
    BMessenger application;
    {
        std::lock_guard lock(fLock);
        auto& entry = fHeld[holder];
        if (entry == held) return;
        // Did a temporary container lose this holder?
        bool lost = false;
        for (auto id : entry) if (!held.count(id) && fTemporary.count(id)) lost = true;
        if (held.empty()) fHeld.erase(holder);
        else entry = std::move(held);
        if (!lost) return;
        application = fApplication;
    }
    if (application.IsValid()) application.SendMessage(kTemporaryContainersCheck);
}
std::vector<std::set<uint32>> Containers::Held() const
{
    std::lock_guard lock(fLock);
    std::vector<std::set<uint32>> held;
    for (const auto& [holder, set] : fHeld) held.push_back(set);
    return held;
}
void Containers::SetRules(std::vector<ContainerRule> rules)
{
    std::lock_guard lock(fLock);
    fRules = std::move(rules);
}
std::vector<ContainerRule> Containers::Rules() const
{
    std::lock_guard lock(fLock);
    return fRules;
}
void Containers::MarkRouted(const BMessenger& view)
{
    std::lock_guard lock(fLock);
    fRouted[view] = false;
}
bool Containers::RoutedNavigation(const BMessenger& view, bool userStarted, bool redirect)
{
    std::lock_guard lock(fLock);
    auto found = fRouted.find(view);
    if (found == fRouted.end()) return false;
    if (!found->second) {
        found->second = true;
        return true;
    }
    if (userStarted && !redirect) {
        fRouted.erase(found);
        return false;
    }
    return true;
}
void Containers::NoteView(const BMessenger& view, uint32 container)
{
    std::lock_guard lock(fLock);
    if (container) fViews[view] = container;
    else fViews.erase(view);
}
uint32 Containers::ContainerOf(const BMessenger& view) const
{
    std::lock_guard lock(fLock);
    const auto found = fViews.find(view);
    return found == fViews.end() ? 0 : found->second;
}
void Containers::ForgetRouted(const BMessenger& view)
{
    std::lock_guard lock(fLock);
    fRouted.erase(view);
    fLastRoute.erase(view);
}
bool Containers::AllowRoute(const BMessenger& view, bool userStarted)
{
    constexpr bigtime_t kPause = 10 * 1000000LL;
    std::lock_guard lock(fLock);
    const bigtime_t now = system_time();
    auto& last = fLastRoute[view];
    if (!userStarted && last && now - last < kPause) return false;
    last = now;
    return true;
}
std::optional<ContainerInfo> Containers::Find(uint32 id) const
{
    std::lock_guard lock(fLock);
    for (const auto& container : fList) if (container.id == id) return container;
    return std::nullopt;
}
uint32 ContainerNumberOf(const std::string& name)
{
    auto& containers = Containers::Shared();
    std::lock_guard lock(containers.fLock);
    return ContainerNamed(name, containers.LastingNames(), containers.fEarlierNames);
}
std::string ContainerNameOf(uint32 id)
{
    auto& containers = Containers::Shared();
    std::lock_guard lock(containers.fLock);
    const auto found = containers.fNames.find(id);
    return found == containers.fNames.end() || containers.fTemporary.contains(id) ? std::string() : found->second;
}
} // namespace summit
