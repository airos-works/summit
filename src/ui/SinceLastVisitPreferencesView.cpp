// Preferences › Since Last Visit (SinceLastVisitPreferencesView.h).
#if SUMMIT_MODERN_WEBKIT
#include "SinceLastVisitPreferencesView.h"
#include "FontSize.h"
#include "LossAlert.h"
#include "Messages.h"
#include "SharedProfile.h"
#include "core/PageWatch.h"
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
#include <algorithm>
#include <functional>
#include <thread>
#include <utility>

namespace summit {
namespace {
constexpr uint32 kEnabledToggled = 'slen', kStyleChosen = 'slst', kKeepChosen = 'slkp', kPageSelected = 'slps',
    kStopPage = 'slsp', kStopAll = 'slfg', kStopAllConfirmed = 'slfc', kListed = 'slls';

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
// A tracked page's row: its address, and its container's number.
std::string RowLabel(const std::string& key)
{
    const auto page = std::string(sincelastvisit::KeyPage(key));
    if (page.size() == key.size()) return page;
    const auto partition = key.substr(0, key.size() - page.size() - 1);
    if (partition.starts_with("container-")) return page + "  (container " + partition.substr(10) + ")";
    return page;
}
}

SinceLastVisitPreferencesView::SinceLastVisitPreferencesView(std::shared_ptr<SharedProfile> profile)
    : BGroupView("Since last visit", B_VERTICAL, 8), fProfile(std::move(profile))
{
    fEnabled = new BCheckBox("since-last-visit", "Offer Track changes in the page menu", new BMessage(kEnabledToggled));
    auto* styles = new BPopUpMenu("styles");
    for (const auto& style : sincelastvisit::kStyles) {
        auto* message = new BMessage(kStyleChosen);
        message->AddString("style", style.id);
        styles->AddItem(new BMenuItem(style.label, message));
    }
    fStyle = new BMenuField("since-last-visit-style", "Show changes:", styles);
    std::vector<std::pair<std::string, int32>> keeps;
    for (int days : summit::SinceLastVisitPreferences::kKeepChoices) keeps.emplace_back(sincelastvisit::KeepLabel(days), days);
    fKeep = Choices("since-last-visit-keep", "Stop tracking pages not visited for:", kKeepChosen, keeps, "days");
    fPages = new BListView("since-last-visit-pages");
    fPages->SetSelectionMessage(new BMessage(kPageSelected));
    auto* pagesScroll = new BScrollView("since-last-visit-pages-scroll", fPages, 0, true, true);
    pagesScroll->SetExplicitMinSize(ScaledListSize(420, 120));
    fStopPage = new BButton("since-last-visit-stop-page", "Stop tracking", new BMessage(kStopPage));
    fStopAll = new BButton("since-last-visit-stop-all", "Stop tracking all…", new BMessage(kStopAll));
    fStatus = Hint("since-last-visit-status", "");
    fStatus->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    BLayoutBuilder::Group<>(this)
        .SetInsets(18)
        .Add(Title("since-last-visit-title", "Since last visit"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fEnabled)
            .Add(Hint("since-last-visit-hint", "Right-click a page and choose Track changes. When you come back to it, what is new"))
            .Add(Hint("since-last-visit-hint2", "or changed is marked: keep tracking it from there, or stop. Not in private or Tor windows."))
            .AddGroup(B_HORIZONTAL, 0).Add(fStyle).AddGlue().End()
        .End()
        .AddStrut(6)
        .Add(Title("since-last-visit-pages-title", "Tracked pages"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(Hint("since-last-visit-data-hint", "Only fingerprints of each page's paragraphs are kept, on this computer; never the text."))
            .Add(Hint("since-last-visit-data-hint2", "Clearing history or a site's cookies and data stops tracking its pages."))
            .Add(pagesScroll)
            .AddGroup(B_HORIZONTAL, 8)
                .Add(fStatus, 1)
                .Add(fStopPage)
                .Add(fStopAll)
            .End()
            .AddGroup(B_HORIZONTAL, 0).Add(fKeep).AddGlue().End()
        .End()
        .AddGlue();
}

void SinceLastVisitPreferencesView::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    for (BControl* control : { static_cast<BControl*>(fEnabled), static_cast<BControl*>(fStopPage), static_cast<BControl*>(fStopAll) })
        control->SetTarget(this);
    for (BMenuField* field : { fStyle, fKeep }) field->Menu()->SetTargetForItems(this);
    fPages->SetTarget(this);
    if (fProfile) fProfile->AddListener(BMessenger(this));
    ShowSettings();
    ListPages();
}

void SinceLastVisitPreferencesView::DetachedFromWindow()
{
    if (fProfile) fProfile->RemoveListener(BMessenger(this));
    BGroupView::DetachedFromWindow();
}

void SinceLastVisitPreferencesView::WindowActivated(bool active)
{
    BGroupView::WindowActivated(active);
    // Pages tracked from a browser window meanwhile.
    if (active) ListPages();
}

void SinceLastVisitPreferencesView::ShowSettings()
{
    if (!fProfile) return;
    const auto preferences = fProfile->Read([](const Profile& profile) { return profile.sinceLastVisit; });
    fEnabled->SetValue(preferences.enabled ? B_CONTROL_ON : B_CONTROL_OFF);
    BMenu* styles = fStyle->Menu();
    for (int32 i = 0; i < styles->CountItems(); ++i)
        styles->ItemAt(i)->SetMarked(preferences.style == styles->ItemAt(i)->Message()->GetString("style", ""));
    Mark(fKeep, "days", preferences.keepDays);
    fStyle->SetEnabled(preferences.enabled);
}

// The tracked pages. Those watched from a locked space stay unnamed.
static BMessage Listed(SharedProfile& profile)
{
    auto watches = pagewatch::Watches(profile.SinceLastVisit()).List();
    profile.Read([&](const Profile& read) {
        return std::erase_if(watches, [&](const auto& watch) { return pagewatch::MayShow(read, watch); });
    });
    BMessage listed(kListed);
    for (const auto& page : profile.SinceLastVisit().Pages()) {
        if (std::none_of(watches.begin(), watches.end(), [&](const auto& watch) { return watch.key == page.key; })) listed.AddString("key", page.key.c_str());
        else listed.SetBool("locked", true);
    }
    return listed;
}

void SinceLastVisitPreferencesView::ListPages()
{
    if (!fProfile) return;
    std::thread([profile = fProfile, target = BMessenger(this)] {
        BMessage listed = Listed(*profile);
        target.SendMessage(&listed);
    }).detach();
}

void SinceLastVisitPreferencesView::ShowPages(const BMessage& listed)
{
    std::string selected;
    if (const auto index = fPages->CurrentSelection(); index >= 0 && static_cast<size_t>(index) < fPageKeys.size())
        selected = fPageKeys[index];
    fPageKeys.clear();
    for (int32 i = fPages->CountItems() - 1; i >= 0; --i) delete fPages->RemoveItem(i);
    const char* key = nullptr;
    for (int32 i = 0; listed.FindString("key", i, &key) == B_OK; ++i) {
        fPageKeys.emplace_back(key);
        fPages->AddItem(new BStringItem(RowLabel(key).c_str()));
        if (selected == key) fPages->Select(i);
    }
    const auto count = fPageKeys.size();
    const auto text = (count == 0 ? std::string("No pages tracked") : std::to_string(count) + (count == 1 ? " page tracked" : " pages tracked"))
        + (listed.GetBool("locked", false) ? "; those of locked spaces are not shown" : "");
    fStatus->SetText(text.c_str());
    fStopPage->SetEnabled(fPages->CurrentSelection() >= 0);
    fStopAll->SetEnabled(count > 0 || listed.GetBool("locked", false));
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
    case kKeepChosen: {
        const int days = message->GetInt32("days", 0);
        change([&](summit::SinceLastVisitPreferences& preferences) { return std::exchange(preferences.keepDays, days) != days; });
        if (fProfile && days > 0) {
            // Pages not visited for longer than the new setting go now.
            std::thread([store = &fProfile->SinceLastVisit(), days, profile = fProfile, target = BMessenger(this)] {
                store->Prune(sincelastvisit::Now(), days);
                BMessage listed = Listed(*profile);
                target.SendMessage(&listed);
            }).detach();
        }
        break;
    }
    case kPageSelected: fStopPage->SetEnabled(fPages->CurrentSelection() >= 0); break;
    case kStopPage: {
        const auto index = fPages->CurrentSelection();
        if (index < 0 || static_cast<size_t>(index) >= fPageKeys.size() || !fProfile) break;
        std::thread([store = &fProfile->SinceLastVisit(), key = fPageKeys[index], profile = fProfile, target = BMessenger(this)] {
            store->Untrack(key);
            BMessage listed = Listed(*profile);
            target.SendMessage(&listed);
        }).detach();
        break;
    }
    case kStopAll: {
        auto* alert = LossAlert("Stop tracking all",
            "Stop tracking changes on every page?\n\nWhat Summit kept of them is forgotten.",
            "Stop tracking all");
        alert->Go(new BInvoker(new BMessage(kStopAllConfirmed), this));
        break;
    }
    case kStopAllConfirmed: {
        if (message->GetInt32("which", 0) != 1 || !fProfile) break;
        fStopAll->SetEnabled(false);
        std::thread([store = &fProfile->SinceLastVisit(), profile = fProfile, target = BMessenger(this)] {
            store->ForgetAll();
            BMessage listed(kListed);
            target.SendMessage(&listed);
        }).detach();
        break;
    }
    case kListed: ShowPages(*message); break;
    case kProfileChanged: {
        const auto changes = message->GetUInt32("changes", 0);
        if (changes & SharedProfile::kSettingsChanged) ShowSettings();
        if (changes & SharedProfile::kHistoryCleared) ListPages();
        break;
    }
    default: BGroupView::MessageReceived(message);
    }
}
}
#endif
