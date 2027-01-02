#include "EnergySaver.h"
#include "SelectionSearch.h"
#include "LinkPrivacy.h"
#include "PrivacyStats.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>

namespace summit::energy {

Mode ParseMode(std::string_view text)
{
    if (text == "off") return Mode::Off;
    if (text == "always") return Mode::Always;
    return Mode::OnBattery;
}

const char* ModeName(Mode mode)
{
    switch (mode) {
    case Mode::Off: return "off";
    case Mode::Always: return "always";
    case Mode::OnBattery: break;
    }
    return "battery";
}

bool Saving(Mode mode, const PowerState& power)
{
    if (mode == Mode::Always) return true;
    if (mode == Mode::Off) return false;
    return power.onBattery || power.systemSaver;
}

namespace {
std::atomic<bool> sSaving { false };
}

void SetSavingNow(bool saving)
{
    sSaving = saving;
}

bool SavingNow()
{
    return sSaving;
}

int64_t BackgroundInterval(int64_t interval)
{
    return SavingNow() ? interval * kBackgroundWorkFactor : interval;
}

std::string NormalizeSite(std::string_view input)
{
    std::string text;
    for (char c : input) if (!std::isspace(static_cast<unsigned char>(c))) text += char(std::tolower(static_cast<unsigned char>(c)));
    if (auto scheme = text.find("://"); scheme != std::string::npos) text.erase(0, scheme + 3);
    if (auto end = text.find_first_of("/?#"); end != std::string::npos) text.erase(end);
    if (auto at = text.rfind('@'); at != std::string::npos) text.erase(0, at + 1);
    // A port, but not an IPv6 address's colons.
    if (!text.empty() && text[0] != '[') {
        if (auto colon = text.find(':'); colon != std::string::npos) text.erase(colon);
    }
    while (text.starts_with("*.") || text.starts_with(".")) text.erase(0, text[0] == '*' ? 2 : 1);
    while (!text.empty() && text.back() == '.') text.pop_back();
    if (text.empty() || text.find('*') != std::string::npos) return { };
    for (char c : text)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '.' || c == '_' || c == '[' || c == ']' || c == ':'))
            return { };
    return text;
}

std::vector<std::string> SiteList(std::string_view text, std::string* notASite)
{
    constexpr std::string_view kBetween = ",; \t\r\n";
    std::vector<std::string> sites;
    for (size_t start = text.find_first_not_of(kBetween); start != text.npos; start = text.find_first_not_of(kBetween, start)) {
        const auto end = std::min(text.find_first_of(kBetween, start), text.size());
        const auto word = text.substr(start, end - start);
        if (auto site = NormalizeSite(word); site.empty()) {
            if (notASite && notASite->empty()) *notASite = word;
        } else if (std::find(sites.begin(), sites.end(), site) == sites.end() && sites.size() < 500) sites.push_back(std::move(site));
        start = end;
    }
    return sites;
}

bool KeepAwake(const std::vector<std::string>& sites, std::string_view url)
{
    const std::string host = linkprivacy::HostOf(url);
    if (host.empty()) return false;
    for (const auto& site : sites) {
        if (site.empty()) continue;
        if (host == site) return true;
        if (host.size() > site.size() && host.ends_with(site) && host[host.size() - site.size() - 1] == '.') return true;
    }
    return false;
}

const std::vector<int>& UnloadChoices()
{
    static const std::vector<int> choices { 5, 15, 30, 60, 120, 240, 0 };
    return choices;
}

std::string UnloadLabel(int minutes)
{
    if (minutes <= 0) return "Never";
    if (minutes < 60) return std::to_string(minutes) + " minutes";
    if (minutes == 60) return "1 hour";
    if (minutes % 60 == 0) return std::to_string(minutes / 60) + " hours";
    return std::to_string(minutes) + " minutes";
}

const char* VetoText(Veto veto)
{
    switch (veto) {
    case Veto::None: return "";
    case Veto::Shown: return "shown";
    case Veto::Unloaded: return "not loaded";
    case Veto::Recent: return "used recently";
    case Veto::Media: return "plays sound, captures or keeps the screen on";
    case Veto::Post: return "shows the answer to a form that was sent";
    case Veto::Form: return "has a form with changes not sent";
    case Veto::Download: return "is downloading";
    case Veto::KeepAwake: return "is on the keep-awake list";
    case Veto::NotDiscardable: return "an extension keeps it loaded";
    case Veto::OffTheRecord: return "is off the record";
    case Veto::Busy: return "is busy";
    }
    return "";
}

