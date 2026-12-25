#include "SyncPreferences.h"
#include "SecretVault.h"
#include "SharedProfile.h"
#include "SyncStores.h"
#include "compat/MobileKit.h"
#include "core/SyncPanel.h"

#include <Button.h>
#include <CheckBox.h>
#include <GroupView.h>
#include <LayoutBuilder.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <SpaceLayoutItem.h>
#include <StringView.h>
#include <TextControl.h>
#include <TextView.h>
#include <Window.h>
#include <map>
#include <utility>
#include <vector>

namespace summit {
namespace {
constexpr uint32 kPress = 'cybt', kDiscard = 'sydc', kVerified = 'cyok', kShowQuestion = 'cykq';
constexpr const char* kKeyringQuestion = "The system is asking whether Summit may use its keyring, where the keys of saved sign-ins are. "
    "Sync goes on when that is answered. The question may be behind other windows.";

class Note final : public BTextView {
public:
    Note(const std::string& text, bool problem)
        : BTextView("sync-description", B_WILL_DRAW), fProblem(problem)
    {
        MakeEditable(false);
        MakeSelectable(false);
        SetWordWrap(true);
        SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
        SetLowUIColor(B_PANEL_BACKGROUND_COLOR);
        SetText(text.c_str());
        UpdateColors();
    }

    void MessageReceived(BMessage* message) override
    {
        BTextView::MessageReceived(message);
        if (message->what == B_COLORS_UPDATED) UpdateColors();
    }

private:
    bool fProblem;
    void UpdateColors()
    {
        rgb_color ink = ui_color(B_PANEL_TEXT_COLOR);
        SetFontAndColor(fProblem ? be_bold_font : be_plain_font, B_FONT_ALL, &ink);
    }
};

class SyncPreferences final : public BGroupView {
public:
    SyncPreferences(std::shared_ptr<SharedProfile> profile, bool mobile)
        : BGroupView("Sync", B_VERTICAL, 0), fProfile(std::move(profile)),
          fPanel(fProfile ? fProfile->Sync() : nullptr), fMobile(mobile)
    {
        SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
        SetFlags(Flags() | B_PULSE_NEEDED);
        if (!fMobile) Refresh();
    }

    ~SyncPreferences() override { DeleteOld(); }

    void AttachedToWindow() override
    {
        BGroupView::AttachedToWindow();
        if (fMobile) Refresh();
        else TargetControls();
    }

    void DetachedFromWindow() override
    {
        ClearFields();
        BGroupView::DetachedFromWindow();
    }

    void Pulse() override
    {
        if (IsHidden()) return;
        Refresh();
        if (fForm) RevealEditor();
    }

