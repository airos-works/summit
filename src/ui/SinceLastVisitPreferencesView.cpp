// Preferences › Since Last Visit (SinceLastVisitPreferencesView.h).
#if SUMMIT_MODERN_WEBKIT
#include "SinceLastVisitPreferencesView.h"
#include "Messages.h"
#include "SharedProfile.h"
#include "core/Profile.h"
#include "core/SinceLastVisit.h"
#include <Alert.h>
#include <Button.h>
#include <CheckBox.h>
#include <LayoutBuilder.h>
#include <ListView.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <ScrollView.h>
#include <StringView.h>
#include <functional>
#include <thread>
#include <utility>

namespace summit {
namespace {
constexpr uint32 kEnabledToggled = 'slen', kStyleChosen = 'slst', kGapChosen = 'slgp', kKeepChosen = 'slkp',
    kSiteSelected = 'slss', kRemoveSite = 'slrs', kForget = 'slfg', kForgetConfirmed = 'slfc', kForgotten = 'slfd', kCounted = 'slct';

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
BMenuField* Choices(const char* name, const char* label, uint32 what, const std::vector<std::pair<std::string, int32>>& items,
    const char* field)
{
    auto* menu = new BPopUpMenu(name);
    for (const auto& [text, value] : items) {
        auto* message = new BMessage(what);
        message->AddInt32(field, value);
        menu->AddItem(new BMenuItem(text.c_str(), message));
    }
    return new BMenuField(name, label, menu);
}
void Mark(BMenuField* field, const char* name, int32 value)
{
    BMenu* menu = field->Menu();
    for (int32 i = 0; i < menu->CountItems(); ++i)
        menu->ItemAt(i)->SetMarked(menu->ItemAt(i)->Message()->GetInt32(name, -1) == value);
}
}

SinceLastVisitPreferencesView::SinceLastVisitPreferencesView(std::shared_ptr<SharedProfile> profile)
    : BGroupView("Since Last Visit", B_VERTICAL, 8), fProfile(std::move(profile))
{
    fEnabled = new BCheckBox("since-last-visit", "Show what changed on pages since my last visit", new BMessage(kEnabledToggled));
    auto* styles = new BPopUpMenu("styles");
    for (const auto& style : sincelastvisit::kStyles) {
        auto* message = new BMessage(kStyleChosen);
        message->AddString("style", style.id);
        styles->AddItem(new BMenuItem(style.label, message));
    }
    fStyle = new BMenuField("since-last-visit-style", "Show changes:", styles);
    std::vector<std::pair<std::string, int32>> gaps, keeps;
    for (int minutes : summit::SinceLastVisitPreferences::kGapChoices) gaps.emplace_back(sincelastvisit::GapLabel(minutes), minutes);
    for (int days : summit::SinceLastVisitPreferences::kKeepChoices) keeps.emplace_back(sincelastvisit::KeepLabel(days), days);
    fGap = Choices("since-last-visit-gap", "A new visit after:", kGapChosen, gaps, "minutes");
    fKeep = Choices("since-last-visit-keep", "Remember pages for:", kKeepChosen, keeps, "days");
    fSites = new BListView("since-last-visit-sites");
    fSites->SetSelectionMessage(new BMessage(kSiteSelected));
    auto* sitesScroll = new BScrollView("since-last-visit-sites-scroll", fSites, 0, false, true);
    sitesScroll->SetExplicitMinSize(BSize(420, 90));
    fRemoveSite = new BButton("since-last-visit-remove-site", "Remove", new BMessage(kRemoveSite));
    fForget = new BButton("since-last-visit-forget", "Forget Remembered Pages…", new BMessage(kForget));
    fStatus = Hint("since-last-visit-status", "");
    fStatus->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    BLayoutBuilder::Group<>(this)
        .SetInsets(18)
        .Add(Title("since-last-visit-title", "Since Last Visit"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fEnabled)
            .Add(Hint("since-last-visit-hint", "When you come back to a page, what is new or changed since you last read it is marked,"))
            .Add(Hint("since-last-visit-hint2", "and a counter at the bottom steps through it. Not in private or Tor windows."))
            .AddGroup(B_HORIZONTAL, 0).Add(fStyle).AddGlue().End()
            .AddGroup(B_HORIZONTAL, 0).Add(fGap).AddGlue().End()
            .Add(Hint("since-last-visit-gap-hint", "Changes you see while you stay, and reloads sooner than this, count as the same visit."))
        .End()
        .AddStrut(6)
        .Add(Title("since-last-visit-sites-title", "Sites where it is off"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(Hint("since-last-visit-sites-hint", "Turn it off for a site from the counter's ⋯ menu. A site covers its subdomains."))
            .Add(sitesScroll)
            .AddGroup(B_HORIZONTAL, 8).AddGlue().Add(fRemoveSite).End()
        .End()
        .AddStrut(6)
        .Add(Title("since-last-visit-data-title", "Remembered pages"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(Hint("since-last-visit-data-hint", "Only fingerprints of each page's paragraphs are kept, on this computer; never the text."))
            .Add(Hint("since-last-visit-data-hint2", "They are forgotten with history, with cookies and site data, and when not visited for:"))
            .AddGroup(B_HORIZONTAL, 0).Add(fKeep).AddGlue().End()
            .AddGroup(B_HORIZONTAL, 8)
                .Add(fStatus, 1)
                .Add(fForget)
            .End()
        .End()
        .AddGlue();
}

void SinceLastVisitPreferencesView::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    for (BControl* control : { static_cast<BControl*>(fEnabled), static_cast<BControl*>(fRemoveSite), static_cast<BControl*>(fForget) })
        control->SetTarget(this);
    for (BMenuField* field : { fStyle, fGap, fKeep }) field->Menu()->SetTargetForItems(this);
    fSites->SetTarget(this);
    if (fProfile) fProfile->AddListener(BMessenger(this));
    ShowSettings();
    CountPages();
}

void SinceLastVisitPreferencesView::DetachedFromWindow()
{
    if (fProfile) fProfile->RemoveListener(BMessenger(this));
    BGroupView::DetachedFromWindow();
}

void SinceLastVisitPreferencesView::ShowSettings()
{
    if (!fProfile) return;
    const auto preferences = fProfile->Read([](const Profile& profile) { return profile.sinceLastVisit; });
    fEnabled->SetValue(preferences.enabled ? B_CONTROL_ON : B_CONTROL_OFF);
    BMenu* styles = fStyle->Menu();
    for (int32 i = 0; i < styles->CountItems(); ++i)
        styles->ItemAt(i)->SetMarked(preferences.style == styles->ItemAt(i)->Message()->GetString("style", ""));
    Mark(fGap, "minutes", preferences.gapMinutes);
    Mark(fKeep, "days", preferences.keepDays);
    for (BMenuField* field : { fStyle, fGap }) field->SetEnabled(preferences.enabled);
    const auto selected = fSites->CurrentSelection();
    fSiteRows.assign(preferences.offSites.begin(), preferences.offSites.end());
    for (int32 i = fSites->CountItems() - 1; i >= 0; --i) delete fSites->RemoveItem(i);
    for (const auto& site : fSiteRows) fSites->AddItem(new BStringItem(site.c_str()));
    if (selected >= 0 && selected < fSites->CountItems()) fSites->Select(selected);
    fRemoveSite->SetEnabled(fSites->CurrentSelection() >= 0);
}

void SinceLastVisitPreferencesView::CountPages()
{
    if (!fProfile) return;
    std::thread([store = &fProfile->SinceLastVisit(), profile = fProfile, target = BMessenger(this)] {
        BMessage counted(kCounted);
        counted.AddUInt64("pages", store->Count());
        target.SendMessage(&counted);
    }).detach();
}

void SinceLastVisitPreferencesView::MessageReceived(BMessage* message)
{
    auto change = [&](const std::function<bool(summit::SinceLastVisitPreferences&)>& function) {
        if (!fProfile) return;
        fProfile->Change([&](Profile& profile) -> uint32 {
            return function(profile.sinceLastVisit) ? SharedProfile::kSettingsChanged : 0;
        }, BMessenger(this));
        ShowSettings();
    };
    switch (message->what) {
    case kEnabledToggled: {
        const bool on = fEnabled->Value() == B_CONTROL_ON;
        change([&](summit::SinceLastVisitPreferences& preferences) { return std::exchange(preferences.enabled, on) != on; });
        break;
    }
    case kStyleChosen: {
        const std::string style = message->GetString("style", "tint");
        change([&](summit::SinceLastVisitPreferences& preferences) { return std::exchange(preferences.style, style) != style; });
        break;
    }
    case kGapChosen: {
        const int minutes = message->GetInt32("minutes", 30);
        change([&](summit::SinceLastVisitPreferences& preferences) { return std::exchange(preferences.gapMinutes, minutes) != minutes; });
        break;
    }
    case kKeepChosen: {
        const int days = message->GetInt32("days", 90);
        change([&](summit::SinceLastVisitPreferences& preferences) { return std::exchange(preferences.keepDays, days) != days; });
        if (fProfile) {
            // Pages older than the new setting go now.
            std::thread([store = &fProfile->SinceLastVisit(), days, profile = fProfile] {
                store->Prune(sincelastvisit::Now(), days);
            }).detach();
        }
        break;
    }
    case kSiteSelected: fRemoveSite->SetEnabled(fSites->CurrentSelection() >= 0); break;
    case kRemoveSite: {
        const auto index = fSites->CurrentSelection();
        if (index < 0 || static_cast<size_t>(index) >= fSiteRows.size()) break;
        const auto site = fSiteRows[index];
        change([&](summit::SinceLastVisitPreferences& preferences) { return preferences.offSites.erase(site) > 0; });
        break;
    }
    case kForget: {
        auto* alert = new BAlert("Forget Remembered Pages",
            "Forget every page Since Last Visit remembers?\n\nThe next visit to each page then shows no changes.",
            "Cancel", "Forget", nullptr, B_WIDTH_AS_USUAL, B_WARNING_ALERT);
        alert->SetShortcut(0, B_ESCAPE);
        alert->Go(new BInvoker(new BMessage(kForgetConfirmed), this));
        break;
    }
    case kForgetConfirmed: {
        if (message->GetInt32("which", 0) != 1 || !fProfile) break;
        fForget->SetEnabled(false);
        fStatus->SetText("Forgetting…");
        std::thread([store = &fProfile->SinceLastVisit(), profile = fProfile, target = BMessenger(this)] {
            store->ForgetAll();
            BMessage done(kForgotten);
            target.SendMessage(&done);
        }).detach();
        break;
    }
    case kForgotten:
        fForget->SetEnabled(true);
        fStatus->SetText("Remembered pages forgotten");
        break;
    case kCounted: {
        if (!fForget->IsEnabled()) break;
        const auto pages = message->GetUInt64("pages", 0);
        fStatus->SetText((std::to_string(pages) + (pages == 1 ? " page remembered" : " pages remembered")).c_str());
        break;
    }
    case kProfileChanged: {
        const auto changes = message->GetUInt32("changes", 0);
        if (changes & SharedProfile::kSettingsChanged) ShowSettings();
        if (changes & SharedProfile::kHistoryCleared) CountPages();
        break;
    }
    default: BGroupView::MessageReceived(message);
    }
}
}
#endif
