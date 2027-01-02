// Summit for Linux: how Reader shows articles (#1366, core/ReaderLook.h): the
// choices that the menus and Preferences of both shells list.
#include "Browser.h"
#include "WorldScripts.h"
#include "core/ReaderLook.h"

namespace summit::desktop {

const std::vector<ReaderPart>& ReaderParts()
{
    static const auto parts = [] {
        std::vector<ReaderPart> list { { "theme", "Colors", {} }, { "font", "Font", {} }, { "size", "Text size", {} }, { "width", "Width", {} } };
        for (const auto& each : summit::kReaderThemes)
            list[0].choices.push_back({ each.id, each.label });
        for (const auto& each : summit::kReaderFonts)
            list[1].choices.push_back({ each.id, each.label });
        for (const int size : summit::kReaderSizes)
            list[2].choices.push_back({ std::to_string(size), std::to_string(size) + " %" });
        for (const auto& each : summit::kReaderWidths)
            list[3].choices.push_back({ each.id, each.label });
        return list;
    }();
    return parts;
}

std::string Browser::readerChoice(std::string_view part) const
{
    const auto& look = fProfile.readerLook;
    return part == "theme" ? look.theme : part == "font" ? look.font : part == "width" ? look.width : std::to_string(look.size);
}

void Browser::setReaderChoice(std::string_view part, const std::string& id)
{
    auto look = fProfile.readerLook;
    if (part == "theme")
        look.theme = id;
    else if (part == "font")
        look.font = id;
    else if (part == "width")
        look.width = id;
    else
        look.size = atoi(id.c_str());
    look = summit::CleanReaderLook(look);
    if (look == fProfile.readerLook)
        return;
    fProfile.readerLook = look;
    applyReaderLook();
    saveSoon();
}

// In the articles that are open.
void Browser::applyReaderLook()
{
    const std::string script = summit::ReaderLookScript(fProfile.readerLook);
    for (const auto& window : fWindows)
        for (const auto& tab : window->fTabs)
            if (tab->fView && tab->fReaderActive)
                webkit_web_view_evaluate_javascript(tab->fView, script.c_str(), script.size(), HeldWorld("summit-reader"), nullptr, nullptr, nullptr, nullptr);
}

} // namespace summit::desktop
