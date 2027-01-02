// Preferences › Shortcuts (ShortcutsPreferences.h, #642).
#if SUMMIT_MODERN_WEBKIT
#include "ShortcutsPreferences.h"
#include "FontSize.h"
#include "ExtensionInstaller.h"
#include "ExtensionShortcuts.h"
#include "LossAlert.h"
#include "Messages.h"
#include "MousePreferences.h"
#include "ScrollingPanel.h"
#include "SharedProfile.h"
#include "ShortcutKeys.h"
#include "core/Commands.h"
#include "core/Profile.h"
#include "core/Shortcuts.h"
#include <Alert.h>
#include <Button.h>
#include <LayoutBuilder.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <StringView.h>
#include <TextControl.h>
#include <interface/ColumnListView.h>
#include <interface/ColumnTypes.h>
#include <algorithm>
#include <cctype>

namespace summit {
namespace {
constexpr uint32 kSearchChanged = 'scsr', kSelected = 'scsl', kRecord = 'scrc', kClear = 'sccl', kReset = 'scrs',
    kResetAll = 'scra', kResetAllConfirmed = 'scrb', kPolicyChosen = 'scpo', kOpenExtensionShortcuts = 'scex',
    kArcPreset = 'scar', kArcConfirmed = 'scac';
enum { kCommandColumn, kKeysColumn, kPolicyColumn };

class ShortcutRow final : public BRow {
public:
    ShortcutRow(std::string id, bool extension) : id(std::move(id)), extension(extension) { }
    std::string id;
    bool extension;
};

const char* PolicyLabel(shortcuts::Policy policy)
{
    switch (policy) {
    case shortcuts::Policy::Browser: return "Summit's command";
    case shortcuts::Policy::Page: return "The page's";
    case shortcuts::Policy::Ask: return "The page's; press again for Summit's";
    }
    return "";
}

std::string Lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
    return text;
}

// An extension's keys as the registry writes them, to compare.
std::string RegistryKeys(const ExtensionShortcutKeys& keys)
{
    if (!(keys.modifiers & ExtensionShortcutKeys::Command) || keys.key >= 0x100) return {};
    std::string text = "Mod+";
    if (keys.modifiers & ExtensionShortcutKeys::Shift) text += "Shift+";
    if (keys.modifiers & ExtensionShortcutKeys::Control) text += "Ctrl+";
    return shortcuts::Normalize(text + std::string(1, static_cast<char>(keys.key)));
}

// What "Use Arc’s shortcuts" changes and leaves out, before it does (#1373).
class PresetWindow final : public BWindow {
public:
    PresetWindow(const shortcuts::PresetPlan& plan, BWindow* owner, BMessenger target)
        : BWindow(BRect(0, 0, 200, 200), "Use Arc’s shortcuts", B_TITLED_WINDOW_LOOK, B_MODAL_SUBSET_WINDOW_FEEL,
              B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE), fTarget(target)
    {
        AddToSubset(owner);
        auto list = [](const char* name, std::initializer_list<std::pair<const char*, float>> columns, float height) {
            auto* view = new BColumnListView(name, B_NAVIGABLE, B_FANCY_BORDER, true);
            int32 index = 0;
            float width = 0;
            for (const auto& [title, size] : columns) {
                view->AddColumn(new BStringColumn(title, Scaled(size), Scaled(60), Scaled(700), B_TRUNCATE_END), index++);
                width += size + 10;
            }
            view->SetSortingEnabled(false);
            view->SetExplicitMinSize(ScaledListSize(width, height));
            return view;
        };
        auto keys = [](const std::string& text) { return text.empty() ? std::string("None") : ShortcutKeysLabel(text); };
        auto label = [](const std::string& id) { const auto* command = commands::Find(id); return std::string(command ? command->label : id); };
        auto* changes = list("arc-changes", {{"Command", 280}, {"Keys now", 170}, {"New keys", 170}}, 230);
        for (const auto& change : plan.changes) {
            auto* row = new BRow;
            row->SetField(new BStringField(label(change.id).c_str()), 0);
            row->SetField(new BStringField(keys(change.from).c_str()), 1);
            row->SetField(new BStringField(keys(change.to).c_str()), 2);
            changes->AddRow(row);
        }
        auto* left = list("arc-left", {{"Command", 160}, {"Keys in Arc", 130}, {"Why", 340}}, 130);
        for (const auto& one : plan.left) {
            auto* row = new BRow;
            row->SetField(new BStringField(label(one.id).c_str()), 0);
            row->SetField(new BStringField((one.keys.starts_with("Mod+") ? ShortcutKeysLabel(one.keys) : one.keys).c_str()), 1);
            row->SetField(new BStringField(one.why.c_str()), 2);
            left->AddRow(row);
        }
        auto* use = new BButton("arc-use", "Use these keys", new BMessage(kArcConfirmed));
        use->SetEnabled(!plan.changes.empty());
        BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
            .SetInsets(B_USE_WINDOW_SPACING)
            .Add(new BStringView("arc-changes-title", plan.changes.empty() ? "These commands have Arc’s keys already." : "These commands get other keys:"))
            .Add(changes, 2)
            .Add(new BStringView("arc-left-title", plan.left.empty() ? "Nothing is left out." : "Left out, because something else needs the keys:"))
            .Add(left, 1)
            .AddGroup(B_HORIZONTAL).AddGlue().Add(new BButton("arc-cancel", "Cancel", new BMessage(B_QUIT_REQUESTED))).Add(use).End();
        use->MakeDefault(true);
        changes->MakeFocus(true);
        CenterIn(owner->Frame());
    }
    void MessageReceived(BMessage* message) override
    {
        if (message->what != kArcConfirmed) return BWindow::MessageReceived(message);
        fTarget.SendMessage(message);
        PostMessage(B_QUIT_REQUESTED);
    }
private:
    BMessenger fTarget;
};
}