    void MessageReceived(BMessage* message) override
    {
        if (message->what == BMobileKit::B_MOBILE_KEYBOARD_CHANGED && fForm) {
            fKeyboard = message->GetBool("visible", true) ? message->GetRect("frame", BRect()) : BRect();
            fActive = nullptr;
            return;
        }
        if (message->what == kDiscard) return DeleteOld();
        if (message->what == kShowQuestion) return ShowKeyringQuestion();
        if (message->what != kPress && message->what != kVerified) {
            BGroupView::MessageReceived(message);
            return;
        }
        if (message->IsSourceRemote() || message->GetUInt32("page", 0) != fGeneration) return;
        if (!fProfile || !fProfile->Sync()) return;
        const std::string action = message->GetString("command", "");
        auto read = [&](const std::string& id) -> std::string {
            if (id == "interval" || id == "provider") {
                if (fPicker) return fPanel.MenuValue(id, fPicker->Selected());
                if (fMenu) return fPanel.MenuValue(id, fMenu->IndexOf(fMenu->FindMarked()));
                return {};
            }
            if (fForm) {
                if (auto it = fFields.find(id); it != fFields.end()) return it->second->Text();
                if (auto it = fSwitches.find(id); it != fSwitches.end()) return it->second->Value() ? "1" : "0";
                return {};
            }
            if (const auto it = fTexts.find(id); it != fTexts.end()) return it->second->Text();
            if (const auto it = fChecks.find(id); it != fChecks.end()) return it->second->Value() == B_CONTROL_ON ? "1" : "0";
            return {};
        };
        const bool enabling = fPanel.NeedsVerification(action, read);
        const auto status = fProfile->Sync()->GetStatus();
        const bool unlock = (action == "sync" || action == "pause" || (action == "save" && fPanel.ChangesCategories(read)))
            && (status.categories & (sync::Logins | sync::Passkeys)) && vault::Locked();
        if (message->what == kPress && (enabling || unlock)) {
            BMessage then(kVerified);
            then.AddString("command", action.c_str());
            then.AddUInt32("page", fGeneration);
            vault::RunWhenAllowed(BMessenger(this), then, BMessage(), "Sync saved sign-ins with your encrypted vault", enabling);
            return;
        }
        fPanel.Press(action, read);
        Refresh();
    }

private:
    std::shared_ptr<SharedProfile> fProfile;
    sync::Panel fPanel;
    const bool fMobile;
    BView* fBody = nullptr;
    std::vector<BView*> fOld;
    BMobileKit::FormView* fForm = nullptr;
    BMobileKit::TextInput* fActive = nullptr;
    BRect fKeyboard, fViewport;
    float fOverlap = 0;
    std::map<std::string, BMobileKit::TextInput*> fFields;
    std::map<std::string, BMobileKit::Switch*> fSwitches;
    BMobileKit::MenuButton* fPicker = nullptr;
    BPopUpMenu* fMenu = nullptr;
    std::map<std::string, BTextControl*> fTexts;
    std::map<std::string, BCheckBox*> fChecks;
    std::vector<BButton*> fButtons;
    uint32 fGeneration = 0;
    bool fWaiting = false; // for the system's keyring question (#768)

    BMessage* Command(const std::string& action)
    {
        auto* message = new BMessage(kPress);
        message->AddString("command", action.c_str());
        message->AddUInt32("page", fGeneration);
        return message;
    }

    void TargetControls()
    {
        if (!Window()) return;
        for (auto* button : fButtons) button->SetTarget(this);
        if (fMenu) fMenu->SetTargetForItems(this);
    }

    void ClearFields()
    {
        for (const auto& field : fTexts) field.second->SetText("");
        for (const auto& field : fFields) field.second->SetText("");
    }

    void RevealEditor()
    {
        // MobileShell can resize the window after its keyboard notice.
        // Only reserve the part still overlapping the final viewport.
        auto* scroller = fForm->Scroller();
        const BRect bounds = scroller->ConvertToScreen(scroller->Bounds());
        const float overlap = fKeyboard.IsValid() && bounds.Intersects(fKeyboard)
            ? bounds.bottom - fKeyboard.top + 1 : 0;
        if (bounds != fViewport || overlap != fOverlap) {
            fActive = nullptr;
            fViewport = bounds;
            fOverlap = overlap;
            scroller->SetContentInsets(0, 0, 0, overlap);
        }
        for (auto& [id, field] : fFields) {
            if (!field->TextView()->IsFocus()) continue;
            if (field == fActive) return;
            fActive = field;
            auto rect = fForm->Content()->ConvertFromScreen(field->ConvertToScreen(field->Bounds()));
            scroller->ScrollToRect(rect.InsetByCopy(0, -be_plain_font->Size()));
            return;
        }
        fActive = nullptr;
    }