Veto UnloadVeto(const Tab& tab, int64_t now, int64_t limit, const std::vector<std::string>& keepAwake)
{
    if (tab.unloaded) return Veto::Unloaded;
    if (tab.shown) return Veto::Shown;
    if (tab.audible || tab.capturing || tab.keepsScreenOn) return Veto::Media;
    if (tab.busy) return Veto::Busy;
    if (tab.offTheRecord) return Veto::OffTheRecord;
    if (!tab.discardable) return Veto::NotDiscardable;
    if (tab.downloading) return Veto::Download;
    if (tab.postPage) return Veto::Post;
    if (tab.editedForm) return Veto::Form;
    if (KeepAwake(keepAwake, tab.url)) return Veto::KeepAwake;
    if (limit <= 0 || now - tab.lastUsed < limit) return Veto::Recent;
    return Veto::None;
}

std::vector<uint64_t> TabsToUnload(const std::vector<Tab>& tabs, int64_t now, int64_t limit, const std::vector<std::string>& keepAwake, size_t max)
{
    std::vector<const Tab*> due;
    for (const auto& tab : tabs)
        if (UnloadVeto(tab, now, limit, keepAwake) == Veto::None) due.push_back(&tab);
    std::stable_sort(due.begin(), due.end(), [](const Tab* a, const Tab* b) { return a->lastUsed < b->lastUsed; });
    std::vector<uint64_t> ids;
    for (const auto* tab : due) {
        if (ids.size() >= max) break;
        ids.push_back(tab->id);
    }
    return ids;
}

std::optional<int64_t> NextUnloadDue(const std::vector<Tab>& tabs, int64_t now, int64_t limit, const std::vector<std::string>& keepAwake)
{
    if (limit <= 0) return std::nullopt;
    std::optional<int64_t> next;
    for (const auto& tab : tabs) {
        const Veto veto = UnloadVeto(tab, now, limit, keepAwake);
        if (veto != Veto::Recent && veto != Veto::None) continue;
        const int64_t due = std::max(now, tab.lastUsed + limit);
        if (!next || due < *next) next = due;
    }
    return next;
}

const char* const kEditedFormScript = R"JS((() => {
    const skipped = new Set(["hidden", "submit", "button", "reset", "image", "file", "range", "color"]);
    for (const field of document.querySelectorAll("input, textarea, select")) {
        if (field.disabled) continue;
        if (field instanceof HTMLSelectElement) {
            for (const option of field.options)
                if (option.selected !== option.defaultSelected) return true;
            continue;
        }
        const type = (field.type || "").toLowerCase();
        if (type === "checkbox" || type === "radio") {
            if (field.checked !== field.defaultChecked) return true;
            continue;
        }
        if (skipped.has(type)) continue;
        if (field.value !== field.defaultValue) return true;
    }
    return false;
})())JS";

Losses UnloadLosses(const Tab& tab)
{
    Losses losses;
    if (tab.unloaded) return losses;
    if (tab.editedForm) losses.insert(Loss::Form);
    if (tab.capturing) losses.insert(Loss::Capture);
    if (tab.audible) losses.insert(Loss::Sound);
    return losses;
}

std::string UnloadQuestion(const std::vector<std::string>& titles)
{
    if (titles.size() > 1) return "Unload " + std::to_string(titles.size()) + " tabs?";
    if (titles.empty() || titles.front().empty()) return "Unload this tab?";
    return "Unload “" + selectionsearch::Shortened(titles.front(), 60) + "”?";
}

std::string UnloadWarning(const std::vector<Losses>& tabs)
{
    struct Words { Loss loss; const char *one, *some, *rest; };
    static constexpr Words all[] = {
        {Loss::Form, "has", "have", " typed text or changed choices that were not sent, which would be lost."},
        {Loss::Unknown, "does", "do", " not answer, so Summit cannot tell whether typed text would be lost."},
        {Loss::Capture, "is", "are", " using the camera or the microphone, or sharing the screen, which ends."},
        {Loss::Sound, "is", "are", " playing sound, which stops."},
    };
    const bool several = tabs.size() > 1;
    std::string text;
    for (const auto& words : all) {
        const auto count = std::count_if(tabs.begin(), tabs.end(), [&](const Losses& losses) { return losses.count(words.loss) > 0; });
        if (!count) continue;
        if (several)
            text += std::to_string(count) + (count == 1 ? " tab " : " tabs ") + (count == 1 ? words.one : words.some);
        else
            text += std::string(text.empty() ? "The page " : "It ") + words.one + (text.empty() ? "" : " also");
        text += std::string(words.rest) + " ";
    }
    return text + (several ? "The pages load again when you select the tabs." : "The page loads again when you select the tab.");
}