ShortcutsPreferences::ShortcutsPreferences(BMessenger owner, std::shared_ptr<SharedProfile> profile)
    : BGroupView("Shortcuts", B_VERTICAL, 8), fOwner(owner), fProfile(std::move(profile))
{
    auto* title = new BStringView("shortcuts-title", "Keyboard shortcuts");
    title->SetFont(be_bold_font);
    auto hint = [](const char* name, const char* text) {
        auto* view = new BStringView(name, text);
        view->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
        return view;
    };
    fSearch = new BTextControl("shortcuts-search", "Search:", "", nullptr);
    fSearch->SetModificationMessage(new BMessage(kSearchChanged));
    fList = new BColumnListView("shortcuts-list", B_NAVIGABLE, B_FANCY_BORDER, true);
    fList->AddColumn(new BStringColumn("Command", Scaled(230), Scaled(80), Scaled(500), B_TRUNCATE_END), kCommandColumn);
    fList->AddColumn(new BStringColumn("Keys", Scaled(130), Scaled(60), Scaled(300), B_TRUNCATE_END), kKeysColumn);
    fList->AddColumn(new BStringColumn("When a page uses them", Scaled(220), Scaled(80), Scaled(500), B_TRUNCATE_END), kPolicyColumn);
    fList->SetSelectionMessage(new BMessage(kSelected));
    fList->SetInvocationMessage(new BMessage(kRecord));
    fList->SetExplicitMinSize(ScaledListSize(560, 260));
    fRecord = new BButton("shortcuts-record", "Record keys…", new BMessage(kRecord));
    fClear = new BButton("shortcuts-clear", "Clear", new BMessage(kClear));
    fReset = new BButton("shortcuts-reset", "Reset", new BMessage(kReset));
    fResetAll = new BButton("shortcuts-reset-all", "Reset all…", new BMessage(kResetAll));
    fArc = new BButton("shortcuts-arc", "Use Arc’s shortcuts…", new BMessage(kArcPreset));
    fExtensions = new BButton("shortcuts-extensions", "Extension shortcuts…", new BMessage(kOpenExtensionShortcuts));
    auto* policies = new BPopUpMenu("—");
    for (auto policy : { shortcuts::Policy::Browser, shortcuts::Policy::Ask, shortcuts::Policy::Page }) {
        auto* message = new BMessage(kPolicyChosen);
        message->AddString("policy", std::string(shortcuts::PolicyName(policy)).c_str());
        policies->AddItem(new BMenuItem(PolicyLabel(policy), message));
    }
    fPolicy = new BMenuField("shortcuts-policy", "When a page uses the keys:", policies);
    fStatus = hint("shortcuts-status", "");
    fStatus->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    fStatus->SetTruncation(B_TRUNCATE_END);
    BLayoutBuilder::Group<>(this)
        .SetInsets(18)
        .Add(title)
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(hint("shortcuts-hint", "Pages get Command keys first, as in other browsers. For each command, choose whether"))
            .Add(hint("shortcuts-hint2", "Summit keeps its keys, or the page has them and pressing them again within 3 seconds runs Summit's."))
            .Add(hint("shortcuts-address", ("In the address field, " + ExtensionShortcuts::CommandKeyName() + "+Enter opens in a new tab, and "
                + ExtensionShortcuts::ControlKeyName() + "+Enter puts www. and .com around a word.").c_str()))
            .Add(fSearch)
            .Add(fList)
            .AddGroup(B_HORIZONTAL, 8).Add(fRecord).Add(fClear).Add(fReset).AddGlue().Add(fArc).Add(fResetAll).End()
            .AddGroup(B_HORIZONTAL, 8).Add(fPolicy).AddGlue().Add(fExtensions).End()
            .Add(fStatus)
        .End()
        .Add(new MousePreferences(fProfile))
        .AddGlue();
}

