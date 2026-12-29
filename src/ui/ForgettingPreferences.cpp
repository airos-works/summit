#include "ForgettingPreferences.h"
#include "FontSize.h"
#include "core/EntryProblems.h"
#include "EntryProblem.h"

#include "Messages.h"
#include "core/Profile.h"
#include <Button.h>
#include <CheckBox.h>
#include <LayoutBuilder.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <StringView.h>
#include <TextControl.h>
#include <interface/ColumnListView.h>
#include <interface/ColumnTypes.h>

namespace summit {

namespace {
constexpr uint32 kQuitChanged = 'fpqc', kOnCloseChanged = 'fpoc', kKeepEdited = 'fpke', kKeepAdd = 'fpka', kKeepSelected = 'fpks',
    kKeepRemove = 'fpkr', kLockChanged = 'fplk', kLockSaverChanged = 'fpls', kCloseChanged = 'fpcl';
constexpr int32 kLockMinutes[] = { 0, 1, 5, 15, 30, 60 };
constexpr int32 kCloseMinutes[] = { 0, 60, 2 * 60, 4 * 60, 8 * 60, 24 * 60 };
}

ForgettingPreferences::ForgettingPreferences(BMessenger owner)
    : BGroupView("forgetting", B_VERTICAL, 6)
    , fOwner(owner)
{
    auto hint = [](const char* name, const char* text) {
        auto* view = new BStringView(name, text);
        view->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
        return view;
    };
    fHistory = new BCheckBox("quit-history", "History", new BMessage(kQuitChanged));
    fForms = new BCheckBox("quit-forms", "Form values", new BMessage(kQuitChanged));
    fCache = new BCheckBox("quit-cache", "Cache", new BMessage(kQuitChanged));
    fCookies = new BCheckBox("quit-cookies", "Cookies and site data", new BMessage(kQuitChanged));
    fDownloads = new BCheckBox("quit-downloads", "Downloads list", new BMessage(kQuitChanged));
    fOnClose = new BCheckBox("forget-on-close", "Forget sites when their last tab closes, except:", new BMessage(kOnCloseChanged));
    fKept = new BColumnListView("kept-sites", B_NAVIGABLE, B_FANCY_BORDER, true);
    fKept->AddColumn(new BStringColumn("Site", Scaled(440), Scaled(80), Scaled(800), B_TRUNCATE_MIDDLE), 0);
    fKept->SetSelectionMessage(new BMessage(kKeepSelected));
    fKept->SetSelectionMode(B_SINGLE_SELECTION_LIST);
    fKept->SetSortingEnabled(false);
    fKept->SetExplicitMinSize(ScaledListSize(470, 70));
    fKeepInput = new BTextControl("kept-site", "Site:", "", new BMessage(kKeepAdd));
    fKeepInput->SetModificationMessage(new BMessage(kKeepEdited));
    fKeepAdd = new BButton("kept-add", "Add", new BMessage(kKeepAdd));
    fKeepAdd->SetEnabled(false);
    fKeepRemove = new BButton("kept-remove", "Remove", new BMessage(kKeepRemove));
    fKeepRemove->SetEnabled(false);
    auto* lockMenu = new BPopUpMenu("lock-menu");
    for (const int32 minutes : kLockMinutes) {
        auto* message = new BMessage(kLockChanged);
        message->AddInt32("minutes", minutes);
        const std::string label = !minutes ? "Never" : minutes == 1 ? "After 1 minute without input"
            : "After " + std::to_string(minutes) + " minutes without input";
        lockMenu->AddItem(new BMenuItem(label.c_str(), message));
    }
    lockMenu->ItemAt(0)->SetMarked(true);
    fLock = new BMenuField("lock-private", "Lock private and Tor windows:", lockMenu);
    fLockOnSaver = new BCheckBox("lock-private-saver", "Also when the screen saver starts", new BMessage(kLockSaverChanged));
    fLockOnSaver->SetValue(B_CONTROL_ON);
    auto* closeMenu = new BPopUpMenu("close-menu");
    for (const int32 minutes : kCloseMinutes) {
        auto* message = new BMessage(kCloseChanged);
        message->AddInt32("minutes", minutes);
        const std::string label = !minutes ? "Never" : minutes == 60 ? "After 1 hour without input"
            : "After " + std::to_string(minutes / 60) + " hours without input";
        closeMenu->AddItem(new BMenuItem(label.c_str(), message));
    }
    closeMenu->ItemAt(0)->SetMarked(true);
    fClose = new BMenuField("close-private", "Close private and Tor windows:", closeMenu);
    BLayoutBuilder::Group<>(this)
        .Add(new BStringView("quit-title", "When Summit quits, clear:"))
        .AddGroup(B_HORIZONTAL, 12).SetInsets(12, 0, 0, 0)
            .Add(fHistory)
            .Add(fForms)
            .Add(fCache)
            .Add(fCookies)
            .Add(fDownloads)
            .AddGlue()
        .End()
        .Add(fFormsSynced = hint("quit-forms-synced", ""))
        .Add(hint("quit-hint", "Sites in the list below keep their cookies. What cannot be cleared in time is cleared at "
            "the next start."))
        .AddStrut(4)
        .Add(fOnClose)
        .Add(fKept)
        .AddGroup(B_HORIZONTAL, 8)
            .Add(fKeepInput)
            .Add(fKeepAdd)
            .Add(fKeepRemove)
        .End()
        .Add(fKeepProblem = new EntryProblem("kept-site-problem"))
        .Add(hint("forget-hint", "A site's cookies, storage and cache go 30 seconds after its last tab closes; pinned and "
            "restored tabs count as open."))
        .Add(hint("forget-hint2", "A site's shield panel can also forget only that site, or keep it."))
        .AddStrut(4)
        .Add(fLock)
        .Add(fLockOnSaver)
        .Add(fClose)
        .Add(hint("lock-hint", "Locked windows are hidden and their media paused until unlocked with the fingerprint "
            "reader or the primary password (Passwords). Window › Lock private windows locks them at once."));
}

void ForgettingPreferences::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    for (BControl* control : { static_cast<BControl*>(fHistory), static_cast<BControl*>(fForms), static_cast<BControl*>(fCache), static_cast<BControl*>(fCookies),
             static_cast<BControl*>(fDownloads), static_cast<BControl*>(fOnClose), static_cast<BControl*>(fKeepInput),
             static_cast<BControl*>(fKeepAdd), static_cast<BControl*>(fKeepRemove), static_cast<BControl*>(fLockOnSaver) })
        control->SetTarget(this);
    fKept->SetTarget(this);
    fLock->Menu()->SetTargetForItems(this);
    fClose->Menu()->SetTargetForItems(this);
}

