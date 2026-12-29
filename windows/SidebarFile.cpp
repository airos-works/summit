#include "SidebarFile.h"
#include "Browser.h"
#include "core/Pins.h"
#include <algorithm>
#include <ranges>
#include <thread>

namespace summit::win {
using namespace importing;

SidebarFile::SidebarFile(const fs::path& path) : reading(std::make_shared<Reading>())
{
    std::thread([reading = reading, path] {
        reading->sidebar = ReadSidebarFile(path);
        reading->over = true;
    }).detach();
}

bool SidebarFile::ready()
{
    if (!reading) return true;
    if (!reading->over) return false;
    const auto read = std::exchange(reading, nullptr);
    if (read->sidebar) {
        sidebar = std::move(*read->sidebar);
        for (const auto& part : ListSidebar(sidebar, {}).parts) names.push_back(part.profile);
    }
    return true;
}

std::vector<std::string> SidebarFile::profiles() const
{
    std::vector<std::string> boxes;
    for (size_t i = 0; names.size() > 1 && i < std::min(names.size(), kMostProfiles); ++i)
        boxes.push_back(i + 1 == kMostProfiles && names.size() > kMostProfiles ? "The other " + std::to_string(names.size() - i) + " profiles"
                                                                             : "Profile “" + names[i] + "”");
    return boxes;
}

const char* SidebarFile::partName(size_t part)
{
    constexpr const char* parts[kParts] { "Favorites", "Spaces with their pinned tabs and folders", "Open tabs, loaded when you select them" };
    return parts[part];
}

Sidebar SidebarFile::chosen(const Choice& choice) const
{
    SidebarChoice only { {}, choice.parts[0], choice.parts[1], choice.parts[2] };
    for (size_t i = 0; i < names.size(); ++i)
        if (choice.profiles.empty() || choice.profiles[std::min(i, choice.profiles.size() - 1)]) only.profiles.insert(names[i]);
    return ChooseSidebar(sidebar, only);
}

size_t SidebarFile::count(size_t part, const Choice& choice) const
{
    const auto all = ListSidebar(chosen({ choice.profiles }), {});
    return part == 0 ? all.Favorites() : part == 1 ? all.Spaces() : all.Open();
}

std::string SidebarFile::text(const Application& app, const Choice& choice) const
{
    const auto text = ListSidebar(chosen(choice), app.profile.spaces).Text();
    return text.empty() ? "Nothing is chosen." : text;
}

std::string SidebarFile::summary() const { return ListSidebar(sidebar, {}).SpacesText(); }

void SidebarFile::store(Application& app, int64_t window, const Choice& choice)
{
    if (!good() || mark) return;
    const auto bring = chosen(choice);
    auto* into = app.windowForImport(window);
    if (!into && ListSidebar(bring, {}).Open()) into = app.open(false);
    // Which tabs are open. The profile's own windows are not kept when the
    // last session is not to come back.
    Profile now;
    now.spaces = app.profile.spaces;
    now.spaceContainers = app.profile.spaceContainers;
    for (const auto& each : app.windows)
        if (each->spacesOn() && !each->closing) now.windows.push_back(each->session());
    const bool kept = app.profile.pinsKept;
    done = StoreSidebar(app.profile, bring, TabsOpenIn(now), into ? into->activeSpace().id : std::string());
    static uint64_t marks = 0;
    mark = ++marks;
    app.refreshSpaces();
    if (into) into->openImported(done.tabs, mark);
    app.schedule();
    const auto summary = done.Summary();
    result = !kept ? "Summit could not keep pinned tabs. Nothing was changed."
        : summary.empty() ? "There was nothing new to bring over." : "Brought over " + summary + ".";
}

std::string SidebarFile::undo(Application& app)
{
    if (!mark) return {};
    for (size_t i = 0; i < app.windows.size(); ++i) app.windows[i]->closeImported(mark);
    UndoSidebar(app.profile, done);
    const auto& profile = app.profile;
    const bool kept = std::ranges::any_of(done.pins, [&](const auto& pin) { return profile.pins.contains(pin.first); })
        || std::ranges::any_of(done.spaces, [&](const auto& space) { return space.first != kDefaultSpaceID && profile.spaces.contains(space.first); });
    app.refreshSpaces();
    app.schedule();
    const std::string said = kept ? "The import was undone, except for what you changed or used since."
        : done.tabs.empty() ? "The import was undone." : "The import was undone. Its open tabs were closed, except any that you selected since.";
    mark = 0;
    done = {};
    result.clear();
    return said;
}

// ---- The windows' part ----

// That window, else the ordinary one used last; null for none.
Window* Application::windowForImport(int64_t asked)
{
    Window* found = nullptr;
    for (const auto& window : windows) {
        if (window->privateMode || window->compact || window->closing || !window->webApp.empty() || !window->tab()) continue;
        if (window->id == asked) return window.get();
        if (!found || window->tab()->turn > found->tab()->turn) found = window.get();
    }
    return found;
}

// Not loaded, in their spaces, behind the page on show.
void Window::openImported(const std::vector<StoredSidebar::OpenTab>& imported, uint64_t mark)
{
    if (imported.empty()) return;
    for (const auto& each : imported) {
        PageRecord record;
        record.url = each.url;
        record.title = each.title;
        auto made = std::make_unique<Tab>(*this, std::move(record));
        made->space = ResolveSpace(app.spaces(), each.space).id;
        made->imported = mark;
        strip.Insert(made->id, tabs.size());
        tabs.push_back(std::move(made));
    }
    layout();
    invalidate();
}

// Those that nobody has used since.
void Window::closeImported(uint64_t mark)
{
    std::vector<int64_t> unused;
    for (const auto& each : tabs)
        if (each->imported == mark && each->unloaded() && !strip.Find(each->id)->pinned && each.get() != tab()) unused.push_back(each->id);
    if (unused.empty()) return;
    remove(unused, false);
    invalidate();
}

} // namespace summit::win