    void BuildForm()
    {
        using namespace BMobileKit;
        using K = sync::RowKind;
        fBody = fForm = new FormView("mobile-sync-form");
        fViewport = BRect();
        fForm->SetTarget(BMessenger(this));
        for (const auto& row : fPanel.Rows()) {
            auto* label = row.label.c_str();
            if (row.kind == K::Heading) {
                // Kit 6's titled section sets a BStringView font during
                // Draw(), invalidating the layout on every frame.
                if (&row != &fPanel.Rows().front()) fForm->AddSection();
                auto* heading = fForm->AddHeading(label);
                heading->SetExplicitMinSize(BSize(0, heading->ExplicitMinSize().height));
                heading->SetTruncation(B_TRUNCATE_END);
            } else if (row.kind == K::Note || row.kind == K::Problem) fForm->AddNote(label);
            else if (row.kind == K::Primary || row.kind == K::Button) {
                auto* button = fForm->AddButton(label, Command(row.id),
                    row.id == "forget" ? B_ACTION_DESTRUCTIVE : B_ACTION_DEFAULT);
                button->SetExplicitMinSize(BSize(B_SIZE_UNSET, TargetSize()));
                button->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, TargetSize()));
            } else if (!row.options.empty()) {
                std::vector<const char*> names;
                int32 selected = 0;
                for (const auto& option : row.options) {
                    if (row.value == option.id) selected = names.size();
                    names.push_back(option.label.c_str());
                }
                names.push_back(nullptr);
                fPicker = fForm->AddChoice(label, names.data(), selected, row.kind == K::Provider ? Command(row.id) : nullptr);
            } else if (row.kind == K::Choice) {
                fSwitches.emplace(row.id, fForm->AddSwitch(label, nullptr, row.value == "1"));
            } else {
                if (row.id == "mailbox") {
                    fForm->AddNote("Leave the mailbox password blank unless you set a separate one.");
                    label = "Mailbox password";
                }
                auto* field = fForm->AddTextField(label, "", nullptr, row.value.c_str());
                // The default three-target minimum plus a long provider
                // label can push every switch past the edge of a phone.
                // Allow the single-line editor to scroll within its row.
                field->SetExplicitMinSize(BSize(2 * TargetSize(), TargetSize()));
                KeyboardTraits traits;
                traits.autocorrect = false;
                traits.capitalize = B_CAPITALIZE_NONE;
                traits.secure = row.kind == K::Password;
                if (row.id == "url") traits.type = B_KEYBOARD_URL;
                if (row.id == "code") traits.type = B_KEYBOARD_NUMBER_PAD;
                field->SetKeyboardTraits(traits);
                field->TextView()->SetMaxBytes(4096);
                if (traits.secure) field->TextView()->SetDoesUndo(false);
                fFields.emplace(row.id, field);
            }
        }
        if (fWaiting) {
            fForm->AddNote(kKeyringQuestion);
            auto* button = fForm->AddButton("Show question", new BMessage(kShowQuestion), B_ACTION_DEFAULT);
            button->SetExplicitMinSize(BSize(B_SIZE_UNSET, TargetSize()));
            button->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, TargetSize()));
        }
        fForm->Content()->GroupLayout()->AddItem(BSpaceLayoutItem::CreateGlue(), 1000);
        GroupLayout()->AddView(fForm);
    }

    void DeleteOld()
    {
        for (auto* view : std::exchange(fOld, {})) delete view;
    }

    void Refresh()
    {
        const bool waiting = SyncKeyringWait() > 3000000;
        if (!fPanel.Refresh() && waiting == fWaiting) return;
        fWaiting = waiting;
        ++fGeneration;
        if (fBody) {
            ClearFields();
            fBody->RemoveSelf();
            // Deleted by a later message: a choice in one of its menus may
            // have led here, and BMenuField's destructor waits for the
            // thread that follows the menu, which waits for this window's
            // lock until it finds the field gone from the window.
            fOld.push_back(fBody);
            if (BMessenger(this).SendMessage(kDiscard) != B_OK) DeleteOld();
            fForm = nullptr;
            fActive = nullptr;
            fFields.clear();
            fSwitches.clear();
            fButtons.clear();
            fPicker = nullptr;
            fMenu = nullptr;
            fTexts.clear();
            fChecks.clear();
        }
        if (fMobile) {
            BuildForm();
            return;
        }
        auto* group = new BGroupView("sync-content", B_VERTICAL, B_USE_DEFAULT_SPACING);
        fBody = group;
        fBody->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
        auto body = BLayoutBuilder::Group<>(group);
        body.SetInsets(B_USE_WINDOW_SPACING);
        using K = sync::RowKind;
        BGroupView* actions = nullptr;
        float actionWidth = 0;
        for (const auto& row : fPanel.Rows()) {
            const auto* label = row.label.c_str();
            if (row.kind == K::Primary || row.kind == K::Button) {
                auto* button = new BButton(row.id.c_str(), label, Command(row.id));
                const float width = button->PreferredSize().width + be_plain_font->Size();
                if (!actions || actionWidth + width > 24 * be_plain_font->Size()) {
                    actions = new BGroupView(B_HORIZONTAL);
                    actions->SetExplicitAlignment(BAlignment(B_ALIGN_LEFT, B_ALIGN_VERTICAL_CENTER));
                    body.Add(actions);
                    actionWidth = 0;
                }
                actionWidth += width;
                fButtons.push_back(button);
                actions->GroupLayout()->AddView(button);
                continue;
            }
            actions = nullptr;
            if (row.kind == K::Heading) {
                auto* title = new BStringView("sync-heading", label);
                title->SetFont(be_bold_font);
                title->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
                body.Add(title);
            } else if (row.kind == K::Note || row.kind == K::Problem) {
                body.Add(new Note(row.label, row.kind == K::Problem));
            } else if (!row.options.empty()) {
                fMenu = new BPopUpMenu(row.id.c_str());
                for (const auto& option : row.options) {
                    auto* item = new BMenuItem(option.label.c_str(), Command(row.id));
                    fMenu->AddItem(item);
                    item->SetMarked(row.value == option.id);
                }
                body.Add(new BMenuField(row.id.c_str(), label, fMenu));
            } else if (row.kind == K::Choice) {
                auto* field = new BCheckBox(row.id.c_str(), label, nullptr);
                field->SetValue(row.value == "1" ? B_CONTROL_ON : B_CONTROL_OFF);
                fChecks.emplace(row.id, field);
                body.Add(field);
            } else {
                auto* field = new BTextControl(row.id.c_str(), nullptr, row.value.c_str(), nullptr);
                field->TextView()->SetMaxBytes(4096);
                if (row.kind == K::Password) {
                    field->TextView()->HideTyping(true);
                    field->TextView()->SetDoesUndo(false);
                }
                fTexts.emplace(row.id, field);
                body.AddGroup(B_VERTICAL, B_USE_SMALL_SPACING)
                    .Add(new BStringView("sync-label", label)).Add(field).End();
            }
        }
        if (fWaiting) {
            body.Add(new Note(kKeyringQuestion, true));
            auto* show = new BButton("show-keyring-question", "Show question", new BMessage(kShowQuestion));
            fButtons.push_back(show);
            body.AddGroup(B_HORIZONTAL).Add(show).AddGlue().End();
        }
        body.AddGlue(1000);
        GroupLayout()->AddView(fBody);
        TargetControls();
        if (Parent()) {
            Parent()->ScrollTo(0, 0);
            Parent()->InvalidateLayout();
        }
        if (Window() && !IsHidden() && fTexts.contains("username")) fTexts.at("username")->MakeFocus(true);
    }
};
}

BView* MakeSyncPreferences(std::shared_ptr<SharedProfile> profile)
{
    return new SyncPreferences(std::move(profile), false);
}

BView* MakeMobileSyncPreferences(std::shared_ptr<SharedProfile> profile)
{
    return new SyncPreferences(std::move(profile), true);
}
}
