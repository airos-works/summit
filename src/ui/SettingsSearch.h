#pragma once
// The search field of Preferences and its list of settings (#727). The
// settings and the ranking are core/SettingsIndex's.
#include <GroupView.h>
#include <memory>
#include <string>
#include <vector>

class BListView;
class BMessageRunner;
class BStringView;
class BTextControl;

namespace summit {
// To the window: the text changed; a setting was chosen ("id"); show it now
// that its section is laid out; the highlight has been seen.
constexpr uint32 kSettingsSearchChanged = 'pfsc', kSettingsSearchChosen = 'pfsg', kSettingsSearchReveal = 'pfsr',
    kSettingsSearchSeen = 'pfss', kSettingsSearchFocus = 'pfsf';

// The page that takes the sections' place while something is typed.
class SettingsSearch final : public BGroupView {
public:
    SettingsSearch();
    // The field, for the row above the sections.
    BTextControl* Field() const { return fField; }
    bool Active() const;
    void Clear();
    // Lists what matches; sections are where a setting's view is looked for,
    // so that one that is hidden just now is left out.
    void Update(const std::vector<std::pair<std::string, BView*>>& sections);
    // Arrow keys, Return and Escape typed in the field. True when used.
    bool KeyDown(const BMessage&);

    // The view of a setting in its section, or nullptr.
    static BView* FindSetting(BView* section, std::string_view id);
    // Scrolls to the setting, focuses its control and marks it. The panel is
    // MakeScrollingPanel's.
    static void Reveal(BView* section, std::string_view id);

    void ChooseCurrent();

private:
    BTextControl* fField;
    BListView* fList;
    BStringView* fNone;
    bool fNoneShown = false;
};
}
