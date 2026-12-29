#include "FingerprintingPreferences.h"
#include "FontSize.h"
#include "core/EntryProblems.h"
#include "EntryProblem.h"

#include "Messages.h"
#include "core/Profile.h"
#include <Button.h>
#include <CheckBox.h>
#include <LayoutBuilder.h>
#include <StringView.h>
#include <TextControl.h>
#include <interface/ColumnListView.h>
#include <interface/ColumnTypes.h>

namespace summit {

namespace {
constexpr uint32 kToggled = 'fpto';
constexpr uint32 kBlendToggled = 'fpbl';
constexpr uint32 kSiteEdited = 'fpse';
constexpr uint32 kSiteAdd = 'fpsa';
constexpr uint32 kSiteSelected = 'fpss';
constexpr uint32 kSiteRemove = 'fpsr';
}

FingerprintingPreferences::FingerprintingPreferences(BMessenger owner)
    : BGroupView("fingerprinting", B_VERTICAL, 6)
    , fOwner(owner)
{
    auto hint = [](const char* name, const char* text) {
        auto* view = new BStringView(name, text);
        view->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
        return view;
    };
    fEnabled = new BCheckBox("fingerprinting-protection", "Protect against fingerprinting", new BMessage(kToggled));
    fEnabled->SetValue(B_CONTROL_ON);
    fBlendIn = new BCheckBox("fingerprinting-blend-in", "Blend in: tell protected sites this is Safari on a Mac", new BMessage(kBlendToggled));
    fSites = new BColumnListView("fingerprinting-sites", B_NAVIGABLE, B_FANCY_BORDER, true);
    fSites->AddColumn(new BStringColumn("Site", Scaled(440), Scaled(80), Scaled(800), B_TRUNCATE_MIDDLE), 0);
    fSites->SetSelectionMessage(new BMessage(kSiteSelected));
    fSites->SetSelectionMode(B_SINGLE_SELECTION_LIST);
    fSites->SetSortingEnabled(false);
    fSites->SetExplicitMinSize(ScaledListSize(470, 70));
    fSiteInput = new BTextControl("fingerprinting-site", "Site:", "", new BMessage(kSiteAdd));
    fSiteInput->SetModificationMessage(new BMessage(kSiteEdited));
    fSiteAdd = new BButton("fingerprinting-add", "Add", new BMessage(kSiteAdd));
    fSiteAdd->SetEnabled(false);
    fSiteRemove = new BButton("fingerprinting-remove", "Remove", new BMessage(kSiteRemove));
    fSiteRemove->SetEnabled(false);
    BLayoutBuilder::Group<>(this)
        .Add(fEnabled)
        .Add(hint("fingerprinting-hint", "Pages read drawings and sound with a little noise of their own, and see "
            "your window as the screen,"))
        .Add(hint("fingerprinting-hint2", "only Summit's fonts, one language and a common processor count and graphics "
            "card, so they cannot tell this computer apart."))
        .Add(fBlendIn)
        .Add(hint("fingerprinting-blend-hint", "Sites see US English and may expect Mac shortcuts. Tor windows always use this setting."))
        .Add(hint("fingerprinting-zone-hint", "Web calendars and clocks use the VPN or proxy exit time zone when known. Tor uses UTC."))
        .AddStrut(2)
        .Add(new BStringView("fingerprinting-sites-title", "Sites where it is off:"))
        .Add(fSites)
        .AddGroup(B_HORIZONTAL, 8)
            .Add(fSiteInput)
            .Add(fSiteAdd)
            .Add(fSiteRemove)
        .End()
        .Add(fSiteProblem = new EntryProblem("fingerprinting-site-problem"))
        .Add(hint("fingerprinting-sites-hint", "Add a site whose drawing, maps or games look wrong; it applies when "
            "its pages load again."));
}

void FingerprintingPreferences::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    fEnabled->SetTarget(this);
    fBlendIn->SetTarget(this);
    fSites->SetTarget(this);
    fSiteInput->SetTarget(this);
    fSiteAdd->SetTarget(this);
    fSiteRemove->SetTarget(this);
}

void FingerprintingPreferences::ShowState(const BMessage& state)
{
    if (bool enabled = true; state.FindBool("fingerprinting_protection", &enabled) == B_OK)
        fEnabled->SetValue(enabled ? B_CONTROL_ON : B_CONTROL_OFF);
    if (bool blend = false; state.FindBool("fingerprinting_blend_in", &blend) == B_OK)
        fBlendIn->SetValue(blend ? B_CONTROL_ON : B_CONTROL_OFF);
    if (!state.GetBool("has_fingerprinting_off", false)) return;
    std::vector<std::string> entries;
    const char* site = nullptr;
    for (int32 i = 0; state.FindString("fingerprinting_off", i, &site) == B_OK; ++i) entries.emplace_back(site);
    if (entries == fSiteEntries) return;
    fSites->Clear();
    fSiteEntries = entries;
    for (const auto& entry : fSiteEntries) {
        auto* row = new BRow();
        row->SetField(new BStringField(entry.c_str()), 0);
        fSites->AddRow(row);
    }
    fSiteRemove->SetEnabled(false);
}

void FingerprintingPreferences::AddSite()
{
    const std::string site = CrossSiteCookieSite(fSiteInput->Text());
    if (*fSiteInput->Text() && fSiteProblem->Refuse(fSiteInput, site.empty() ? desktop::kNotASite : "")) return;
    if (site.empty()) return;
    BMessage change(kSitePermissionChange);
    change.AddString("permission", "fingerprinting");
    change.AddString("origin", site.c_str());
    change.AddInt32("state", 0);
    fOwner.SendMessage(&change);
    fSiteInput->SetText("");
    fSiteAdd->SetEnabled(false);
}

void FingerprintingPreferences::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kToggled: {
        BMessage changed(kPreferencesChanged);
        changed.AddBool("fingerprinting_protection", fEnabled->Value() == B_CONTROL_ON);
        fOwner.SendMessage(&changed);
        break;
    }
    case kBlendToggled: {
        BMessage changed(kPreferencesChanged);
        changed.AddBool("fingerprinting_blend_in", fBlendIn->Value() == B_CONTROL_ON);
        fOwner.SendMessage(&changed);
        break;
    }
    case kSiteEdited:
        fSiteProblem->Clear(fSiteInput);
        fSiteAdd->SetEnabled(*fSiteInput->Text());
        break;
    case kSiteAdd:
        AddSite();
        break;
    case kSiteSelected:
        fSiteRemove->SetEnabled(fSites->CurrentSelection() != nullptr);
        break;
    case kSiteRemove: {
        auto* row = fSites->CurrentSelection();
        const auto index = row ? fSites->IndexOf(row) : -1;
        if (index < 0 || static_cast<size_t>(index) >= fSiteEntries.size()) break;
        BMessage change(kSitePermissionChange);
        change.AddString("permission", "fingerprinting");
        change.AddString("origin", fSiteEntries[index].c_str());
        change.AddInt32("state", -1);
        fOwner.SendMessage(&change);
        break;
    }
    default:
        BGroupView::MessageReceived(message);
    }
}

} // namespace summit
