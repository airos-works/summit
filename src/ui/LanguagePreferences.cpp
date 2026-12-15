// Preferences › Languages (#334, LanguagePreferences.h).
#if SUMMIT_MODERN_WEBKIT
#include "LanguagePreferences.h"
#include "Messages.h"
#include "PageTranslation.h"
#include "SharedProfile.h"
#include "core/Profile.h"
#include "core/TranslationModels.h"
#include <Button.h>
#include <CheckBox.h>
#include <LayoutBuilder.h>
#include <ListView.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <ScrollView.h>
#include <StringView.h>
#include <Window.h>
#include <cstdio>
#include <functional>
#include <utility>

namespace summit {
namespace {
constexpr uint32 kTargetChosen = 'lpta', kOfferToggled = 'lpof', kAutoBlendIn = 'lpbi', kRuleSelected = 'lprs', kAddRule = 'lpar',
    kRemoveRule = 'lprr', kPackSelected = 'lpps', kDownloadPack = 'lpdp', kRemovePack = 'lprp';

BStringView* Title(const char* name, const char* text)
{
    auto* title = new BStringView(name, text);
    title->SetFont(be_bold_font);
    return title;
}
BStringView* Hint(const char* name, const char* text)
{
    auto* hint = new BStringView(name, text);
    hint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    return hint;
}
std::string Megabytes(uint64_t bytes)
{
    char text[32];
    std::snprintf(text, sizeof text, "%.0f MB", bytes / 1e6);
    return text;
}
// Adds a rule from a menu of the languages.
class AddRuleButton final : public BButton {
public:
    explicit AddRuleButton(BHandler* target) : BButton("add-rule", "Add Rule…", nullptr), fTarget(target) {}
    void MouseDown(BPoint) override
    {
        if (!IsEnabled()) return;
        auto* menu = new BPopUpMenu("add-rule", false, false);
        for (const auto& [kind, label] : {std::pair {"always", "Always Translate"}, std::pair {"never", "Never Translate"}}) {
            auto* languages = new BMenu(label);
            for (const auto& code : TranslationLanguages()) {
                auto* message = new BMessage(kAddRule);
                message->AddString("kind", kind);
                message->AddString("code", code.c_str());
                auto* item = new BMenuItem(TranslationLanguageName(code).c_str(), message);
                item->SetTarget(fTarget);
                languages->AddItem(item);
            }
            menu->AddItem(languages);
        }
        menu->SetAsyncAutoDestruct(true);
        menu->Go(ConvertToScreen(Bounds().LeftBottom()), true, false, ConvertToScreen(Bounds()), true);
    }
private:
    BHandler* fTarget;
};
}

LanguagePreferences::LanguagePreferences(std::shared_ptr<SharedProfile> profile)
    : BGroupView("Languages", B_VERTICAL, 8), fProfile(std::move(profile))
{
    auto* targets = new BPopUpMenu("targets");
    auto* system = new BMessage(kTargetChosen);
    system->AddString("code", "");
    const auto systemLanguage = PreferredTranslationLanguage();
    targets->AddItem(new BMenuItem(("System language (" + (systemLanguage.empty() ? std::string("not set")
        : TranslationLanguageName(systemLanguage)) + ")").c_str(), system));
    targets->AddSeparatorItem();
    for (const auto& code : TranslationLanguages()) {
        auto* message = new BMessage(kTargetChosen);
        message->AddString("code", code.c_str());
        targets->AddItem(new BMenuItem(TranslationLanguageName(code).c_str(), message));
    }
    fTarget = new BMenuField("translation-target", "Translate pages and text into:", targets);
    fOffer = new BCheckBox("translation-offer", "Offer to translate pages in other languages", new BMessage(kOfferToggled));
    fAutoBlendIn = new BCheckBox("translation-blend", "Translate automatically with downloaded languages when Blend in is on",
        new BMessage(kAutoBlendIn));
    fRules = new BListView("translation-rules");
    fRules->SetSelectionMessage(new BMessage(kRuleSelected));
    auto* rulesScroll = new BScrollView("translation-rules-scroll", fRules, 0, false, true);
    rulesScroll->SetExplicitMinSize(BSize(420, 80));
    fRemoveRule = new BButton("remove-rule", "Remove", new BMessage(kRemoveRule));
    fPacks = new BListView("language-packs");
    fPacks->SetSelectionMessage(new BMessage(kPackSelected));
    fPacks->SetInvocationMessage(new BMessage(kDownloadPack));
    auto* packsScroll = new BScrollView("language-packs-scroll", fPacks, 0, false, true);
    packsScroll->SetExplicitMinSize(BSize(420, 150));
    fDownload = new BButton("download-pack", "Download", new BMessage(kDownloadPack));
    fRemovePack = new BButton("remove-pack", "Remove", new BMessage(kRemovePack));
    fPackStatus = Hint("pack-status", "");
    fPackStatus->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    BLayoutBuilder::Group<>(this)
        .SetInsets(18)
        .Add(Title("translation-title", "Translation"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fTarget)
            .Add(fOffer)
            .Add(fAutoBlendIn)
            .Add(Hint("translation-hint", "Translation runs on this computer. Use the Translate button to show the original or exclude a site."))
        .End()
        .AddStrut(6)
        .Add(Title("rules-title", "Rules"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(Hint("rules-hint", "Also set from the translate button in the address field. A site's rule covers its subdomains."))
            .Add(rulesScroll)
            .AddGroup(B_HORIZONTAL, 8)
                .Add(new AddRuleButton(this))
                .AddGlue()
                .Add(fRemoveRule)
            .End()
        .End()
        .AddStrut(6)
        .Add(Title("packs-title", "Language packs"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(Hint("packs-hint", "Mozilla's Firefox Translations models, to and from English (other pairs go through English)."))
            .Add(Hint("packs-hint2", "A pack downloads the first time it is used, or here ahead of time; it then works offline."))
            .Add(packsScroll, 1)
            .AddGroup(B_HORIZONTAL, 8)
                .Add(fPackStatus, 1)
                .Add(fDownload)
                .Add(fRemovePack)
            .End()
        .End();
}

LanguagePreferences::~LanguagePreferences() = default;

void LanguagePreferences::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    for (const char* name : {"translation-offer", "translation-blend", "remove-rule", "download-pack", "remove-pack"})
        if (auto* control = dynamic_cast<BControl*>(FindView(name))) control->SetTarget(this);
    fTarget->Menu()->SetTargetForItems(this);
    fRules->SetTarget(this);
    fPacks->SetTarget(this);
    if (!fTranslator) fTranslator = std::make_unique<PageTranslator>(*Window(), BMessenger(this));
    if (fProfile) fProfile->AddListener(BMessenger(this));
    ShowSettings();
    ShowPacks();
}

void LanguagePreferences::DetachedFromWindow()
{
    if (fProfile) fProfile->RemoveListener(BMessenger(this));
    // A download in progress stops with the window.
    fTranslator.reset();
    BGroupView::DetachedFromWindow();
}

void LanguagePreferences::ShowSettings()
{
    if (!fProfile) return;
    const auto preferences = fProfile->Read([](const Profile& profile) { return profile.translation; });
    BMenu* menu = fTarget->Menu();
    for (int32 i = 0; i < menu->CountItems(); ++i) {
        const char* code = nullptr;
        if (menu->ItemAt(i)->Message() && menu->ItemAt(i)->Message()->FindString("code", &code) == B_OK)
            menu->ItemAt(i)->SetMarked(preferences.target == code);
    }
    fOffer->SetValue(preferences.offer ? B_CONTROL_ON : B_CONTROL_OFF);
    fAutoBlendIn->SetValue(preferences.autoBlendIn ? B_CONTROL_ON : B_CONTROL_OFF);
    std::vector<Rule> rules;
    for (const auto& code : preferences.always) rules.push_back({"always", code});
    for (const auto& code : preferences.never) rules.push_back({"never", code});
    for (const auto& site : preferences.neverSites) rules.push_back({"site", site});
    const auto selected = fRules->CurrentSelection();
    fRuleRows = rules;
    for (int32 i = fRules->CountItems() - 1; i >= 0; --i) delete fRules->RemoveItem(i);
    for (const auto& rule : fRuleRows) {
        const auto text = rule.kind == "always" ? "Always translate " + TranslationLanguageName(rule.value)
            : rule.kind == "never" ? "Never translate " + TranslationLanguageName(rule.value)
            : "Never translate pages of " + rule.value;
        fRules->AddItem(new BStringItem(text.c_str()));
    }
    if (selected >= 0 && selected < fRules->CountItems()) fRules->Select(selected);
    UpdateButtons();
}

void LanguagePreferences::ShowPacks()
{
    if (!fProfile) return;
    const auto packs = LanguagePacks(TranslationCache(*fProfile));
    const auto selected = fPacks->CurrentSelection();
    for (int32 i = fPacks->CountItems() - 1; i >= 0; --i) delete fPacks->RemoveItem(i);
    fPackCodes.clear();
    uint64_t downloaded = 0;
    for (const auto& pack : packs) {
        if (pack.downloaded) downloaded += pack.size;
        fPackCodes.push_back(pack.code);
        const auto text = TranslationLanguageName(pack.code) + "  —  " + Megabytes(pack.size)
            + (pack.code == fDownloading ? "  —  downloading…" : pack.downloaded ? "  —  downloaded" : "");
        fPacks->AddItem(new BStringItem(text.c_str()));
    }
    if (selected >= 0 && selected < fPacks->CountItems()) fPacks->Select(selected);
    if (fDownloading.empty())
        fPackStatus->SetText((std::to_string(packs.size()) + " languages; " + Megabytes(downloaded) + " downloaded").c_str());
    UpdateButtons();
}

void LanguagePreferences::UpdateButtons()
{
    fRemoveRule->SetEnabled(fRules->CurrentSelection() >= 0);
    const auto index = fPacks->CurrentSelection();
    bool downloaded = false;
    if (index >= 0 && static_cast<size_t>(index) < fPackCodes.size() && fProfile) {
        for (const auto& pack : LanguagePacks(TranslationCache(*fProfile)))
            if (pack.code == fPackCodes[index]) downloaded = pack.downloaded;
    }
    fDownload->SetEnabled(index >= 0 && !downloaded && fDownloading.empty());
    fRemovePack->SetEnabled(index >= 0 && downloaded && fDownloading.empty());
}

void LanguagePreferences::MessageReceived(BMessage* message)
{
    auto change = [&](const std::function<bool(TranslationPreferences&)>& function) {
        if (!fProfile) return;
        fProfile->Change([&](Profile& profile) -> uint32 {
            return function(profile.translation) ? SharedProfile::kSettingsChanged : 0;
        }, BMessenger(this));
        ShowSettings();
    };
    switch (message->what) {
    case kTargetChosen: {
        const std::string code = message->GetString("code", "");
        change([&](TranslationPreferences& preferences) { return std::exchange(preferences.target, code) != code; });
        break;
    }
    case kOfferToggled: {
        const bool offer = fOffer->Value() == B_CONTROL_ON;
        change([&](TranslationPreferences& preferences) { return std::exchange(preferences.offer, offer) != offer; });
        break;
    }
    case kAutoBlendIn: {
        const bool on = fAutoBlendIn->Value() == B_CONTROL_ON;
        change([&](TranslationPreferences& preferences) { return std::exchange(preferences.autoBlendIn, on) != on; });
        break;
    }
    case kAddRule: {
        const std::string kind = message->GetString("kind", ""), code = message->GetString("code", "");
        change([&](TranslationPreferences& preferences) {
            // A language is either always or never translated.
            if (kind == "always") { preferences.never.erase(code); return preferences.always.insert(code).second; }
            preferences.always.erase(code);
            return preferences.never.insert(code).second;
        });
        break;
    }
    case kRemoveRule: {
        const auto index = fRules->CurrentSelection();
        if (index < 0 || static_cast<size_t>(index) >= fRuleRows.size()) break;
        const auto rule = fRuleRows[index];
        change([&](TranslationPreferences& preferences) {
            auto& set = rule.kind == "always" ? preferences.always : rule.kind == "never" ? preferences.never : preferences.neverSites;
            return set.erase(rule.value) > 0;
        });
        break;
    }
    case kRuleSelected: case kPackSelected: UpdateButtons(); break;
    case kDownloadPack: {
        const auto index = fPacks->CurrentSelection();
        if (index < 0 || static_cast<size_t>(index) >= fPackCodes.size() || !fDownloading.empty() || !fTranslator) break;
        for (const auto& pack : LanguagePacks(TranslationCache(*fProfile))) {
            if (pack.code != fPackCodes[index] || pack.downloaded) continue;
            fDownloading = pack.code;
            fTranslator->Download(pack.models, TranslationCache(*fProfile));
        }
        ShowPacks();
        break;
    }
    case kRemovePack: {
        const auto index = fPacks->CurrentSelection();
        if (index < 0 || static_cast<size_t>(index) >= fPackCodes.size() || !fDownloading.empty()) break;
        const auto freed = RemoveLanguagePack(fPackCodes[index], TranslationCache(*fProfile));
        ShowPacks();
        fPackStatus->SetText((TranslationLanguageName(fPackCodes[index]) + " removed, " + Megabytes(freed) + " freed").c_str());
        break;
    }
    case kTranslationStatus: {
        if (!fTranslator || message->GetUInt64("job", 0) != fTranslator->Job() || fDownloading.empty()) break;
        const std::string state = message->GetString("state", ""), text = message->GetString("text", "");
        if (state == "downloading") { fPackStatus->SetText((TranslationLanguageName(fDownloading) + ": " + text).c_str()); break; }
        const auto language = TranslationLanguageName(std::exchange(fDownloading, {}));
        ShowPacks();
        if (state == "downloaded") fPackStatus->SetText((language + " is ready to use offline.").c_str());
        else if (state == "error") fPackStatus->SetText((language + ": " + text).c_str());
        break;
    }
    case kProfileChanged:
        if (message->GetUInt32("changes", 0) & SharedProfile::kSettingsChanged) ShowSettings();
        break;
    default: BGroupView::MessageReceived(message);
    }
}
}
#endif
