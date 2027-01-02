// The containers' own histories in the shared profile (#1318,
// core/ContainerHistory.h). Which history a tab's pages belong to is decided
// here alone.
#include "Containers.h"
#include "SharedProfile.h"
#include <cstdio>

namespace summit {

void SharedProfile::OpenContainerHistories(const std::vector<uint32_t>& containers)
{
    std::lock_guard lock(fMutex);
    fContainerHistories = std::make_unique<ContainerHistories>(fPath.parent_path() / "WebKit" / "Containers", containers, fWritable);
    if (fTrouble) fContainerHistories->OnTrouble(fTrouble);
}

bool SharedProfile::HasOwnHistory(uint32_t container) const
{
    std::lock_guard lock(fMutex);
    return fContainerHistories && fContainerHistories->Has(container);
}

size_t SharedProfile::OwnHistories() const
{
    std::lock_guard lock(fMutex);
    return fContainerHistories ? fContainerHistories->Containers().size() : 0;
}

std::vector<HistorySource> SharedProfile::HistorySources() const
{
    std::vector<HistorySource> sources { { 0, {}, {}, &fProfile.history } };
    if (!fContainerHistories || fContainerHistories->Empty()) return sources;
    for (const auto& container : Containers::Shared().List()) {
        const auto* own = fContainerHistories->Find(container.id);
        if (!own) continue;
        char color[16];
        std::snprintf(color, sizeof(color), "#%06x", unsigned(container.rgb & 0xffffff));
        sources.push_back({ container.id, container.name, color, &own->history });
    }
    return sources;
}

void SharedProfile::ChangeHistory(uint32_t container, const std::function<bool(Profile&)>& function, const BMessenger& sender, bool deferrable)
{
    bool own;
    {
        std::lock_guard lock(fMutex);
        own = fContainerHistories && fContainerHistories->Has(container);
        if (!(own ? fContainerHistories->Change(container, function) : function(fProfile))) return;
        // Also for a container's: menus and pages made from it are made again.
        ++fRevision;
        if (!own && !deferrable) fUnsavedOtherChanges = true;
    }
    if (!own) SaveLater();
    Announce(kHistoryChanged, sender);
}

bool SharedProfile::RemovePage(uint32_t container, const std::string& url, const BMessenger& sender)
{
    bool own;
    {
        std::lock_guard lock(fMutex);
        const auto removal = [&](Profile& records) { return records.RemoveSuggestion(url); };
        own = fContainerHistories && fContainerHistories->Has(container);
        if (!(own ? fContainerHistories->Change(container, removal, true) : removal(fProfile))) return false;
        if (own) ++fRevision;
    }
    if (!own) SaveRemoval();
    Announce(kHistoryChanged, sender);
    return true;
}

void SharedProfile::SaveRemoval()
{
    {
        std::lock_guard lock(fMutex);
        ++fRevision;
        fUnsavedOtherChanges = fRemoval = true;
    }
    SaveSoon();
}

size_t SharedProfile::FormCount() const
{
    std::lock_guard lock(fMutex);
    size_t count = fForms->Count();
    if (fContainerHistories)
        for (const auto container : fContainerHistories->Containers()) count += fContainerHistories->Forms(container)->Count();
    return count;
}

void SharedProfile::ClearForms(int64_t since, std::optional<uint32_t> container)
{
    std::lock_guard lock(fMutex);
    if (!container.value_or(0)) fForms->Clear(since);
    if (fContainerHistories && container != 0u) fContainerHistories->Clear(nullptr, container, since);
}

void SharedProfile::FlushForms()
{
    std::lock_guard lock(fMutex);
    fForms->Flush();
    if (fContainerHistories)
        for (const auto container : fContainerHistories->Containers()) fContainerHistories->Forms(container)->Flush();
}

// With fMutex held; the caller saves.
void SharedProfile::ClearOwn(const std::function<void(Profile&)>& removal, std::optional<uint32_t> container)
{
    if (fContainerHistories) fContainerHistories->Clear(removal, container);
}

void SharedProfile::ClearOwnHistory(uint32_t container, int64_t since, const BMessenger& sender)
{
    if (!container) return;
    {
        std::lock_guard lock(fMutex);
        ClearOwn([since](Profile& records) {
            if (since > 0) records.ForgetVisitsSince(since);
            else records.ClearHistory();
        }, container);
        ++fRevision;
    }
    std::string error;
    Save(error); // told by OnTrouble, and tried again
    RemoveHistoryPages();
    Announce(kHistoryChanged | kOwnHistoryCleared, sender);
}

std::string SharedProfile::GiveOwnHistory(uint32_t container)
{
    const auto info = Containers::Shared().Find(container);
    if (!info || info->temporary) return "it is a temporary container";
    {
        std::lock_guard lock(fMutex);
        if (!fContainerHistories) return "the containers are not ready";
        if (auto error = fContainerHistories->TurnOn(container); !error.empty()) return error;
        ++fRevision;
    }
    Announce(kHistoryChanged, BMessenger());
    return {};
}

std::string SharedProfile::EndOwnHistory(uint32_t container, bool merge)
{
    if (!HasOwnHistory(container)) return {};
    if (merge) {
        // On the disk before the container's own goes.
        std::vector<PageRecord> history;
        std::vector<TypedRedirect> redirects;
        {
            std::lock_guard lock(fMutex);
            history = fProfile.history;
            redirects = fProfile.typedRedirects;
            if (!fContainerHistories->Merge(container, fProfile, fForms.get()))
                return "could not merge the form history. The container still has its own history.";
            ++fRevision;
            fUnsavedOtherChanges = true;
        }
        std::string error;
        if (!Write(error)) {
            std::lock_guard lock(fMutex);
            fProfile.history = std::move(history);
            fProfile.typedRedirects = std::move(redirects);
            ++fRevision;
            return error;
        }
        fForms->Flush();
    }
    std::string error;
    {
        std::lock_guard lock(fMutex);
        error = fContainerHistories->TurnOff(container);
        ++fRevision;
    }
    Announce(kHistoryChanged | kOwnHistoryCleared, BMessenger());
    return error;
}

void SharedProfile::ForgetContainerHistory(uint32_t container)
{
    {
        std::lock_guard lock(fMutex);
        if (!fContainerHistories || !fContainerHistories->Has(container)) return;
        fContainerHistories->Removed(container);
        ++fRevision;
    }
    Announce(kHistoryChanged | kOwnHistoryCleared, BMessenger());
}

static std::string Count(size_t count, const char* one, const char* many)
{
    return std::to_string(count) + " " + (count == 1 ? one : many);
}

std::string SharedProfile::OwnHistoryText(uint32_t container) const
{
    const auto shared = std::string("\n") + kOwnHistoryShared;
    std::lock_guard lock(fMutex);
    const auto* own = fContainerHistories ? fContainerHistories->Find(container) : nullptr;
    if (!own)
        return "The pages visited here, their suggestions and what is typed into forms are kept apart. Begins empty." + shared;
    return Count(own->history.size(), "page", "pages") + ", kept apart from the shared history." + shared;
}

std::string SharedProfile::EndOwnHistoryText(uint32_t container) const
{
    const auto status = fSync ? fSync->GetStatus() : sync::Status();
    std::lock_guard lock(fMutex);
    const auto* own = fContainerHistories ? fContainerHistories->Find(container) : nullptr;
    if (!own) return {};
    const auto pages = own->history.size(), values = fContainerHistories->Forms(container)->Count();
    if (!pages && !values) return {};
    std::string text = "It has " + (pages ? Count(pages, "page", "pages") : std::string());
    if (values) text += (pages ? " and " : "") + Count(values, "value", "values") + " typed into forms";
    text += ". Add them to the shared history, which every tab without a history of its own uses, or delete them.";
    if (pages + fProfile.history.size() > 2000) text += " The shared history keeps the 2000 pages visited last.";
    if (!status.connected) return text;
    const bool pagesGo = pages && (status.categories & sync::History), valuesGo = values && (status.categories & sync::Forms);
    if (status.locked) // What is synced is not known then.
        text += " If they are synced, what you add goes to your other devices too.";
    else if (pagesGo || valuesGo)
        text += std::string(pagesGo && valuesGo ? " What" : pagesGo ? " The pages" : " The values") + " you add "
            + (pagesGo != valuesGo ? "go" : "goes") + " to your other devices by sync.";
    return text;
}

std::string SharedProfile::DeleteContainerText(uint32_t container) const
{
    return summit::DeleteContainerText(HasOwnHistory(container));
}

std::string SharedProfile::ClearsHistoriesText() const
{
    std::lock_guard lock(fMutex);
    const auto sources = HistorySources();
    if (sources.size() < 2) return {};
    if (sources.size() == 2) return "Both histories are cleared: the shared one and that of the container “" + sources[1].name + "”.";
    return "All " + std::to_string(sources.size()) + " histories are cleared: the shared one and those of "
        + std::to_string(sources.size() - 1) + " containers.";
}

std::vector<std::pair<std::optional<uint32_t>, std::string>> SharedProfile::ClearHistoryChoices() const
{
    std::vector<std::pair<std::optional<uint32_t>, std::string>> choices;
    std::lock_guard lock(fMutex);
    const auto sources = HistorySources();
    if (sources.size() < 2) return choices;
    choices.emplace_back(std::nullopt, "All " + std::to_string(sources.size()) + " histories");
    for (const auto& source : sources)
        choices.emplace_back(source.container, source.container ? "Only " + source.name : std::string("Only shared history"));
    return choices;
}

} // namespace summit