const char* const kUnloadAnyway = "Unload Anyway";

std::string UnloadedText(size_t unloaded, const std::vector<Losses>& kept)
{
    std::string text;
    if (unloaded)
        text = "Unloaded " + std::to_string(unloaded) + (unloaded == 1 ? " tab; it loads" : " tabs; they load") + " again when selected.";
    else if (kept.empty())
        return "There was no tab to unload.";
    if (kept.empty()) return text;
    if (!text.empty()) text += " ";
    text += std::to_string(kept.size()) + (kept.size() == 1 ? " tab stays awake (" : " tabs stay awake (");
    Losses all;
    for (const auto& losses : kept) all.insert(losses.begin(), losses.end());
    bool first = true;
    for (Loss loss : all) {
        text += first ? "" : ", ";
        first = false;
        switch (loss) {
        case Loss::Form: text += "typed text"; break;
        case Loss::Unknown: text += "no answer"; break;
        case Loss::Capture: text += "camera, microphone or screen in use"; break;
        case Loss::Sound: text += "sound"; break;
        }
    }
    return text + ").";
}

bool BusyMonitor::Wanted(const std::vector<TabInfo>& tabs)
{
    return std::any_of(tabs.begin(), tabs.end(), [](const TabInfo& tab) { return tab.pid > 0 && tab.hidden; });
}

void BusyMonitor::Record(int64_t now, const std::vector<Sample>& samples)
{
    std::set<int> named;
    for (const auto& sample : samples) {
        if (sample.pid <= 0) continue;
        named.insert(sample.pid);
        auto& history = fSamples[sample.pid];
        // A pid used again by a new process starts over.
        if (!history.empty() && sample.cpuMicros < history.back().second) history.clear();
        history.emplace_back(now, sample.cpuMicros);
        // One sample at or before the window's start is kept.
        while (history.size() > 2 && history[1].first <= now - fConfig.window) history.pop_front();
    }
    for (auto it = fSamples.begin(); it != fSamples.end();)
        it = named.contains(it->first) ? std::next(it) : fSamples.erase(it);
}

std::optional<double> BusyMonitor::Usage(int pid, int64_t now) const
{
    auto it = fSamples.find(pid);
    if (it == fSamples.end() || it->second.size() < 2) return std::nullopt;
    const auto& history = it->second;
    const auto& first = history.front();
    const auto& last = history.back();
    // Samples come every interval: a window is covered when the oldest is at
    // most half an interval short of its start (a late timer counts).
    if (first.first > now - fConfig.window + fConfig.interval / 2 || last.first <= first.first) return std::nullopt;
    return double(last.second - first.second) / 1000.0 / double(last.first - first.first);
}

std::vector<BusyMonitor::Warning> BusyMonitor::Warnings(int64_t now, const std::vector<TabInfo>& tabs)
{
    std::map<int, std::vector<const TabInfo*>> byProcess;
    for (const auto& tab : tabs)
        if (tab.pid > 0) byProcess[tab.pid].push_back(&tab);
    std::map<std::string, Warning> bySite;
    std::vector<std::string> order;
    for (const auto& [pid, members] : byProcess) {
        const bool quietTabs = std::all_of(members.begin(), members.end(), [&](const TabInfo* tab) {
            return tab->hidden && !tab->exempt && now - tab->hiddenSince >= fConfig.hidden;
        });
        if (!quietTabs) continue;
        const auto usage = Usage(pid, now);
        if (!usage || *usage < fConfig.cores) continue;
        for (const auto* tab : members) {
            std::string site = RegistrableDomain(tab->url);
            if (site.empty()) site = linkprivacy::HostOf(tab->url);
            if (site.empty()) continue;
            if (auto quiet = fQuietUntil.find(site); quiet != fQuietUntil.end() && quiet->second > now) continue;
            auto [entry, added] = bySite.try_emplace(site);
            if (added) {
                entry->second.site = site;
                order.push_back(site);
            }
            entry->second.tabs.push_back(tab->id);
            entry->second.cores = std::max(entry->second.cores, *usage);
        }
    }
    std::vector<Warning> warnings;
    for (const auto& site : order) {
        fQuietUntil[site] = now + fConfig.quiet;
        warnings.push_back(std::move(bySite[site]));
    }
    for (auto it = fQuietUntil.begin(); it != fQuietUntil.end();)
        it = it->second <= now ? fQuietUntil.erase(it) : std::next(it);
    return warnings;
}