void ForgettingPreferences::SendQuit()
{
    BMessage changed(kPreferencesChanged);
    changed.AddBool("has_clear_on_quit", true);
    changed.AddBool("clear_forms_on_quit", fForms->Value() == B_CONTROL_ON);
    if (fHistory->Value() == B_CONTROL_ON) changed.AddString("clear_on_quit", "history");
    if (fCache->Value() == B_CONTROL_ON) changed.AddString("clear_on_quit", "cache");
    if (fCookies->Value() == B_CONTROL_ON) changed.AddString("clear_on_quit", "cookies");
    if (fDownloads->Value() == B_CONTROL_ON) changed.AddString("clear_on_quit", "downloads");
    fOwner.SendMessage(&changed);
}

void ForgettingPreferences::Keep(const std::string& site, bool keep)
{
    BMessage change(kSitePermissionChange);
    change.AddString("permission", "forget-on-close");
    change.AddString("origin", site.c_str());
    change.AddInt32("state", keep ? 0 : -1);
    fOwner.SendMessage(&change);
}

void ForgettingPreferences::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kQuitChanged:
        SendQuit();
        break;
    case kOnCloseChanged: {
        BMessage changed(kPreferencesChanged);
        changed.AddBool("forget_sites_on_close", fOnClose->Value() == B_CONTROL_ON);
        fOwner.SendMessage(&changed);
        break;
    }
    case kLockChanged: {
        BMessage changed(kPreferencesChanged);
        changed.AddInt32("lock_private_windows", message->GetInt32("minutes", 0));
        fOwner.SendMessage(&changed);
        break;
    }
    case kLockSaverChanged: {
        BMessage changed(kPreferencesChanged);
        changed.AddBool("lock_private_on_saver", fLockOnSaver->Value() == B_CONTROL_ON);
        fOwner.SendMessage(&changed);
        break;
    }
    case kCloseChanged: {
        BMessage changed(kPreferencesChanged);
        changed.AddInt32("close_private_windows", message->GetInt32("minutes", 0));
        fOwner.SendMessage(&changed);
        break;
    }
    case kKeepEdited:
        fKeepProblem->Clear(fKeepInput);
        fKeepAdd->SetEnabled(*fKeepInput->Text());
        break;
    case kKeepAdd: {
        const std::string site = CrossSiteCookieSite(fKeepInput->Text());
        if (*fKeepInput->Text() && fKeepProblem->Refuse(fKeepInput, site.empty() ? desktop::kNotASite : "")) break;
        if (site.empty()) break;
        Keep(site, true);
        fKeepInput->SetText("");
        fKeepAdd->SetEnabled(false);
        break;
    }
    case kKeepSelected:
        fKeepRemove->SetEnabled(fKept->CurrentSelection() != nullptr);
        break;
    case kKeepRemove:
        if (BRow* row = fKept->CurrentSelection())
            if (const int32 index = fKept->IndexOf(row); index >= 0 && size_t(index) < fKeptSites.size()) Keep(fKeptSites[index], false);
        break;
    default:
        BGroupView::MessageReceived(message);
    }
}