void ShortcutsPreferences::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    for (BControl* control : { static_cast<BControl*>(fSearch), static_cast<BControl*>(fRecord), static_cast<BControl*>(fClear),
             static_cast<BControl*>(fReset), static_cast<BControl*>(fResetAll), static_cast<BControl*>(fArc), static_cast<BControl*>(fExtensions) })
        control->SetTarget(this);
    fPolicy->Menu()->SetTargetForItems(this);
    fList->SetTarget(this);
    if (fProfile) fProfile->AddListener(BMessenger(this));
    Refresh();
}

void ShortcutsPreferences::DetachedFromWindow()
{
    if (fProfile) fProfile->RemoveListener(BMessenger(this));
    BGroupView::DetachedFromWindow();
}

std::string ShortcutsPreferences::SelectedCommand() const
{
    auto* row = dynamic_cast<ShortcutRow*>(fList->CurrentSelection());
    return row && !row->extension ? row->id : std::string();
}

bool ShortcutsPreferences::SelectedExtension() const
{
    auto* row = dynamic_cast<ShortcutRow*>(fList->CurrentSelection());
    return row && row->extension;
}

void ShortcutsPreferences::Refresh()
{
    if (!fProfile) return;
    const auto settings = fProfile->Read([](const Profile& profile) { return profile.shortcuts; });
    std::string selected;
    if (auto* row = dynamic_cast<ShortcutRow*>(fList->CurrentSelection())) selected = row->id;
    const std::string search = Lower(fSearch->Text());
    auto matches = [&](const std::string& text, const std::string& keys) {
        return search.empty() || Lower(text).find(search) != std::string::npos || Lower(keys).find(search) != std::string::npos;
    };
    fList->Clear();
    ShortcutRow* select = nullptr;
    auto add = [&](ShortcutRow* row, const std::string& label, const std::string& keys, const std::string& policy) {
        row->SetField(new BStringField(label.c_str()), kCommandColumn);
        row->SetField(new BStringField(keys.c_str()), kKeysColumn);
        row->SetField(new BStringField(policy.c_str()), kPolicyColumn);
        fList->AddRow(row);
        if (row->id == selected) select = row;
    };
    for (const auto* command : shortcuts::Editable()) {
        if (!HasShortcutRow(command->id)) continue;
        const std::string keys = shortcuts::ShortcutFor(settings, command->id);
        const std::string label = keys.empty() ? "None" : ShortcutKeysLabel(keys);
        const std::string text = std::string(command->label) + (shortcuts::Customized(settings, command->id) ? " (changed)" : "");
        if (!matches(std::string(command->label) + " " + std::string(command->synonyms), label)) continue;
        add(new ShortcutRow(std::string(command->id), false), text, label, PolicyLabel(shortcuts::PolicyFor(settings, command->id)));
    }
    for (const auto& binding : ExtensionShortcuts::Default().Bindings()) {
        const std::string label = ExtensionDisplayText(binding.extensionName) + ": "
            + ExtensionDisplayText(binding.description.empty() ? binding.command : binding.description);
        const std::string keys = binding.keys ? ExtensionShortcuts::Label(*binding.keys) : "None";
        if (!matches(label, keys)) continue;
        add(new ShortcutRow(binding.extension + "\n" + binding.command, true), label, keys,
            binding.conflict.empty() ? "Extension" : binding.conflict);
    }
    if (select) {
        fList->AddToSelection(select);
        fList->ScrollTo(select);
    }
    Render();
}

