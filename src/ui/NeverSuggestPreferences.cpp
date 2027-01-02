#include "NeverSuggestPreferences.h"
#include "EntryProblem.h"
#include "FontSize.h"
#include "Messages.h"
#include "SharedProfile.h"
#include "core/EntryProblems.h"
#include "core/Profile.h"
#include <Button.h>
#include <LayoutBuilder.h>
#include <StringView.h>
#include <TextControl.h>
#include <interface/ColumnListView.h>
#include <interface/ColumnTypes.h>

namespace summit {

namespace {
constexpr uint32 kEdited = 'nsed', kAdd = 'nsad', kSelected = 'nssl', kRemove = 'nsrm';
}

NeverSuggestPreferences::NeverSuggestPreferences(std::shared_ptr<SharedProfile> profile)
    : BGroupView("never-suggest", B_VERTICAL, 6), fProfile(std::move(profile))
{
    fList = new BColumnListView("never-suggested-sites", B_NAVIGABLE, B_FANCY_BORDER, true);
    fList->AddColumn(new BStringColumn("Site", Scaled(440), Scaled(80), Scaled(800), B_TRUNCATE_MIDDLE), 0);
    fList->SetSelectionMessage(new BMessage(kSelected));
    fList->SetSelectionMode(B_SINGLE_SELECTION_LIST);
    fList->SetSortingEnabled(false);
    fList->SetExplicitMinSize(ScaledListSize(470, 70));
    fInput = new BTextControl("never-suggested-site", "Site:", "", new BMessage(kAdd));
    fInput->SetModificationMessage(new BMessage(kEdited));
    fAdd = new BButton("never-suggest-add", "Add", new BMessage(kAdd));
    fAdd->SetEnabled(false);
    fRemove = new BButton("never-suggest-remove", "Remove", new BMessage(kRemove));
    fRemove->SetEnabled(false);
    auto* hint = new BStringView("never-suggest-hint", "The address field leaves out their pages and addresses. The history keeps them.");
    hint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    BLayoutBuilder::Group<>(this)
        .Add(fList)
        .AddGroup(B_HORIZONTAL, 8)
            .Add(fInput)
            .Add(fAdd)
            .Add(fRemove)
        .End()
        .Add(fProblem = new EntryProblem("never-suggest-problem"))
        .Add(hint);
}

void NeverSuggestPreferences::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    for (BControl* control : { static_cast<BControl*>(fInput), static_cast<BControl*>(fAdd), static_cast<BControl*>(fRemove) })
        control->SetTarget(this);
    fList->SetTarget(this);
    if (fProfile) fProfile->AddListener(BMessenger(this));
    Refresh();
}

void NeverSuggestPreferences::DetachedFromWindow()
{
    if (fProfile) fProfile->RemoveListener(BMessenger(this));
    BGroupView::DetachedFromWindow();
}

void NeverSuggestPreferences::Refresh()
{
    if (!fProfile) return;
    auto sites = fProfile->Read([](const Profile& profile) { return std::vector<std::string>(profile.neverSuggest.begin(), profile.neverSuggest.end()); });
    if (sites == fSites) return;
    fSites = std::move(sites);
    fList->Clear();
    for (const auto& site : fSites) {
        auto* row = new BRow();
        row->SetField(new BStringField(site.c_str()), 0);
        fList->AddRow(row);
    }
    fRemove->SetEnabled(false);
}

void NeverSuggestPreferences::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kProfileChanged:
        Refresh();
        break;
    case kEdited:
        fProblem->Clear(fInput);
        fAdd->SetEnabled(*fInput->Text());
        break;
    case kAdd: {
        if (!fProfile || !*fInput->Text()) break;
        const std::string site = CrossSiteCookieSite(fInput->Text());
        if (fProblem->Refuse(fInput, site.empty() ? desktop::kNotASite : "")) break;
        fProfile->Change([&](Profile& profile) -> uint32 { return profile.NeverSuggest(site) ? SharedProfile::kSettingsChanged : 0; });
        fInput->SetText("");
        Refresh();
        break;
    }
    case kSelected:
        fRemove->SetEnabled(fList->CurrentSelection() != nullptr);
        break;
    case kRemove:
        if (auto* row = fList->CurrentSelection())
            if (const int32 index = fList->IndexOf(row); index >= 0 && size_t(index) < fSites.size()) {
                fProfile->Change([&](Profile& profile) -> uint32 {
                    return profile.neverSuggest.erase(fSites[index]) ? SharedProfile::kSettingsChanged : 0;
                });
                Refresh();
            }
        break;
    default:
        BGroupView::MessageReceived(message);
    }
}

} // namespace summit
