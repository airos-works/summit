#include "Browser.h"
#include "DialogLook.h"
#include "Extensions.h"
#include "MainThread.h"
#include "Script.h"
#include "core/EnergySaver.h"
#include <commctrl.h>

// Unloading by hand (#919): what would be lost with a page is asked about, or
// leaves the tab awake when several go at once.
namespace summit::win {
namespace {
using Answer = std::pair<int64_t, energy::Losses>;

// One round of questions to the pages; those that do not answer in time are
// Loss::Unknown.
struct Round {
    std::vector<int64_t> waiting;
    std::vector<Answer> answers;
    std::function<void(std::vector<Answer>)> done;
    UINT_PTR timer = 0;
};
std::vector<std::shared_ptr<Round>> rounds;

void finish(const std::shared_ptr<Round>& round)
{
    if (!std::erase(rounds, round)) return;
    KillTimer(nullptr, round->timer);
    for (const auto id : round->waiting) {
        auto* tab = tabWithID(id);
        if (!tab || !tab->page) continue;
        auto losses = energy::UnloadLosses(tab->window.app.energyTab(*tab));
        losses.insert(energy::Loss::Unknown);
        round->answers.emplace_back(id, std::move(losses));
    }
    if (Application::shared) round->done(std::move(round->answers));
}

void askPages(const std::vector<Tab*>& tabs, std::function<void(std::vector<Answer>)> done)
{
    static const auto question = "String(" + std::string(energy::kEditedFormScript) + ")";
    auto round = std::make_shared<Round>();
    round->done = std::move(done);
    for (const auto* tab : tabs) round->waiting.push_back(tab->id);
    rounds.push_back(round);
    round->timer = SetTimer(nullptr, 0, 2000, [](HWND, UINT, UINT_PTR timer, DWORD) {
        KillTimer(nullptr, timer);
        if (const auto late = std::ranges::find(rounds, timer, [](auto& round) { return round->timer; }); late != rounds.end()) finish(std::shared_ptr(*late));
    });
    for (auto* tab : tabs)
        askWorld(*tab, L"summit-energy-saver", question, [round](Tab& tab, std::optional<std::string> edited) {
            // A page whose scripts cannot run has no answer; it is Unknown.
            if (!edited || !std::erase(round->waiting, tab.id)) return;
            auto entry = tab.window.app.energyTab(tab);
            entry.editedForm = *edited != "false";
            round->answers.emplace_back(tab.id, energy::UnloadLosses(entry));
            // Not inside the page's own answer.
            if (round->waiting.empty()) onMain([round] { finish(round); });
        });
}

bool unloadNow(int64_t id)
{
    auto* tab = tabWithID(id);
    if (!tab || !tab->page || tab->window.onScreen(*tab)) return false;
    tab->unload();
    tab->unloadedAt = TabUseNow();
    if (auto& app = tab->window.app; app.extensions) app.extensions->changed(tab->window);
    tab->window.invalidate();
    return true;
}

bool anyway(HWND over, const std::vector<std::string>& titles, const std::vector<energy::Losses>& losses)
{
    const auto instruction = wide(energy::UnloadQuestion(titles)), content = wide(energy::UnloadWarning(losses)), yes = wide(energy::kUnloadAnyway);
    const TASKDIALOG_BUTTON button { IDYES, yes.c_str() };
    TASKDIALOGCONFIG config { sizeof(config) };
    config.hwndParent = over;
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    config.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    config.pszWindowTitle = L"Summit";
    config.pszMainIcon = TD_WARNING_ICON;
    config.pszMainInstruction = instruction.c_str();
    config.pszContent = content.c_str();
    config.cButtons = 1;
    config.pButtons = &button;
    config.nDefaultButton = IDCANCEL;
    int answer = 0;
    return SUCCEEDED(showTaskDialog(&config, &answer, nullptr, nullptr)) && answer == IDYES;
}

std::vector<Tab*> loaded(const std::vector<int64_t>& ids)
{
    std::vector<Tab*> tabs;
    for (const auto id : ids)
        if (auto* tab = tabWithID(id); tab && tab->page && !tab->window.onScreen(*tab)) tabs.push_back(tab);
    return tabs;
}

// Those that lose nothing; a message in the window of the tab says how many
// went and why the others stay.
void unloadIdle(const std::vector<int64_t>& ids, int64_t in)
{
    const auto tabs = loaded(ids);
    if (tabs.empty()) return;
    askPages(tabs, [in](std::vector<Answer> answers) {
        size_t count = 0;
        std::vector<energy::Losses> kept;
        for (auto& [id, lost] : answers) {
            if (lost.empty()) count += unloadNow(id);
            else kept.push_back(std::move(lost));
        }
        if (auto* tab = tabWithID(in)) tab->window.showToast(wide(energy::UnloadedText(count, kept)));
    });
}
}

void Application::unloadByUser(std::vector<int64_t> ids, HWND over, std::function<void(size_t)> done)
{
    const auto tabs = loaded(ids);
    if (tabs.empty()) return;
    askPages(tabs, [over, done = std::move(done)](std::vector<Answer> answers) {
        std::vector<std::string> titles;
        std::vector<energy::Losses> losses;
        for (const auto& [id, lost] : answers)
            if (const auto* tab = tabWithID(id)) {
                titles.push_back(tab->lockedAway() ? "A tab in a locked space" : tab->record.title);
                losses.push_back(lost);
            }
        if (std::ranges::any_of(losses, [](auto& lost) { return !lost.empty(); }) && (!IsWindow(over) || !anyway(over, titles, losses))) return;
        size_t count = 0;
        for (const auto& [id, lost] : answers) count += unloadNow(id);
        if (done) done(count);
    });
}

void Application::ifIdle(int64_t id, std::function<void(Tab*)> done)
{
    auto* tab = tabWithID(id);
    if (!tab || !tab->page) return done(nullptr);
    askPages({ tab }, [id, done = std::move(done)](std::vector<Answer> answers) {
        done(std::ranges::all_of(answers, [](const auto& answer) { return answer.second.empty(); }) ? tabWithID(id) : nullptr);
    });
}

void Application::unloadIfIdle(int64_t id, std::function<void(Tab*)> done)
{
    if (loaded({ id }).empty()) return done(nullptr);
    ifIdle(id, [id, done = std::move(done)](Tab* tab) { done(tab && unloadNow(id) ? tabWithID(id) : nullptr); });
}

void Window::unloadOthers(Tab& keep)
{
    std::vector<int64_t> ids;
    for (const auto& item : tabs) if (item.get() != &keep) ids.push_back(item->id);
    unloadIdle(ids, keep.id);
}

// Unload tabs in a group's menu.
void Window::unloadGroup(int64_t id)
{
    if (const auto members = strip.Members(id); !members.empty()) unloadIdle({ members.begin(), members.end() }, members.front());
}
}
