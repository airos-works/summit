// Containers with a history of their own (#1318, core/ContainerHistory.h).
// Which history a tab's pages belong to is decided here alone.
#include "Browser.h"
#include "Containers.h"
#include "MainThread.h"
#include "Sync.h"

namespace summit::win {

void Application::openOwnHistories()
{
    if (!containers) return;
    std::vector<uint32_t> lasting;
    for (const auto& one : containers->all()) if (!containers->temporary(one.id)) lasting.push_back(one.id);
    ownHistories = std::make_unique<ContainerHistories>(path.parent_path() / L"Containers", lasting, writable);
    ownHistories->OnTrouble([](const std::string& reason) {
        onMain([reason] { if (shared) shared->savingTrouble(reason); });
    });
}

bool Application::hasOwnHistory(uint32_t container) const { return ownHistories && ownHistories->Has(container); }

const Profile& Application::historyOf(const Tab* tab) const
{
    const auto* own = tab && ownHistories && !tab->window.privateMode ? ownHistories->Find(tab->container) : nullptr;
    return own ? *own : profile;
}

bool Application::changeHistory(const Tab& tab, const std::function<bool(Profile&)>& change, bool removes)
{
    if (tab.unrecorded()) return false;
    if (hasOwnHistory(tab.container)) return ownHistories->Change(tab.container, change, removes);
    if (!change(profile)) return false;
    removes ? scheduleRemoval() : schedule();
    return true;
}

FormHistory* Application::formsOf(const Tab* tab) const
{
    auto* own = tab && ownHistories && !tab->window.privateMode ? ownHistories->Forms(tab->container) : nullptr;
    return own ? own : sync ? &sync->forms() : nullptr;
}

size_t Application::formValues() const
{
    size_t count = sync ? sync->forms().Count() : 0;
    if (ownHistories) for (const auto container : ownHistories->Containers()) count += ownHistories->Forms(container)->Count();
    return count;
}

// What was typed into forms, last used from since on (#1321). Written at once.
void Application::forgetForms(int64_t since, std::optional<uint32_t> container)
{
    if (sync && !container.value_or(0)) sync->forms().Clear(since);
    if (ownHistories && container != 0u) ownHistories->Clear(nullptr, container, since);
    flushForms();
}

void Application::flushForms()
{
    if (sync) sync->forms().Flush();
    if (ownHistories) for (const auto container : ownHistories->Containers()) ownHistories->Forms(container)->Flush();
}

// The profile's first, then the containers' own.
std::vector<HistorySource> Application::historySources() const
{
    std::vector<HistorySource> sources { { 0, {}, {}, &profile.history } };
    if (!containers || !ownHistories) return sources;
    for (const auto& one : containers->all()) {
        if (!hasOwnHistory(one.id)) continue;
        const auto color = Containers::color(one.color);
        char text[8];
        snprintf(text, sizeof(text), "#%02x%02x%02x", GetRValue(color), GetGValue(color), GetBValue(color));
        sources.push_back({ one.id, one.name, text, &ownHistories->Find(one.id)->history });
    }
    return sources;
}

// When the sites of every history were used.
forgetting::SiteUses Application::siteUses() const
{
    forgetting::SiteUses uses;
    for (const auto& source : historySources())
        for (const auto& [site, use] : forgetting::UsesOf(*source.history)) {
            auto& all = uses[site];
            if (use.unknown) all.At(0);
            for (const auto time : { use.first, use.last }) if (time > 0) all.At(time);
        }
    return uses;
}

std::string Application::giveOwnHistory(uint32_t container)
{
    if (!ownHistories || !containers->find(container) || containers->temporary(container)) return "It is a temporary container.";
    return ownHistories->TurnOn(container);
}

std::string Application::endOwnHistory(uint32_t container, bool merge)
{
    if (!hasOwnHistory(container)) return {};
    if (merge) {
        // On the disk before the container's own goes.
        const auto history = profile.history;
        const auto redirects = profile.typedRedirects;
        if (!ownHistories->Merge(container, profile, sync ? &sync->forms() : nullptr))
            return "Its form values could not be added. The container still has its own history.";
        save();
        if (auto error = writer.Flush(); !error.empty()) {
            profile.history = history;
            profile.typedRedirects = redirects;
            return error;
        }
        flushForms();
        applyHardened(); // sites are familiar by their visits
    }
    return ownHistories->TurnOff(container);
}

namespace {
std::wstring count(size_t number, const wchar_t* one, const wchar_t* many) { return std::to_wstring(number) + L" " + (number == 1 ? one : many); }
}

std::wstring Application::ownHistoryText(uint32_t container) const
{
    return hasOwnHistory(container) ? count(ownHistories->Find(container)->history.size(), L"page", L"pages") + L", kept apart from the shared history" : std::wstring();
}

// Empty when nothing is lost.
std::wstring Application::endOwnHistoryText(uint32_t container) const
{
    if (!hasOwnHistory(container)) return {};
    const auto pages = ownHistories->Find(container)->history.size(), values = ownHistories->Forms(container)->Count();
    if (!pages && !values) return {};
    auto text = L"It has " + (pages ? count(pages, L"page", L"pages") : std::wstring());
    if (values) text += (pages ? L" and " : L"") + count(values, L"value", L"values") + L" typed into forms";
    text += L". Add them to the shared history, which every tab without a history of its own uses, or delete them.";
    if (pages + profile.history.size() > 2000) text += L" The shared history keeps the 2000 pages visited last.";
    if (const auto status = sync ? sync->service().GetStatus() : sync::Status(); status.connected) {
        const bool pagesGo = pages && (status.categories & sync::History), valuesGo = values && (status.categories & sync::Forms);
        if (status.locked) text += L" If they are synced, what you add goes to your other devices too."; // not known then
        else if (pagesGo || valuesGo)
            text += std::wstring(pagesGo && valuesGo ? L" What" : pagesGo ? L" The pages" : L" The values") + L" you add " + (pagesGo != valuesGo ? L"go" : L"goes") + L" to your other devices by sync.";
    }
    return text;
}

// The pages of one container, or of all that have a history of their own.
bool Application::clearOwnHistories(int64_t since, std::optional<uint32_t> container)
{
    if (!ownHistories || ownHistories->Empty()) return true;
    ownHistories->Clear([since](Profile& records) {
        if (since > 0) records.ForgetVisitsSince(since);
        else records.ClearHistory();
    }, container);
    return ownHistories->Flush().empty(); // told by OnTrouble, and tried again
}

} // namespace summit::win