void ShortcutsPreferences::ShowCommand(const std::string& id)
{
    // An older search on the page could hide it.
    if (*fSearch->Text()) fSearch->SetText("");
    Refresh();
    for (int32 i = 0; auto* row = fList->RowAt(i); ++i) {
        const auto* command = dynamic_cast<ShortcutRow*>(row);
        if (!command || command->extension || command->id != id) continue;
        fList->DeselectAll();
        fList->SetFocusRow(row, true);
        fList->ScrollTo(row);
        fList->MakeFocus(true);
        ShowInPanel(fList);
        return;
    }
}

void ShortcutsPreferences::Render()
{
    const std::string id = SelectedCommand();
    const auto settings = fProfile ? fProfile->Read([](const Profile& profile) { return profile.shortcuts; }) : Profile::ShortcutSettings();
    fRecord->SetEnabled(!id.empty() && !fCapturing);
    fClear->SetEnabled(!id.empty() && !fCapturing && !shortcuts::ShortcutFor(settings, id).empty());
    fReset->SetEnabled(!id.empty() && !fCapturing
        && (shortcuts::Customized(settings, id) || settings.policies.contains(id)));
    fResetAll->SetEnabled(!fCapturing && (!settings.keys.empty() || !settings.policies.empty()));
    fArc->SetEnabled(!fCapturing);
    fPolicy->SetEnabled(!id.empty() && !fCapturing);
    if (!id.empty()) {
        const std::string policy(shortcuts::PolicyName(shortcuts::PolicyFor(settings, id)));
        for (int32 i = 0; auto* item = fPolicy->Menu()->ItemAt(i); ++i)
            item->SetMarked(policy == item->Message()->GetString("policy", ""));
    }
    fExtensions->SetEnabled(!ExtensionShortcuts::Default().Bindings().empty());
}

void ShortcutsPreferences::Save(const std::string& id, const std::string& keys)
{
    shortcuts::Assignment result;
    fProfile->Change([&](Profile& profile) -> uint32 {
        const auto before = profile.shortcuts;
        result = shortcuts::Assign(profile.shortcuts, id, keys);
        if (profile.shortcuts == before) return 0;
        return SharedProfile::kSettingsChanged;
    });
    if (!result.ok) {
        fStatus->SetText(result.error.c_str());
        return;
    }
    const auto* command = commands::Find(id);
    std::string text = keys.empty() ? std::string(command ? command->label : "") + " has no keys now."
                                     : "Saved: " + ShortcutKeysLabel(keys) + " for " + std::string(command ? command->label : "") + ".";
    if (const auto* other = commands::Find(result.takenFrom)) text += " Removed from " + std::string(other->label) + ".";
    for (const auto& binding : ExtensionShortcuts::Default().Bindings())
        if (!keys.empty() && binding.keys && RegistryKeys(*binding.keys) == shortcuts::Normalize(keys))
            text += " " + ExtensionDisplayText(binding.extensionName) + " no longer gets these keys.";
    fStatus->SetText(text.c_str());
    Refresh();
}

void ShortcutsPreferences::Capture(const BMessage& keyDown)
{
    const std::string id = SelectedCommand();
    const char* bytes = keyDown.GetString("bytes", "");
    const uint32 modifiers = keyDown.GetInt32("modifiers", 0);
    if (id.empty() || keyDown.what != B_KEY_DOWN) return;
    const bool plain = !(modifiers & (B_COMMAND_KEY | B_CONTROL_KEY | B_OPTION_KEY | B_SHIFT_KEY));
    if (plain && bytes[0] == B_ESCAPE) {
        fCapturing = false;
        fStatus->SetText("The keys were not changed.");
        Render();
        return;
    }
    if (plain && bytes[0] == B_BACKSPACE) {
        fCapturing = false;
        Save(id, "");
        Render();
        return;
    }
    if (!bytes[0]) return;
    const std::string keys = ShortcutKeysOf(keyDown);
    if (keys.empty() || !ShortcutKeysForMenu(keys)) {
        fStatus->SetText(("Hold " + ExtensionShortcuts::CommandKeyName() + " with a letter, a digit or another key (Shift, "
            + ExtensionShortcuts::OptionKeyName() + " and " + ExtensionShortcuts::ControlKeyName() + " if you like); "
            "Escape keeps the keys, Backspace clears them.").c_str());
        return;
    }
    if (const auto kept = shortcuts::KeptFor(keys); !kept.empty()) {
        fStatus->SetText((ShortcutKeysLabel(keys) + " is kept for " + std::string(kept) + ". Press other keys.").c_str());
        return;
    }
    fCapturing = false;
    Save(id, keys);
    Render();
}

