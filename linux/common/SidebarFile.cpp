#include "common/SidebarFile.h"

#include "common/Browser.h"
#include "core/Pins.h"

#include <algorithm>
#include <set>
#include <thread>

namespace importing = summit::importing;

namespace summit::desktop {

bool SidebarFile::wanted() { return summit::PinsWanted(); }

std::string SidebarFile::label() { return std::string("Arc, from a file (") + importing::kSidebarFile + ")"; }

std::string SidebarFile::about()
{
    return std::string("Choose Arc’s file ") + importing::kSidebarFile + ", or drop it on this window. Nothing changes before you press Import.";
}

std::string SidebarFile::places() { return std::string(importing::kSidebarPlaceOnMac) + ".\n" + importing::kSidebarPlaceOnWindows + "."; }

std::shared_ptr<SidebarFile> SidebarFile::open(const std::string& path, std::function<void()> read)
{
    auto file = std::make_shared<SidebarFile>();
    struct Read {
        std::shared_ptr<SidebarFile> file;
        std::optional<importing::Sidebar> sidebar;
        std::function<void()> done;
    };
    std::thread([path, reading = new Read { file, {}, std::move(read) }] {
        reading->sidebar = importing::ReadSidebarFile(path);
        g_idle_add_once([](gpointer data) {
            std::unique_ptr<Read> reading(static_cast<Read*>(data));
            auto& file = *reading->file;
            if (reading->sidebar)
                for (const auto& part : importing::ListSidebar(*reading->sidebar, {}).parts)
                    file.fProfiles.push_back(part.profile);
            if (!file.fProfiles.empty())
                file.fSidebar = std::move(reading->sidebar);
            reading->done();
        }, reading);
    }).detach();
    return file;
}

std::vector<std::string> SidebarFile::profiles() const
{
    std::vector<std::string> boxes;
    for (size_t i = 0; fProfiles.size() > 1 && i < fProfiles.size() && i < kMostProfiles; ++i)
        boxes.push_back(i + 1 == kMostProfiles && fProfiles.size() > kMostProfiles
            ? "The other " + std::to_string(fProfiles.size() - i) + " profiles" : "Profile “" + fProfiles[i] + "”");
    return boxes;
}

importing::Sidebar SidebarFile::chosen(const Choice& choice) const
{
    importing::SidebarChoice chosen;
    for (size_t i = 0; i < fProfiles.size(); ++i)
        if (choice.profiles.empty() || choice.profiles[std::min(i, choice.profiles.size() - 1)])
            chosen.profiles.insert(fProfiles[i]);
    chosen.favorites = choice.parts[0];
    chosen.spaces = choice.parts[1];
    chosen.open = choice.parts[2];
    return importing::ChooseSidebar(*fSidebar, chosen);
}

size_t SidebarFile::count(size_t part, const Choice& choice) const
{
    if (!fSidebar)
        return 0;
    const auto all = importing::ListSidebar(chosen({ choice.profiles, { true, true, true } }), {});
    return part == 0 ? all.Favorites() : part == 1 ? all.Spaces() : all.Open();
}

std::string SidebarFile::partLabel(size_t part, const Choice& choice) const
{
    return kParts[part] + (" (" + std::to_string(count(part, choice)) + ")");
}

std::string SidebarFile::text(const Choice& choice) const
{
    const auto text = importing::ListSidebar(chosen(choice), Browser::shared().profile().spaces).Text();
    return text.empty() ? "Nothing is chosen." : text;
}

std::string SidebarFile::summary() const { return importing::ListSidebar(*fSidebar, {}).SpacesText(); }

void SidebarFile::store(const Choice& choice, uint64_t window)
{
    if (!fSidebar || fMark)
        return;
    auto& browser = Browser::shared();
    static uint64_t marks = 0;
    const auto sidebar = chosen(choice);
    fOpened = 0;
    Window* into = browser.windowForImport(window);
    if (!into && importing::ListSidebar(sidebar, {}).Open() && (into = browser.newNormalWindow())) {
        into->newTab({}, true);
        fOpened = into->id();
    }
    browser.saveSession(); // which tabs are open
    auto& profile = browser.profile();
    const bool kept = profile.pinsKept;
    fDone = importing::StoreSidebar(profile, sidebar, importing::TabsOpenIn(profile), into ? into->activeSpace().id : std::string());
    fMark = ++marks;
    browser.pinsEdited();
    if (into)
        browser.openImported(*into, fDone.tabs, fMark);
    const auto summary = fDone.Summary();
    fSaid = !kept ? "Summit could not keep pinned tabs. Nothing was changed."
        : summary.empty() ? "There was nothing new to bring over." : "Brought over " + summary + ".";
    if (fOpened && into->delegate())
        into->delegate()->presentWindow();
}

std::string SidebarFile::undo()
{
    if (!fMark)
        return {};
    auto& browser = Browser::shared();
    browser.closeImported(fMark);
    auto& profile = browser.profile();
    importing::UndoSidebar(profile, fDone);
    const bool kept = std::any_of(fDone.pins.begin(), fDone.pins.end(), [&](const auto& pin) { return profile.pins.contains(pin.first); })
        || std::any_of(fDone.spaces.begin(), fDone.spaces.end(), [&](const auto& space) { return space.first != summit::kDefaultSpaceID && profile.spaces.contains(space.first); });
    browser.pinsEdited();
    const std::string said = kept ? "The import was undone, except for what you changed or used since."
        : fDone.tabs.empty() ? "The import was undone." : "The import was undone. Its open tabs were closed, except any that you selected since.";
    fMark = fOpened = 0;
    fDone = {};
    fSaid.clear();
    return said;
}

// ---------------------------------------------------------------- the browser's part

// The ordinary window with that number, else the one used last; null for none.
Window* Browser::windowForImport(uint64_t id)
{
    Window* found = nullptr;
    for (const auto& window : fWindows) {
        if (window->fPrivate || window->fSmall || window->fClosing || !window->fWebApp.empty())
            continue;
        if (window->fId == id)
            return window.get();
        const auto used = [](const Window& window) { return window.fSelected ? window.fSelected->lastShown() : 0; };
        if (!found || used(*window) > used(*found))
            found = window.get();
    }
    return found;
}

// The pins and spaces of the profile were changed as a whole.
void Browser::pinsEdited()
{
    placePins();
    refreshSpaces();
    pinsChanged();
    saveProfile();
}

// An import's open tabs: not loaded, in their spaces, behind the page on show.
void Browser::openImported(Window& window, const std::vector<summit::importing::StoredSidebar::OpenTab>& tabs, uint64_t mark)
{
    if (tabs.empty())
        return;
    StripChange quiet(window, {});
    // (The interfaces lay out hundreds of tabs together.)
    const bool restoring = std::exchange(window.fRestoring, true);
    for (const auto& tab : tabs) {
        const auto space = summit::ResolveSpace(spaces(), tab.space);
        auto made = window.unloadedTab(tab.url, tab.title, space.container);
        made->fSpace = space.id;
        made->fImported = mark;
        insertTab(window, std::move(made), window.fTabs.size(), false);
    }
    window.fRestoring = restoring;
    window.stripChanged();
}

// Those that nobody has used since.
void Browser::closeImported(uint64_t mark)
{
    for (const auto& window : fWindows) {
        std::vector<uint64_t> unused;
        for (const auto& tab : window->fTabs)
            if (tab->fImported == mark && tab->unloaded() && !tab->fPinned && tab.get() != window->fSelected)
                unused.push_back(tab->fId);
        window->dropTabs(unused);
    }
}

} // namespace summit::desktop
