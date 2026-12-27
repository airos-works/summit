#if SUMMIT_MODERN_WEBKIT
#include "MousePreferences.h"
#include "FontSize.h"

#include "BrowserWindow.h"
#include "Messages.h"
#include "ProfileCheckBox.h"
#include "SharedProfile.h"
#include "core/Commands.h"
#include "core/MouseGestures.h"
#include "core/Profile.h"
#include <Button.h>
#include <CheckBox.h>
#include <LayoutBuilder.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <StringView.h>
#include <interface/ColumnListView.h>
#include <interface/ColumnTypes.h>
#include <algorithm>
#include <vector>

namespace summit {
namespace {
constexpr uint32 kGesturesToggled = 'mpgt', kSelected = 'mpsl', kChosen = 'mpch', kReset = 'mprs';

// Every drawing and button there is, those with a command as shipped first.
const std::vector<std::string>& Inputs()
{
    static const std::vector<std::string> inputs = [] {
        std::vector<std::string> list;
        for (const auto& gesture : mouse::DefaultGestures()) list.emplace_back(gesture.strokes);
        for (const char first : { 'L', 'R', 'U', 'D' })
            for (const char second : { 'L', 'R', 'U', 'D' }) {
                const std::string strokes { first, second };
                if (mouse::ValidStrokes(strokes) && std::find(list.begin(), list.end(), strokes) == list.end()) list.push_back(strokes);
            }
        for (const char* button : { "4", "5", "6", "7", "8" }) list.emplace_back(button);
        return list;
    }();
    return inputs;
}

bool IsButton(const std::string& input) { return !input.empty() && input[0] >= '0' && input[0] <= '9'; }

std::string InputLabel(const std::string& input)
{
    if (IsButton(input)) return "Mouse button " + input;
    std::string text = mouse::StrokeArrows(input) + "  ";
    for (size_t i = 0; i < input.size(); ++i) {
        const char* word = input[i] == 'L' ? "left" : input[i] == 'R' ? "right" : input[i] == 'U' ? "up" : "down";
        text += (i ? ", then " : "") + std::string(word);
    }
    return text;
}

std::string CommandOf(const mouse::Settings& settings, const std::string& input)
{
    return IsButton(input) ? mouse::CommandForButton(settings, std::atoi(input.c_str())) : mouse::CommandForStrokes(settings, input);
}
}

MousePreferences::MousePreferences(std::shared_ptr<SharedProfile> profile)
    : BGroupView("mouse", B_VERTICAL, 8)
    , fProfile(std::move(profile))
{
    auto* title = new BStringView("mouse-title", "Mouse");
    title->SetFont(be_bold_font);
    fGestures = new BCheckBox("mouse-gestures", "Draw gestures with the right button held", new BMessage(kGesturesToggled));
    auto* hint = new BStringView("mouse-hint", "A right click without drawing opens the menu, as always.");
    hint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    fList = new BColumnListView("mouse-list", B_NAVIGABLE, B_FANCY_BORDER, true);
    fList->AddColumn(new BStringColumn("Gesture or button", Scaled(220), Scaled(80), Scaled(400), B_TRUNCATE_END), 0);
    fList->AddColumn(new BStringColumn("Command", Scaled(280), Scaled(80), Scaled(500), B_TRUNCATE_END), 1);
    fList->SetSortingEnabled(false);
    fList->SetSelectionMode(B_SINGLE_SELECTION_LIST);
    fList->SetSelectionMessage(new BMessage(kSelected));
    fList->SetExplicitMinSize(ScaledListSize(470, 170));
    auto* menu = new BPopUpMenu("command");
    std::vector<std::pair<std::string, std::string>> all;
    for (const auto& command : commands::All())
        if (!commands::IsSettings(command) && HasCommand(command.id)) all.emplace_back(command.label, command.id);
    std::sort(all.begin(), all.end());
    all.insert(all.begin(), { "Nothing", "" });
    for (const auto& [label, id] : all) {
        auto* message = new BMessage(kChosen);
        message->AddString("command", id.c_str());
        menu->AddItem(new BMenuItem(label.c_str(), message));
    }
    fCommand = new BMenuField("mouse-command", "Command:", menu);
    fReset = new BButton("mouse-reset", "Restore defaults", new BMessage(kReset));
    BLayoutBuilder::Group<>(this)
        .Add(title)
        .AddGroup(B_VERTICAL, 8).SetInsets(12, 0, 0, 0)
        .Add(fGestures)
        .Add(hint)
        .Add(new ProfileCheckBox("history-swipe", "Swipe with two fingers to go back or forward", fProfile,
            [](const Profile& profile) { return profile.mouse.historySwipe; },
            [](Profile& profile, bool on) { profile.mouse.historySwipe = on; }))
        .Add(new ProfileCheckBox("command-wheel-zoom", "Zoom the page with Command and the mouse wheel", fProfile,
            [](const Profile& profile) { return profile.mouse.wheelZoom; },
            [](Profile& profile, bool on) { profile.mouse.wheelZoom = on; }))
        .Add(new ProfileCheckBox("middle-scroll", "Scroll by pressing the middle button on a page", fProfile,
            [](const Profile& profile) { return mouse::Autoscrolls(profile.mouse, false); },
            [](Profile& profile, bool on) { profile.mouse.autoscroll = on ? "on" : "off"; }))
        .Add(fList)
        .AddGroup(B_HORIZONTAL, 8).Add(fCommand).AddGlue().Add(fReset).End()
        .End();
    for (const auto& input : Inputs()) {
        auto* row = new BRow();
        row->SetField(new BStringField(InputLabel(input).c_str()), 0);
        row->SetField(new BStringField(""), 1);
        fList->AddRow(row);
    }
}

void MousePreferences::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    fGestures->SetTarget(this);
    fReset->SetTarget(this);
    fList->SetTarget(this);
    fCommand->Menu()->SetTargetForItems(this);
    fProfile->AddListener(BMessenger(this));
    ShowSettings();
}

