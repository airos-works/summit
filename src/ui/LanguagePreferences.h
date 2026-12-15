#pragma once
#if SUMMIT_MODERN_WEBKIT
#include <GroupView.h>
#include <memory>
#include <string>
#include <vector>

class BButton;
class BCheckBox;
class BListView;
class BMenuField;
class BStringView;

namespace summit {
class SharedProfile;
class PageTranslator;
struct LanguagePack;
// Preferences › Languages (#334): the language pages and text are
// translated into, whether other pages are offered, the always and never
// rules (Profile::translation, also set from the address field's translate
// button), and the language packs with their sizes, downloaded ahead of
// time or removed.
class LanguagePreferences : public BGroupView {
public:
    explicit LanguagePreferences(std::shared_ptr<SharedProfile> profile);
    ~LanguagePreferences() override;
    void AttachedToWindow() override;
    void DetachedFromWindow() override;
    void MessageReceived(BMessage* message) override;

private:
    void ShowSettings();
    void ShowPacks();
    void UpdateButtons();
    struct Rule {
        std::string kind, value;
    };
    std::shared_ptr<SharedProfile> fProfile;
    std::unique_ptr<PageTranslator> fTranslator;
    BMenuField* fTarget;
    BCheckBox* fOffer;
    BCheckBox* fAutoBlendIn;
    BListView* fRules;
    BButton* fRemoveRule;
    BListView* fPacks;
    BButton* fDownload;
    BButton* fRemovePack;
    BStringView* fPackStatus;
    std::vector<Rule> fRuleRows;
    std::vector<std::string> fPackCodes;
    // The pack being downloaded.
    std::string fDownloading;
};
}
#endif
