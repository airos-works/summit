// Summit for Linux: containers with a history of their own (#1318,
// core/ContainerHistory.h). Which history a tab's pages belong to is decided
// here alone.
#include "Browser.h"

#include "AutoFill.h"
#include "core/ContainerHistory.h"

#include <algorithm>

namespace summit::desktop {

void Browser::openContainerHistories()
{
    std::vector<uint32_t> containers;
    for (const auto& container : fContainers)
        if (!isTemporaryContainer(container.id))
            containers.push_back(container.id);
    fContainerHistories = std::make_unique<summit::ContainerHistories>(fDataDir / "containers", containers, fProfileWritable);
    fContainerHistories->OnTrouble([](const std::string& reason) {
        g_idle_add_once([](gpointer data) {
            std::unique_ptr<std::string> reason(static_cast<std::string*>(data));
            Browser::shared().savingTrouble(*reason);
        }, new std::string(reason));
    });
}

const summit::Profile& Browser::historyOf(const Tab* tab) const
{
    const auto* own = tab && !tab->fPrivate && fContainerHistories ? fContainerHistories->Find(tab->fContainer) : nullptr;
    return own ? *own : fProfile;
}

bool Browser::changeHistory(const Tab& tab, const std::function<bool(summit::Profile&)>& change)
{
    if (tab.unrecorded())
        return false;
    if (fContainerHistories && fContainerHistories->Has(tab.fContainer))
        return fContainerHistories->Change(tab.fContainer, change);
    if (!change(fProfile))
        return false;
    saveSoon();
    return true;
}

bool Browser::removePage(const Tab& tab, const std::string& url)
{
    const auto removal = [url](summit::Profile& records) { return records.RemoveSuggestion(url); };
    if (tab.unrecorded())
        return false;
    if (fContainerHistories && fContainerHistories->Has(tab.fContainer))
        return fContainerHistories->Change(tab.fContainer, removal, true);
    if (!removal(fProfile))
        return false;
    saveProfile(true);
    return true;
}

summit::FormHistory& Browser::formHistoryOf(const Tab& tab)
{
    auto* own = !tab.fPrivate && fContainerHistories ? fContainerHistories->Forms(tab.fContainer) : nullptr;
    return own ? *own : fAutoFill->formHistory();
}

size_t Browser::formHistoryCount() const
{
    size_t count = fAutoFill->formHistory().Count();
    for (const auto container : fContainerHistories->Containers())
        count += fContainerHistories->Forms(container)->Count();
    return count;
}

void Browser::clearFormHistory(int64_t since, std::optional<uint32_t> container)
{
    if (!container.value_or(0))
        fAutoFill->formHistory().Clear(since);
    if (container != 0u)
        fContainerHistories->Clear(nullptr, container, since);
}

void Browser::flushFormHistory()
{
    if (fAutoFill)
        fAutoFill->formHistory().Flush();
    if (fContainerHistories)
        for (const auto container : fContainerHistories->Containers())
            fContainerHistories->Forms(container)->Flush();
}

bool Browser::hasOwnHistory(uint32_t container) const
{
    return fContainerHistories && fContainerHistories->Has(container);
}

std::vector<summit::HistorySource> Browser::historySources() const
{
    std::vector<summit::HistorySource> sources { { 0, { }, { }, &fProfile.history } };
    for (const auto& container : fContainers)
        if (hasOwnHistory(container.id))
            sources.push_back({ container.id, container.name, containerColorCode(container.color), &fContainerHistories->Find(container.id)->history });
    return sources;
}

std::string Browser::giveOwnHistory(uint32_t container)
{
    if (!findContainer(container) || isTemporaryContainer(container))
        return "it is a temporary container";
    return fContainerHistories->TurnOn(container);
}

std::string Browser::endOwnHistory(uint32_t container, bool merge)
{
    if (!hasOwnHistory(container))
        return { };
    if (merge) {
        // On the disk before the container's own goes.
        const auto history = fProfile.history;
        const auto redirects = fProfile.typedRedirects;
        if (!fContainerHistories->Merge(container, fProfile, &fAutoFill->formHistory()))
            return "could not merge the form history. The container still has its own history.";
        saveProfile();
        if (auto error = fWriter.Flush(); !error.empty()) {
            fProfile.history = history;
            fProfile.typedRedirects = redirects;
            return error;
        }
        fAutoFill->formHistory().Flush();
        updateFamiliarHosts();
    }
    return fContainerHistories->TurnOff(container);
}

namespace {
std::string Count(size_t count, const char* one, const char* many)
{
    return std::to_string(count) + " " + (count == 1 ? one : many);
}
}

std::string Browser::ownHistoryText(uint32_t container) const
{
    if (!hasOwnHistory(container))
        return std::string("The pages visited here, their suggestions and what is typed into forms are kept apart. Begins empty. ") + summit::kOwnHistoryShared;
    return Count(fContainerHistories->Find(container)->history.size(), "page", "pages") + ", kept apart from the shared history. " + summit::kOwnHistoryShared;
}

std::string Browser::endOwnHistoryText(uint32_t container) const
{
    if (!hasOwnHistory(container))
        return { };
    const auto pages = fContainerHistories->Find(container)->history.size(), values = fContainerHistories->Forms(container)->Count();
    if (!pages && !values)
        return { };
    std::string text = "It has " + (pages ? Count(pages, "page", "pages") : std::string());
    if (values)
        text += (pages ? " and " : "") + Count(values, "value", "values") + " typed into forms";
    text += ". Add them to the shared history, which every tab without a history of its own uses, or delete them.";
    if (pages + fProfile.history.size() > 2000)
        text += " The shared history keeps the 2000 pages visited last.";
    if (const auto status = fSync ? fSync->GetStatus() : summit::sync::Status(); status.connected) {
        const bool pagesGo = pages && (status.categories & summit::sync::History), valuesGo = values && (status.categories & summit::sync::Forms);
        if (status.locked) // What is synced is not known then.
            text += " If they are synced, what you add goes to your other devices too.";
        else if (pagesGo || valuesGo)
            text += std::string(pagesGo && valuesGo ? " What" : pagesGo ? " The pages" : " The values") + " you add " + (pagesGo != valuesGo ? "go" : "goes") + " to your other devices by sync.";
    }
    return text;
}

std::string Browser::deleteContainerText(uint32_t container) const
{
    return summit::DeleteContainerText(hasOwnHistory(container));
}

std::vector<std::pair<std::optional<uint32_t>, std::string>> Browser::clearHistoryChoices() const
{
    std::vector<std::pair<std::optional<uint32_t>, std::string>> choices;
    const auto sources = historySources();
    if (sources.size() < 2)
        return choices;
    choices.emplace_back(std::nullopt, "All " + std::to_string(sources.size()) + " histories");
    for (const auto& source : sources)
        choices.emplace_back(source.container, source.container ? "Only " + source.name : std::string("Only shared history"));
    return choices;
}

void Browser::clearOwnHistories(int64_t since, int64_t until, std::optional<uint32_t> container)
{
    if (!fContainerHistories || fContainerHistories->Empty())
        return;
    fContainerHistories->Clear(historyRemoval(since, until), container);
    fContainerHistories->Flush(); // told by OnTrouble, and tried again
}

} // namespace summit::desktop
