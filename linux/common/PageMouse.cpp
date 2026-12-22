#include "PageMouse.h"

#include "Browser.h"
#include "core/Commands.h"

namespace summit::desktop {

namespace {

const summit::mouse::Settings& MouseSettings()
{
    return Browser::shared().profile().mouse;
}

// Not a video's or a game's full screen, which use the buttons themselves,
// nor the Web Inspector's view.
bool GesturesOver(WebKitWebView* view)
{
    if (!view || !MouseSettings().gestures)
        return false;
    for (const auto& window : Browser::shared().windows())
        for (const auto& tab : window->tabs())
            if (tab->view() == view)
                return !window->pageFullscreen();
    return false;
}

} // namespace

bool PageMouse::pressed(WebKitWebView* view, unsigned button, double x, double y)
{
    if (button > 7)
        return true;
    if (fRecognizer.Active()) {
        cancel();
        return true;
    }
    fSwallow = false;
    if (button != 3 || !GesturesOver(view))
        return false;
    fRecognizer.Begin(x, y);
    return true;
}

bool PageMouse::moved(double x, double y)
{
    if (!fRecognizer.Active())
        return false;
    fRecognizer.Move(x, y);
    return true;
}

PageMouse::Release PageMouse::released(unsigned button)
{
    Release release;
    if (button > 7) {
        release.taken = true;
        release.command = summit::mouse::CommandForButton(MouseSettings(), int(button) - 4);
        return release;
    }
    if (button != 3)
        return release;
    if (std::exchange(fSwallow, false)) {
        release.taken = true;
        return release;
    }
    if (!fRecognizer.Active())
        return release;
    release.taken = true;
    std::tie(release.x, release.y) = fRecognizer.Start();
    if (auto command = fRecognizer.End(MouseSettings()))
        release.command = *command;
    else
        release.click = !fRecognizer.WasGesture();
    return release;
}

bool PageMouse::cancel()
{
    if (!fRecognizer.Active())
        return false;
    fRecognizer.Cancel();
    fSwallow = true;
    return true;
}

std::string PageMouse::label() const
{
    const auto strokes = fRecognizer.Strokes();
    const auto* command = summit::commands::Find(fRecognizer.Action(MouseSettings()));
    return summit::mouse::StrokeArrows(strokes) + (command ? " " + std::string(command->label) : "");
}

} // namespace summit::desktop
