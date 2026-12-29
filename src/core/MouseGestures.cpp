#include "MouseGestures.h"

#include "Commands.h"

#include <algorithm>
#include <cmath>

namespace summit::mouse {

namespace {
constexpr size_t kMaxPoints = 2048;
bool KnownCommand(const std::string& id) { return id.empty() || commands::Find(id); }
}

const std::vector<Gesture>& DefaultGestures()
{
    static const std::vector<Gesture> kGestures = {
        { "L", "back", "Back" },
        { "R", "forward", "Forward" },
        { "U", "scroll-top", "Top of Page" },
        { "D", "scroll-bottom", "Bottom of Page" },
        { "UD", "reload", "Reload" },
        { "DR", "close-tab", "Close Tab" },
        { "LU", "reopen-closed-tab", "Reopen Closed Tab" },
        { "RU", "new-tab", "New Tab" },
        { "UL", "previous-tab", "Previous Tab" },
        { "UR", "next-tab", "Next Tab" },
    };
    return kGestures;
}

bool ValidStrokes(std::string_view strokes)
{
    if (strokes.empty() || strokes.size() > 2 || strokes.find_first_not_of("LRUD") != std::string_view::npos) return false;
    return strokes.size() == 1 || strokes[0] != strokes[1];
}

std::string CommandForStrokes(const Settings& settings, std::string_view strokes)
{
    if (const auto own = settings.strokes.find(std::string(strokes)); own != settings.strokes.end()) return own->second;
    for (const auto& gesture : DefaultGestures()) if (gesture.strokes == strokes) return std::string(gesture.command);
    return {};
}

std::string CommandForButton(const Settings& settings, int button)
{
    if (button < 4) return {};
    if (const auto own = settings.buttons.find(std::to_string(button)); own != settings.buttons.end()) return own->second;
    return button == 4 ? "back" : button == 5 ? "forward" : "";
}

std::string StrokeArrows(std::string_view strokes)
{
    std::string arrows;
    for (char stroke : strokes)
        arrows += stroke == 'L' ? "\xE2\x86\x90" : stroke == 'U' ? "\xE2\x86\x91" : stroke == 'R' ? "\xE2\x86\x92" : stroke == 'D' ? "\xE2\x86\x93" : "";
    return arrows;
}

const std::vector<std::string>& AllStrokes()
{
    static const std::vector<std::string> kAll = [] {
        const std::string directions = "LRUD";
        std::vector<std::string> all;
        for (char stroke : directions) all.push_back({ stroke });
        for (char first : directions)
            for (char second : directions)
                if (first != second) all.push_back({ first, second });
        return all;
    }();
    return kAll;
}

std::string StrokeWords(std::string_view strokes)
{
    std::string words;
    for (char stroke : strokes) {
        const char* word = stroke == 'L' ? "left" : stroke == 'R' ? "right" : stroke == 'U' ? "up" : stroke == 'D' ? "down" : "";
        words += (words.empty() ? "" : ", then ") + std::string(word);
    }
    if (!words.empty()) words[0] = char(words[0] - 'a' + 'A');
    return words;
}

void SetStrokes(Settings& settings, const std::string& strokes, const std::string& command)
{
    if (!ValidStrokes(strokes)) return;
    settings.strokes.erase(strokes);
    if (CommandForStrokes(settings, strokes) != command) settings.strokes[strokes] = command;
}

void SetButton(Settings& settings, int button, const std::string& command)
{
    if (button < 4 || button > kLastButton) return;
    settings.buttons.erase(std::to_string(button));
    if (CommandForButton(settings, button) != command) settings.buttons[std::to_string(button)] = command;
}

bool Autoscrolls(const Settings& settings, bool middleButtonPastes)
{
    return settings.autoscroll == "on" || (settings.autoscroll != "off" && !middleButtonPastes);
}

void Recognizer::Begin(double x, double y)
{
    *this = Recognizer();
    fActive = true;
    fStart = fAnchor = { x, y };
    fPoints.push_back(fStart);
}

bool Recognizer::Move(double x, double y)
{
    if (!fActive) return false;
    if (fPoints.size() < kMaxPoints) fPoints.push_back({ x, y });
    const double dx = x - fAnchor.first, dy = y - fAnchor.second;
    if (std::max(std::abs(dx), std::abs(dy)) < kStep) return fGesture;
    fGesture = true;
    fAnchor = { x, y };
    // A step at about 45 degrees says nothing: the next one will.
    if (std::max(std::abs(dx), std::abs(dy)) < 1.5 * std::min(std::abs(dx), std::abs(dy))) return true;
    const char stroke = std::abs(dx) > std::abs(dy) ? (dx < 0 ? 'L' : 'R') : (dy < 0 ? 'U' : 'D');
    if (fLost || (!fStrokes.empty() && fStrokes.back() == stroke)) return true;
    if (fStrokes.size() == 2) fLost = true;
    else fStrokes += stroke;
    return true;
}

std::optional<std::string> Recognizer::End(const Settings& settings)
{
    if (!fActive) return std::nullopt;
    fActive = false;
    if (!fGesture) return std::nullopt;
    auto command = Action(settings);
    return command.empty() ? std::nullopt : std::optional(std::move(command));
}

void Recognizer::Cancel()
{
    fActive = false;
    fGesture = true; // no click follows either
    fLost = true;
}

nlohmann::json ToJson(const Settings& settings)
{
    nlohmann::json out = { { "gestures", settings.gestures }, { "historySwipe", settings.historySwipe }, { "wheelZoom", settings.wheelZoom } };
    if (settings.autoscroll != "default") out["autoscroll"] = settings.autoscroll;
    if (!settings.strokes.empty()) out["strokes"] = settings.strokes;
    if (!settings.buttons.empty()) out["buttons"] = settings.buttons;
    return out;
}

Settings FromJson(const nlohmann::json& data)
{
    Settings settings;
    if (!data.is_object()) return settings;
    const auto flag = [&](const char* key, bool& value) {
        if (const auto item = data.find(key); item != data.end() && item->is_boolean()) value = item->get<bool>();
    };
    flag("gestures", settings.gestures);
    flag("historySwipe", settings.historySwipe);
    flag("wheelZoom", settings.wheelZoom);
    if (const auto item = data.find("autoscroll"); item != data.end() && (*item == "on" || *item == "off")) settings.autoscroll = item->get<std::string>();
    const auto read = [&](const char* key, std::map<std::string, std::string>& map, auto valid) {
        const auto item = data.find(key);
        if (item == data.end() || !item->is_object()) return;
        for (const auto& [name, command] : item->items())
            if (map.size() < 32 && command.is_string() && valid(name) && KnownCommand(command.template get<std::string>())) map[name] = command.template get<std::string>();
    };
    read("strokes", settings.strokes, [](const std::string& name) { return ValidStrokes(name); });
    read("buttons", settings.buttons, [](const std::string& name) {
        return !name.empty() && name.size() <= 2 && name.find_first_not_of("0123456789") == std::string::npos && std::stoi(name) >= 4;
    });
    return settings;
}

} // namespace summit::mouse