void ShortcutsPreferences::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kProfileChanged:
        if (message->GetUInt32("changes", 0) & SharedProfile::kSettingsChanged) Refresh();
        return;
    case kSearchChanged:
        Refresh();
        return;
    case kSelected:
        fCapturing = false;
        if (const std::string id = SelectedCommand(); !id.empty()) {
            const auto settings = fProfile->Read([](const Profile& profile) { return profile.shortcuts; });
            const std::string keys = shortcuts::ShortcutFor(settings, id);
            fStatus->SetText(keys.empty() ? "No keys. Record keys gives it some." : "");
        } else if (SelectedExtension()) {
            fStatus->SetText("Extensions' keys are changed in Extension shortcuts. Summit's keys come first.");
        }
        Render();
        return;
    case kRecord:
        if (SelectedExtension()) {
            Looper()->PostMessage(kOpenExtensionShortcuts, this);
            return;
        }
        if (const std::string id = SelectedCommand(); !id.empty()) {
            fCapturing = true;
            const auto* command = commands::Find(id);
            fStatus->SetText(("Press the new keys for " + std::string(command ? command->label : id)
                + ". Escape keeps them, Backspace clears them.").c_str());
            Render();
        }
        return;
    case kClear:
        if (const std::string id = SelectedCommand(); !id.empty()) Save(id, "");
        return;
    case kReset:
        if (const std::string id = SelectedCommand(); !id.empty()) {
            fProfile->Change([&](Profile& profile) -> uint32 {
                const auto before = profile.shortcuts;
                shortcuts::Reset(profile.shortcuts, id);
                if (profile.shortcuts == before) return 0;
        return SharedProfile::kSettingsChanged;
            });
            fStatus->SetText("Back to Summit's keys for this command.");
            Refresh();
        }
        return;
    case kResetAll: {
        auto* alert = LossAlert("Reset all", "Give every command Summit's keys and choices again?", "Reset all");
        alert->Go(new BInvoker(new BMessage(kResetAllConfirmed), this));
        return;
    }
    case kResetAllConfirmed:
        if (message->GetInt32("which", 0) != 1) return;
        fProfile->Change([](Profile& profile) -> uint32 {
            if (profile.shortcuts.keys.empty() && profile.shortcuts.policies.empty()) return 0;
            shortcuts::ResetAll(profile.shortcuts);
            return SharedProfile::kSettingsChanged;
        });
        fStatus->SetText("Every command has Summit's keys again.");
        Refresh();
        return;
    case kArcPreset: {
        const auto plan = shortcuts::PlanArcPreset(fProfile->Read([](const Profile& profile) { return profile.shortcuts; }), HasShortcutRow);
        (new PresetWindow(plan, Window(), BMessenger(this)))->Show();
        return;
    }
    case kArcConfirmed:
        // Planned again: what the window listed, unless the keys changed since.
        fProfile->Change([](Profile& profile) -> uint32 {
            auto plan = shortcuts::PlanArcPreset(profile.shortcuts, HasShortcutRow);
            if (plan.settings == profile.shortcuts) return 0;
            profile.shortcuts = std::move(plan.settings);
            return SharedProfile::kSettingsChanged;
        });
        fStatus->SetText("Commands have Arc’s keys now. Reset all goes back to Summit’s.");
        Refresh();
        return;
    case kPolicyChosen:
        if (const std::string id = SelectedCommand(); !id.empty()) {
            const auto policy = shortcuts::ParsePolicy(message->GetString("policy", ""));
            if (!policy) return;
            fProfile->Change([&](Profile& profile) -> uint32 {
                const auto before = profile.shortcuts;
                shortcuts::SetPolicy(profile.shortcuts, id, *policy);
                if (profile.shortcuts == before) return 0;
        return SharedProfile::kSettingsChanged;
            });
            Refresh();
        }
        return;
    case kOpenExtensionShortcuts: {
        BMessage show(kShowExtensionShortcuts);
        show.AddBool("from_preferences", true);
        fOwner.SendMessage(&show);
        return;
    }
    }
    BGroupView::MessageReceived(message);
}
}
#endif