void MousePreferences::DetachedFromWindow()
{
    fProfile->RemoveListener(BMessenger(this));
    BGroupView::DetachedFromWindow();
}

std::string MousePreferences::Selected() const
{
    auto* row = fList->CurrentSelection();
    const int32 index = row ? fList->IndexOf(row) : -1;
    return index >= 0 && size_t(index) < Inputs().size() ? Inputs()[index] : std::string();
}

void MousePreferences::ShowSettings()
{
    const auto settings = fProfile->Read([](const Profile& profile) { return profile.mouse; });
    fGestures->SetValue(settings.gestures ? B_CONTROL_ON : B_CONTROL_OFF);
    for (int32 i = 0; i < fList->CountRows(); ++i) {
        const auto* command = commands::Find(CommandOf(settings, Inputs()[i]));
        auto* row = fList->RowAt(i);
        row->SetField(new BStringField(command ? std::string(command->label).c_str() : "Nothing"), 1);
        fList->UpdateRow(row);
    }
    fReset->SetEnabled(!settings.strokes.empty() || !settings.buttons.empty());
    ShowSelected();
}

void MousePreferences::ShowSelected()
{
    const auto input = Selected();
    fCommand->SetEnabled(!input.empty());
    const auto current = input.empty() ? std::string()
        : CommandOf(fProfile->Read([](const Profile& profile) { return profile.mouse; }), input);
    for (int32 i = 0; auto* item = fCommand->Menu()->ItemAt(i); ++i)
        if (current == item->Message()->GetString("command", "")) item->SetMarked(true);
}

void MousePreferences::MessageReceived(BMessage* message)
{
    auto change = [&](auto&& edit) {
        fProfile->Change([&](Profile& profile) -> uint32 {
            edit(profile.mouse);
            return SharedProfile::kSettingsChanged;
        });
    };
    switch (message->what) {
    case kProfileChanged:
        if (message->GetUInt32("changes", 0) & SharedProfile::kSettingsChanged) ShowSettings();
        break;
    case kSelected: ShowSelected(); break;
    case kGesturesToggled: change([&](mouse::Settings& settings) { settings.gestures = fGestures->Value() == B_CONTROL_ON; }); break;
    case kReset:
        change([](mouse::Settings& settings) {
            settings.strokes.clear();
            settings.buttons.clear();
        });
        break;
    case kChosen: {
        const auto input = Selected();
        if (input.empty()) break;
        const std::string command = message->GetString("command", "");
        change([&](mouse::Settings& settings) {
            auto& own = IsButton(input) ? settings.buttons : settings.strokes;
            own.erase(input);
            // What it does as shipped needs no entry.
            if (CommandOf(settings, input) != command) own[input] = command;
        });
        break;
    }
    default: BGroupView::MessageReceived(message);
    }
}

} // namespace summit
#endif
