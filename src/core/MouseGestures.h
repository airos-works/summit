#pragma once
// Mouse gestures and mouse button shortcuts (#717): strokes drawn with the
// right button held, and commands for the extra buttons. Off by default
// (Profile::mouse, synced). docs/tabs-and-links.md.
//
// How a front end uses it, for a page view of an ordinary, private or Tor
// window when Settings::gestures is on:
//  - Right press over a page: Begin(x, y) and hold the press back from the
//    page. Move while held: Move(x, y); from the first true answer, draw
//    Points() as a trail over the page with Action()'s label.
//  - Release: End(). A command id (core/Commands): run it, and the page gets
//    nothing. nullopt with WasGesture() false: it was a right click, so send
//    the page the press and release now, at the place of the press (the
//    context menu opens as always). nullopt with WasGesture() true: a drawing
//    that means nothing; do nothing.
//  - Escape, another button, a wheel turn or a lost pointer grab: Cancel().
//  - A page holding a pointer lock, or in full screen with its own controls,
//    gets the button as if gestures were off.
#include <nlohmann/json.hpp>

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace summit::mouse {

// Strokes are "L", "R", "U", "D"; a gesture is one or two different ones.
struct Settings {
    bool gestures = false;
    bool historySwipe = false;
    // Strokes -> command id; the defaults with the user's changes ("" turns
    // one off).
    std::map<std::string, std::string> strokes;
    // Buttons past the first three: "4" (usually back), "5" (forward), "6"…
    // -> command id.
    std::map<std::string, std::string> buttons;
    // Middle-click autoscroll (#718): "default" (on where the system pastes
    // nothing with that button: Windows, air/OS), "on", "off".
    std::string autoscroll = "default";
    // Zoom with Ctrl or Command and the wheel (#740).
    bool wheelZoom = true;
    bool operator==(const Settings&) const = default;
};
struct Gesture {
    std::string_view strokes, command, label; // as shipped
};
const std::vector<Gesture>& DefaultGestures();
// What strokes or a button run; "" for nothing.
std::string CommandForStrokes(const Settings&, std::string_view strokes);
std::string CommandForButton(const Settings&, int button);
bool ValidStrokes(std::string_view strokes);
// "↓→" for "DR".
std::string StrokeArrows(std::string_view strokes);
// For the editor of both: every gesture there can be, in words ("Down, then
// right"), and a changed command ("" for nothing). What equals the default
// is not kept, so later defaults reach it.
const std::vector<std::string>& AllStrokes();
std::string StrokeWords(std::string_view strokes);
void SetStrokes(Settings&, const std::string& strokes, const std::string& command);
constexpr int kLastButton = 9;
void SetButton(Settings&, int button, const std::string& command);
bool Autoscrolls(const Settings&, bool middleButtonPastes);

class Recognizer {
public:
    // Logical pixels, whatever the display's scale.
    static constexpr double kStep = 24;
    void Begin(double x, double y);
    // True once this is a drawing and no longer a click.
    bool Move(double x, double y);
    // The strokes so far ("" for none, "?" when they fit no gesture).
    std::string Strokes() const { return fLost ? "?" : fStrokes; }
    // The command the strokes so far would run.
    std::string Action(const Settings& settings) const { return fLost ? std::string() : CommandForStrokes(settings, fStrokes); }
    std::optional<std::string> End(const Settings&);
    void Cancel();
    bool Active() const { return fActive; }
    bool WasGesture() const { return fGesture; }
    const std::vector<std::pair<double, double>>& Points() const { return fPoints; }
    std::pair<double, double> Start() const { return fStart; }

private:
    std::string fStrokes;
    std::vector<std::pair<double, double>> fPoints;
    std::pair<double, double> fStart, fAnchor;
    bool fActive = false, fGesture = false, fLost = false;
};

nlohmann::json ToJson(const Settings&);
Settings FromJson(const nlohmann::json&);

} // namespace summit::mouse