void ForgettingPreferences::ShowState(const BMessage& state)
{
    if (!state.GetBool("has_forgetting", false)) return;
    const char* choice = nullptr;
    bool history = false, cache = false, cookies = false, downloads = false;
    for (int32 i = 0; state.FindString("clear_on_quit", i, &choice) == B_OK; ++i) {
        const std::string name = choice;
        history |= name == "history";
        cache |= name == "cache";
        cookies |= name == "cookies";
        downloads |= name == "downloads";
    }
    fHistory->SetValue(history);
    fForms->SetValue(state.GetBool("clear_forms_on_quit", false) ? B_CONTROL_ON : B_CONTROL_OFF);
    const std::string synced = state.GetString("forms_synced", "");
    fFormsSynced->SetText(synced.c_str());
    if (fFormsSynced->IsHidden(fFormsSynced) != synced.empty()) {
        if (synced.empty()) fFormsSynced->Hide(); else fFormsSynced->Show();
    }
    fCache->SetValue(cache);
    fCookies->SetValue(cookies);
    fDownloads->SetValue(downloads);
    fOnClose->SetValue(state.GetBool("forget_sites_on_close", false));
    const int32 lock = state.GetInt32("lock_private_windows", 0);
    for (int32 i = 0; auto* item = fLock->Menu()->ItemAt(i); ++i)
        item->SetMarked(item->Message() && item->Message()->GetInt32("minutes", -1) == lock);
    fLockOnSaver->SetValue(state.GetBool("lock_private_on_saver", true) ? B_CONTROL_ON : B_CONTROL_OFF);
    const int32 close = state.GetInt32("close_private_windows", 0);
    for (int32 i = 0; auto* item = fClose->Menu()->ItemAt(i); ++i)
        item->SetMarked(item->Message() && item->Message()->GetInt32("minutes", -1) == close);
    std::vector<std::string> sites;
    for (int32 i = 0; state.FindString("kept_site", i, &choice) == B_OK; ++i) sites.push_back(choice);
    if (sites == fKeptSites) return;
    fKeptSites = std::move(sites);
    fKept->Clear();
    for (const auto& site : fKeptSites) {
        auto* row = new BRow();
        row->SetField(new BStringField(site.c_str()), 0);
        fKept->AddRow(row);
    }
    fKeepRemove->SetEnabled(false);
}

} // namespace summit