void BusyMonitor::Quiet(const std::string& site, int64_t now)
{
    fQuietUntil[site] = now + fConfig.quiet;
}

std::vector<TaskRow> TaskRows(const std::vector<TaskProcess>& before, const std::vector<TaskProcess>& now, int64_t elapsedMicros,
    const std::vector<TaskTab>& tabs, const std::vector<TaskPage>& pages)
{
    std::map<int, int64_t> earlier;
    for (const auto& process : before) earlier[process.pid] = process.cpuMicros;
    std::vector<TaskRow> rows;
    for (const auto& process : now) {
        TaskRow row;
        row.pid = process.pid;
        row.role = process.role;
        row.memoryBytes = process.memoryBytes;
        if (auto then = earlier.find(process.pid); then != earlier.end() && elapsedMicros > 0)
            row.cpu = std::max(0.0, double(process.cpuMicros - then->second) / double(elapsedMicros));
        for (const auto& tab : tabs)
            if (tab.pid == process.pid && !tab.unloaded) row.tabs.push_back(tab.id);
        for (const auto& page : pages)
            if (page.pid == process.pid) row.pages.push_back(page.url);
        std::vector<std::string> titles;
        for (const auto& tab : tabs)
            if (tab.pid == process.pid && !tab.unloaded) titles.push_back(tab.locked ? "A page in a locked space" : tab.privateWindow ? "Private tab" : (tab.title.empty() ? tab.url : tab.title));
        if (process.role == "browser") row.title = "Summit";
        else if (process.role == "network") row.title = "Network";
        else if (process.role == "gpu") row.title = "Graphics";
        else if (!titles.empty()) {
            row.title = "Tab: " + titles.front();
            if (titles.size() > 1) row.title += " (+" + std::to_string(titles.size() - 1) + " more)";
        } else if (!row.pages.empty()) {
            const std::string& url = row.pages.front();
            const std::string host = linkprivacy::HostOf(url);
            if (url.rfind("webkit-extension:", 0) == 0 || url.rfind("safari-web-extension:", 0) == 0 || url.rfind("chrome-extension:", 0) == 0)
                row.title = "Extension";
            else row.title = "Page: " + (host.empty() ? url : host);
        } else if (process.role == "web") row.title = "Web process (spare or worker)";
        else row.title = process.role;
        rows.push_back(std::move(row));
    }
    auto rank = [](const TaskRow& row) { return row.role == "browser" ? 0 : row.role == "web" ? 1 : 2; };
    std::stable_sort(rows.begin(), rows.end(), [&](const TaskRow& a, const TaskRow& b) {
        if (rank(a) != rank(b)) return rank(a) < rank(b);
        return a.cpu > b.cpu;
    });
    for (const auto& tab : tabs) {
        if (!tab.unloaded) continue;
        TaskRow row;
        row.role = "unloaded";
        row.title = "Tab: " + (tab.locked ? std::string("A page in a locked space") : tab.privateWindow ? std::string("Private tab") : (tab.title.empty() ? tab.url : tab.title)) + " (unloaded)";
        row.tabs.push_back(tab.id);
        rows.push_back(std::move(row));
    }
    return rows;
}

nlohmann::json TaskRowsJSON(const std::vector<TaskRow>& rows)
{
    auto list = nlohmann::json::array();
    for (const auto& row : rows) {
        nlohmann::json entry = {{"title", row.title}, {"role", row.role}, {"tabs", row.tabs},
            {"cpuPercent", std::round(row.cpu * 1000.0) / 10.0}, {"memoryMiB", std::round(double(row.memoryBytes) / 104857.6) / 10.0}};
        if (row.pid > 0) entry["pid"] = row.pid;
        if (!row.pages.empty()) entry["pages"] = row.pages;
        list.push_back(std::move(entry));
    }
    return list;
}

std::string MemoryText(int64_t bytes)
{
    if (bytes <= 0) return "–";
    char text[32];
    const double mib = double(bytes) / (1024.0 * 1024.0);
    if (mib >= 1024) std::snprintf(text, sizeof(text), "%.1f GB", mib / 1024.0);
    else std::snprintf(text, sizeof(text), "%.0f MB", mib);
    return text;
}

std::string CpuText(double cores)
{
    char text[32];
    std::snprintf(text, sizeof(text), cores < 0.095 && cores > 0 ? "%.1f %%" : "%.0f %%", cores * 100.0);
    return text;
}

} // namespace summit::energy
