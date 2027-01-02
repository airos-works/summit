#pragma once

#include "Browser.h"

namespace summit::win {
// Windows' own media controls (#828, SystemMedia.cpp): beside the volume, on
// the lock screen and for the media keys. changed: a tab began or stopped to
// sound, or went. awake: a tab that one of the buttons was just pressed for.
void systemMediaChanged();
bool systemMediaAwake(const Tab&);
void endSystemMedia();
std::wstring clockText(double seconds);

// Media Controls (docs/browser-ui.md): what plays, or was paused, in the
// tabs of a window. The player of a tab is found and driven by the shared
// script (core/MediaControls.h).
class MediaPanel {
public:
    // anchor: the button or the point it opens under, in the screen.
    MediaPanel(Window&, RECT anchor);
    ~MediaPanel();
    // Keys for the panel's controls. True when the message was one.
    static bool key(MSG&);
    // Asks the page of a tab for its player, with a command for it.
    static void ask(Tab&, const char* command = "", int value = 0);
    HWND hwnd() const { return fHwnd; }
    // A tab's sound, title or player changed.
    void refresh();

private:
    enum Part { Rewind, Play, Skip, Mute, Pop, Show, Time, Volume, Parts };
    struct Card {
        int64_t tab = 0;
        HWND parts[Parts] {};
        RECT area {};
    };
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    LRESULT handle(UINT, WPARAM, LPARAM);
    void ask();
    void build();
    void layout();
    void update(Card&, Tab&);
    void paint();
    void paintButton(const DRAWITEMSTRUCT&);
    void act(size_t card, Part);
    int px(int value) const;

    Window& fWindow;
    HWND fHwnd = nullptr, fTip = nullptr;
    RECT fAnchor {};
    int fDpi = 96;
    std::vector<Card> fCards;
};
}
