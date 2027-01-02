#pragma once
// Preferences › Shortcuts (#642, docs/browser-ui.md "Keyboard shortcuts"):
// every command of the registry (core/Commands.h) with its keys and what
// happens when a page uses them, searchable; record new keys, clear, reset
// one or all, with conflicts and the system's keys explained. Extensions'
// commands are listed too and changed in their own window.
#if SUMMIT_MODERN_WEBKIT
#include <GroupView.h>
#include <Messenger.h>
#include <memory>
#include <string>

class BButton;
class BColumnListView;
class BMenuField;
class BStringView;
class BTextControl;
namespace summit {
class SharedProfile;
class ShortcutsPreferences final : public BGroupView {
public:
    ShortcutsPreferences(BMessenger owner, std::shared_ptr<SharedProfile> profile);
    void AttachedToWindow() override;
    void DetachedFromWindow() override;
    void MessageReceived(BMessage*) override;
    // While recording, the window gives every key press here (Command keys
    // would otherwise run the window's shortcuts).
    bool Capturing() const { return fCapturing; }
    void Capture(const BMessage& keyDown);
    // Selects a command's row and shows it, for Preferences' search (#1275).
    void ShowCommand(const std::string& id);

private:
    void Refresh();
    void Render();
    std::string SelectedCommand() const;
    bool SelectedExtension() const;
    void Save(const std::string& id, const std::string& keys);
    BMessenger fOwner;
    std::shared_ptr<SharedProfile> fProfile;
    BTextControl* fSearch;
    BColumnListView* fList;
    BButton* fRecord;
    BButton* fClear;
    BButton* fReset;
    BButton* fResetAll;
    BButton* fArc;
    BButton* fExtensions;
    BMenuField* fPolicy;
    BStringView* fStatus;
    bool fCapturing = false;
};
}
#endif
