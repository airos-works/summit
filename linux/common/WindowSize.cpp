// Summit for Linux: the size a window opens with (#916), as air/OS's. The
// session keeps each window's normal size and whether it was maximized; the
// interfaces say what the person made of it (frameChanged) and never the size
// of a maximized, tiled or full-screen window. docs/browser-ui.md.
#include "Browser.h"

#include <algorithm>
#include <cmath>

namespace summit::desktop {

namespace {

bool ReadFrame(const summit::WindowSession& saved, WindowFrame& frame)
{
    // Nothing a screen of today can have is a damaged file's.
    constexpr float kMost = 32000;
    if (!saved.HasFrame() || !std::all_of(std::begin(saved.frame), std::end(saved.frame), [](float value) { return std::abs(value) <= kMost; }))
        return false;
    frame = { static_cast<int>(saved.frame[0]), static_cast<int>(saved.frame[1]), std::max(320, static_cast<int>(saved.frame[2] - saved.frame[0])),
        std::max(240, static_cast<int>(saved.frame[3] - saved.frame[1])), saved.maximized };
    return true;
}

// The last window of the last session that has one.
bool LastFrame(const std::vector<summit::WindowSession>& windows, WindowFrame& frame)
{
    return std::any_of(windows.rbegin(), windows.rend(), [&](auto& saved) { return ReadFrame(saved, frame); });
}

} // namespace

// The windows whose size others take: not small or private ones, web apps' or
// pop-ups.
bool Window::keepsSize() const
{
    return !fPrivate && !fSmall && fWebApp.empty() && fType == "normal";
}

void Window::frameChanged(int left, int top, int width, int height)
{
    if (width <= 0 || height <= 0)
        return;
    // What an extension or a page asked for is not the person's choice.
    if (fAskedWidth > 0) {
        if (std::abs(width - fAskedWidth) <= 2 && std::abs(height - fAskedHeight) <= 2)
            return;
        fAskedWidth = 0;
    }
    if (left == fFrame.left && top == fFrame.top && width == fFrame.width && height == fFrame.height)
        return;
    fFrame.left = left;
    fFrame.top = top;
    fFrame.width = width;
    fFrame.height = height;
    // Called for every step of a drag.
    if (keepsSize() && !fBrowser->fSaveSource)
        fBrowser->saveSoon();
}

void Window::askSize(double width, double height)
{
    if (!fDelegate || (std::isnan(width) && std::isnan(height)))
        return;
    fAskedWidth = std::isnan(width) ? fFrame.width : std::max(320, static_cast<int>(width));
    fAskedHeight = std::isnan(height) ? fFrame.height : std::max(240, static_cast<int>(height));
    fDelegate->setWindowSize(width, height);
}

void Window::sessionFrame(summit::WindowSession& session) const
{
    if (!keepsSize() || fFrame.width <= 0 || fFrame.height <= 0)
        return;
    session.frame[0] = fFrame.left;
    session.frame[1] = fFrame.top;
    session.frame[2] = fFrame.left + fFrame.width;
    session.frame[3] = fFrame.top + fFrame.height;
    session.maximized = fFrame.maximized;
}

void Window::restoreFrame(const summit::WindowSession& saved)
{
    if (ReadFrame(saved, fFrame) && fDelegate)
        fDelegate->setFrame(fFrame);
}

// A new window is as large as the ordinary one used last. A Tor window never:
// its size would tell sites something of the person's other windows.
void Browser::giveFirstSize(Window& window)
{
    if (window.isTor())
        return;
    const Window* like = fFocused && fFocused != &window && fFocused->keepsSize() ? fFocused : nullptr;
    for (auto& other : fWindows) {
        if (!like && other.get() != &window && other->keepsSize())
            like = other.get();
    }
    WindowFrame last;
    if (like)
        last = like->fFrame;
    else
        LastFrame(fProfile.windows, last);
    // The interface is made after this and asks for it.
    window.fFrame.width = last.width;
    window.fFrame.height = last.height;
}

// The first ordinary window of a start that does not bring the last session
// back: also maximized, and in its place.
void Browser::takeLastFrame(Window& window)
{
    if (!window.keepsSize() || std::any_of(fWindows.begin(), fWindows.end(), [&](auto& other) { return other.get() != &window && other->keepsSize(); }))
        return;
    if (LastFrame(fProfile.windows, window.fFrame) && window.fDelegate)
        window.fDelegate->setFrame(window.fFrame);
}

} // namespace summit::desktop
