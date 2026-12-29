#include "BrowsingPreferences.h"
#include "FontSize.h"
#include "core/EntryProblems.h"
#include "EntryProblem.h"
#include "MemorySaverService.h"
#include "Messages.h"
#include "FeatureMessages.h"
#include "LossAlert.h"
#include "PasswordStore.h"
#include "SecretVault.h"
#include "DownloadPlaces.h"
#include "core/Address.h"
#include "core/BuildTarget.h"
#include "core/DownloadPlace.h"
#include "core/OwnConnections.h"
#include "core/NetworkSettings.h"
#include "core/OwnRequest.h"
#include "core/PasswordHealth.h"
#include <chrono>
#include <curl/curl.h>
#include <openssl/crypto.h>
#include <openssl/sha.h>
#include <map>
#include <set>
#include <WebKit/WebKitView.h>
#include <Alert.h>
#include <Button.h>
#include <CheckBox.h>
#include <interface/ColumnListView.h>
#include <interface/ColumnTypes.h>
#include <Entry.h>
#include <File.h>
#include <FilePanel.h>
#include <LayoutBuilder.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <NodeInfo.h>
#include <Path.h>
#include <PopUpMenu.h>
#include <StringView.h>
#include <TextControl.h>
#include "core/EnergySaver.h"
#include <Window.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <optional>
#include <sstream>
#include <thread>

namespace summit {
namespace {
constexpr uint32 chooseFolder = 'bpcf', useUsualFolder = 'bpuf', folderChosen = 'bpfc';
constexpr uint32 spellingToggled = 'bpsp', passwordsToggled = 'bppw',
    accountSelected = 'bpas', showPassword = 'bpsh', removeAccount = 'bprm', removeAccountConfirmed = 'bprc', importPasswords = 'bpim',
    exportPasswords = 'bpex', importChosen = 'bpic', exportChosen = 'bpec', accountsRead = 'bpar',
    appSelected = 'bpap', showAllowed = 'bpsa', checkPasswords = 'bpck', checkAllowed = 'bpca', checkDone = 'bpcd', exportAllowed = 'bpea', primaryPassword = 'bppp', removeApp = 'bpra', spellingLanguageChosen = 'bpsl', aidToggled = 'bpai', minimumFontChosen = 'bpmf',
    energyChosen = 'bpen', memorySaverChosen = 'bpms', unloadUnusedChosen = 'bpuu', keepAwakeEdited = 'bpka', keepAwakeTyped = 'bpkt';
constexpr std::array<int, 10> kMinimumFontSizes { 0, 9, 10, 11, 12, 14, 16, 18, 20, 24 };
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
}

BrowsingPreferences::BrowsingPreferences(BMessenger owner, bool spellChecking,
    const std::string& spellingLanguage, const std::vector<std::string>& dictionaries, bool savePasswords,
    const std::vector<std::tuple<std::string, std::string, std::string>>& webApps, const BrowsingAids& aids)
    : BGroupView("Browsing", B_VERTICAL, 8), fOwner(owner)
{
    auto aid = [](const char* name, const char* label, const char* field, bool value) {
        auto* message = new BMessage(aidToggled);
        message->AddString("field", field);
        auto* box = new BCheckBox(name, label, message);
        box->SetValue(value ? B_CONTROL_ON : B_CONTROL_OFF);
        return box;
    };
    fCaretBrowsing = aid("caret-browsing", "Move through pages with a text cursor (caret browsing, F7)", "caret_browsing", aids.caretBrowsing);
    fReduceMotion = aid("reduce-motion", "Ask sites to reduce motion and animation", "reduce_motion", aids.reduceMotion);
    fIncreaseContrast = aid("increase-contrast", "Ask sites for more contrast", "increase_contrast", aids.increaseContrast);
    fOverrideColors = aid("override-colors", "Override the colors pages choose (light text on black)", "override_colors", aids.overrideColors);
    auto* sizes = new BPopUpMenu("minimum-font-size");
    for (int size : kMinimumFontSizes) {
        auto* message = new BMessage(minimumFontChosen);
        message->AddInt32("size", size);
        auto* item = new BMenuItem(size ? (std::to_string(size) + " pixels").c_str() : "None", message);
        item->SetMarked(size == aids.minimumFontSize);
        sizes->AddItem(item);
    }
    if (!sizes->FindMarked()) {
        // A size set by hand in the profile.
        auto* message = new BMessage(minimumFontChosen);
        message->AddInt32("size", aids.minimumFontSize);
        auto* item = new BMenuItem((std::to_string(aids.minimumFontSize) + " pixels").c_str(), message);
        item->SetMarked(true);
        sizes->AddItem(item);
    }
    fMinimumFontSize = new BMenuField("minimum-font-size", "Smallest text size:", sizes);
    fUnload = aid("unload-tabs", "Unload tabs left in the background for 5 minutes when memory runs low", "unload_when_memory_is_low",
        aids.unloadWhenMemoryIsLow);
    // Memory Saver (#735).
    auto* savers = new BPopUpMenu("memory-saver");
    for (const auto mode : { memory::Mode::Off, memory::Mode::Moderate, memory::Mode::Balanced, memory::Mode::Maximum }) {
        auto* message = new BMessage(memorySaverChosen);
        message->AddString("mode", memory::ModeName(mode));
        auto* item = new BMenuItem(memory::ModeLabel(mode), message);
        item->SetMarked(memory::ParseMode(aids.memorySaver) == mode);
        savers->AddItem(item);
    }
    fMemorySaver = new BMenuField("memory-saver", "Memory saver:", savers);
    fMemorySaverHint = Hint("memory-saver-hint", MemorySaverText(memory::ParseMode(aids.memorySaver)).c_str());
    // Energy Saver (#626).
    auto* modes = new BPopUpMenu("energy-saver");
    for (const auto& [value, label] : std::initializer_list<std::pair<const char*, const char*>> {
            {"off", "Off"}, {"battery", "On battery"}, {"always", "Always"}}) {
        auto* message = new BMessage(energyChosen);
        message->AddString("mode", value);
        auto* item = new BMenuItem(label, message);
        item->SetMarked(aids.energySaver == value);
        modes->AddItem(item);
    }
    fEnergySaver = new BMenuField("energy-saver", "Energy saver:", modes);
    auto* limits = new BPopUpMenu("unload-unused");
    for (int minutes : energy::UnloadChoices()) {
        auto* message = new BMessage(unloadUnusedChosen);
        message->AddInt32("minutes", minutes);
        auto* item = new BMenuItem(energy::UnloadLabel(minutes).c_str(), message);
        item->SetMarked(minutes == aids.unloadUnusedMinutes);
        limits->AddItem(item);
    }
    if (!limits->FindMarked()) {
        auto* message = new BMessage(unloadUnusedChosen);
        message->AddInt32("minutes", aids.unloadUnusedMinutes);
        auto* item = new BMenuItem(energy::UnloadLabel(aids.unloadUnusedMinutes).c_str(), message);
        item->SetMarked(true);
        limits->AddItem(item);
    }
    fUnloadUnused = new BMenuField("unload-unused", "While saving, unload tabs not used for:", limits);
    std::string sites;
    for (const auto& site : aids.keepAwakeSites) sites += (sites.empty() ? "" : ", ") + site;
    fKeepAwake = new BTextControl("keep-awake", "Keep these sites awake:", sites.c_str(), new BMessage(keepAwakeEdited));
    fKeepAwake->SetModificationMessage(new BMessage(keepAwakeTyped));
    fBusyTabs = aid("busy-tabs", "Tell me when a background tab keeps using a lot of power", "busy_tab_warnings", aids.busyTabWarnings);
    fFreeze = aid("freeze-tabs", "Freeze tabs left in the background for 5 minutes", "freeze_hidden_tabs", aids.freezeHiddenTabs);
    fDownloadOrigin = aid("download-origin", "Record where downloaded files came from (Tracker shows it; Summit asks before opening risky ones)",
        "record_download_origin", aids.recordDownloadOrigin);
    fDownloadFolder = new BStringView("downloads-folder", "");
    fDownloadFolder->SetTruncation(B_TRUNCATE_MIDDLE);
    fDownloadFolder->SetExplicitMinSize(BSize(100, B_SIZE_UNSET));
    fDownloadFolder->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    fUsualFolder = new BButton("usual-download-folder", "Use Downloads", new BMessage(useUsualFolder));
    fFolderProblem = new EntryProblem("download-folder-problem");
    fFolder = aids.downloadFolder;
    fAskDownload = aid("ask-each-download", "Ask where to save each file", "ask_download_place", aids.askDownloadPlace);
    fShiftContextMenu = aid("shift-context-menu", "Shift+right-click shows Summit's menu, even where a page replaces it",
        "shift_context_menu", aids.shiftContextMenu);
    fSpelling = new BCheckBox("spell-checking", "Check spelling while typing", new BMessage(spellingToggled));
    fSpelling->SetValue(spellChecking ? B_CONTROL_ON : B_CONTROL_OFF);
    auto* languages = new BPopUpMenu("spelling-language");
    auto addLanguage = [&](const std::string& value, const std::string& label) {
        auto* message = new BMessage(spellingLanguageChosen);
        message->AddString("language", value.c_str());
        auto* item = new BMenuItem(label.c_str(), message);
        item->SetMarked(spellingLanguage == value);
        languages->AddItem(item);
    };
    addLanguage("", "Page language (system fallback)");
    if (!dictionaries.empty()) languages->AddSeparatorItem();
    for (const auto& name : dictionaries) addLanguage(name, name);
    // A dictionary chosen before and removed since.
    if (!spellingLanguage.empty() && std::find(dictionaries.begin(), dictionaries.end(), spellingLanguage) == dictionaries.end())
        addLanguage(spellingLanguage, spellingLanguage + " (not installed)");
    fSpellingLanguage = new BMenuField("spelling-language", "Language:", languages);
    fSpellingInfo = Hint("spelling-info", "");
    fSavePasswords = new BCheckBox("save-passwords", "Offer to save passwords when you sign in", new BMessage(passwordsToggled));
    fSavePasswords->SetValue(savePasswords ? B_CONTROL_ON : B_CONTROL_OFF);
    fAccounts = new BColumnListView("saved-passwords", B_NAVIGABLE, B_FANCY_BORDER, true);
    fAccounts->AddColumn(new BStringColumn("Site", Scaled(240), Scaled(80), Scaled(600), B_TRUNCATE_MIDDLE), 0);
    fAccounts->AddColumn(new BStringColumn("Account", Scaled(200), Scaled(60), Scaled(500), B_TRUNCATE_END), 1);
    fAccounts->SetSelectionMessage(new BMessage(accountSelected));
    fAccounts->SetSelectionMode(B_SINGLE_SELECTION_LIST);
    fAccounts->SetExplicitMinSize(ScaledListSize(470, 100));
    fApps = new BColumnListView("web-apps", B_NAVIGABLE, B_FANCY_BORDER, true);
    fApps->AddColumn(new BStringColumn("App", Scaled(200), Scaled(80), Scaled(400), B_TRUNCATE_END), 0);
    fApps->AddColumn(new BStringColumn("Opens", Scaled(260), Scaled(80), Scaled(600), B_TRUNCATE_MIDDLE), 1);
    fApps->SetSelectionMessage(new BMessage(appSelected));
    fApps->SetSelectionMode(B_SINGLE_SELECTION_LIST);
    fApps->SetSortingEnabled(false);
    fApps->SetExplicitMinSize(ScaledListSize(470, 60));
    for (const auto& [id, name, start] : webApps) {
        auto* row = new BRow();
        row->SetField(new BStringField(name.c_str()), 0);
        row->SetField(new BStringField(start.c_str()), 1);
        fApps->AddRow(row);
        fAppIDs.push_back(id);
    }
    fRemoveApp = new BButton("remove-web-app", "Uninstall", new BMessage(removeApp));
    fRemoveApp->SetEnabled(false);
    fShow = new BButton("show-password", "Show password…", new BMessage(showPassword));
    fRemove = new BButton("remove-password", "Remove…", new BMessage(removeAccount));
    BLayoutBuilder::Group<>(this)
        .SetInsets(18)
        .Add(Title("spelling-title", "Spelling"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fSpelling)
            .AddGroup(B_HORIZONTAL, 0).Add(fSpellingLanguage).AddGlue().End()
            .Add(fSpellingInfo)
        .End()
        .AddStrut(6)
        .Add(Title("accessibility-title", "Accessibility"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fCaretBrowsing)
            .Add(fReduceMotion)
            .Add(fIncreaseContrast)
            .Add(fOverrideColors)
            .AddGroup(B_HORIZONTAL, 0).Add(fMinimumFontSize).AddGlue().End()
        .End()
        .AddStrut(6)
        .Add(Title("memory-title", "Memory"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .AddGroup(B_HORIZONTAL, 0).Add(fMemorySaver).AddGlue().End()
            .Add(fMemorySaverHint)
            .Add(fUnload)
            .Add(Hint("memory-hint", "An unloaded tab keeps its place and loads again when you select it."))
            .Add(fFreeze)
            .Add(Hint("freeze-hint", "A frozen tab's scripts pause until you select it; tabs with sound or calls stay awake."))
        .End()
        .AddStrut(6)
        .Add(Title("energy-title", "Energy"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .AddGroup(B_HORIZONTAL, 0).Add(fEnergySaver).AddGlue().End()
            .Add(Hint("energy-hint", "Energy saver runs pages at 30 frames a second and checks feeds, lists and sync less often."))
            .AddGroup(B_HORIZONTAL, 0).Add(fUnloadUnused).AddGlue().End()
            .Add(Hint("energy-hint-2", "Tabs playing sound, capturing, downloading or with a form being filled stay loaded."))
            .Add(fKeepAwake)
            .Add(fKeepAwakeProblem = new EntryProblem("keep-awake-problem"))
            .Add(Hint("energy-hint-3", "Host names, separated by commas; a site's subdomains count too."))
            .Add(fBusyTabs)
        .End()
        .AddStrut(6)
        .Add(Title("context-menu-title", "Context menu"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fShiftContextMenu)
            .Add(Hint("context-menu-hint", "The page does not see that click. Force paste in a text field's menu pastes where a page blocks pasting."))
        .End()
        .AddStrut(6)
        .Add(Title("downloads-title", "Downloads"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .AddGroup(B_HORIZONTAL, 8)
                .Add(new BStringView("download-folder-label", "Folder for downloads:"))
                .Add(fDownloadFolder)
                .Add(new BButton("choose-download-folder", "Choose…", new BMessage(chooseFolder)))
                .Add(fUsualFolder)
            .End()
            .Add(fFolderProblem)
            .Add(fAskDownload)
            .Add(fDownloadOrigin)
        .End()
        .AddStrut(6)
        .Add(Title("passwords-title", "Passwords"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fSavePasswords)
            .Add(Hint("passwords-hint", "Saved passwords, cards and passkeys are encrypted in the " SUMMIT_KEY_STORE "."))
            .Add(Hint("passwords-hint-2", "A primary password protects them from other programs and from copies of the disk."))
            .Add(fAccounts)
            .AddGroup(B_HORIZONTAL, 8)
                .Add(new BButton("import-passwords", "Import…", new BMessage(importPasswords)))
                .Add(new BButton("export-passwords", "Export…", new BMessage(exportPasswords)))
                .Add(new BButton("primary-password", "Primary password…", new BMessage(primaryPassword)))
                .Add(new BButton("check-passwords", "Check passwords…", new BMessage(checkPasswords)))
                .AddGlue()
                .Add(fShow)
                .Add(fRemove)
            .End()
        .End()
        .AddStrut(6)
        .Add(Title("apps-title", "Web apps"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(Hint("apps-hint", "Sites installed with File › Install as app…. They are in the Deskbar's Applications menu."))
            .Add(fApps)
            .AddGroup(B_HORIZONTAL, 8).AddGlue().Add(fRemoveApp).End()
        .End();
}

BrowsingPreferences::~BrowsingPreferences() = default;

void BrowsingPreferences::ShowDownloadFolder(const std::string& folder)
{
    fFolder = folder;
    std::string ignored;
    fDownloadFolder->SetText(folder.empty() ? UsualDownloadFolder(ignored).c_str() : folder.c_str());
    fDownloadFolder->SetToolTip(fDownloadFolder->Text());
    fUsualFolder->SetEnabled(!folder.empty());
}

void BrowsingPreferences::ShowState(const BMessage& state)
{
    bool value = false;
    for (auto [name, box] : { std::pair { "caret_browsing", fCaretBrowsing }, std::pair { "reduce_motion", fReduceMotion },
            std::pair { "increase_contrast", fIncreaseContrast }, std::pair { "unload_when_memory_is_low", fUnload },
            std::pair { "override_colors", fOverrideColors }, std::pair { "record_download_origin", fDownloadOrigin },
            std::pair { "shift_context_menu", fShiftContextMenu }, std::pair { "busy_tab_warnings", fBusyTabs },
            std::pair { "freeze_hidden_tabs", fFreeze }, std::pair { "ask_download_place", fAskDownload } })
        if (state.FindBool(name, &value) == B_OK) box->SetValue(value ? B_CONTROL_ON : B_CONTROL_OFF);
    if (const char* folder = nullptr; state.FindString("download_folder", &folder) == B_OK) ShowDownloadFolder(folder);
    if (const char* mode = nullptr; state.FindString("memory_saver", &mode) == B_OK) {
        for (int32 i = 0; auto* item = fMemorySaver->Menu()->ItemAt(i); ++i)
            if (item->Message() && !std::strcmp(item->Message()->GetString("mode", ""), mode)) item->SetMarked(true);
        fMemorySaverHint->SetText(MemorySaverText(memory::ParseMode(mode)).c_str());
    }
    if (const char* mode = nullptr; state.FindString("energy_saver", &mode) == B_OK)
        for (int32 i = 0; auto* item = fEnergySaver->Menu()->ItemAt(i); ++i)
            if (item->Message() && !std::strcmp(item->Message()->GetString("mode", ""), mode)) item->SetMarked(true);
    if (int32 minutes = 0; state.FindInt32("unload_unused_minutes", &minutes) == B_OK)
        for (int32 i = 0; auto* item = fUnloadUnused->Menu()->ItemAt(i); ++i)
            if (item->Message() && item->Message()->GetInt32("minutes", -1) == minutes) item->SetMarked(true);
    if (const char* sites = nullptr; state.FindString("keep_awake_sites", &sites) == B_OK && !fKeepAwake->TextView()->IsFocus()
        && fKeepAwakeProblem->IsHidden(fKeepAwakeProblem))
        fKeepAwake->SetText(sites);
    int32 size = 0;
    if (state.FindInt32("minimum_font_size", &size) == B_OK)
        for (int32 i = 0; auto* item = fMinimumFontSize->Menu()->ItemAt(i); ++i)
            if (item->Message() && item->Message()->GetInt32("size", -1) == size) item->SetMarked(true);
}

void BrowsingPreferences::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    // The controls talk to this tab, not to the window.
    for (BView* view : { static_cast<BView*>(fSpelling), static_cast<BView*>(fSavePasswords),
            static_cast<BView*>(fShow), static_cast<BView*>(fRemove), static_cast<BView*>(fCaretBrowsing),
            static_cast<BView*>(fReduceMotion), static_cast<BView*>(fIncreaseContrast), static_cast<BView*>(fOverrideColors),
            static_cast<BView*>(fUnload), static_cast<BView*>(fFreeze), static_cast<BView*>(fDownloadOrigin), static_cast<BView*>(fShiftContextMenu),
            static_cast<BView*>(fKeepAwake), static_cast<BView*>(fBusyTabs), static_cast<BView*>(fAskDownload), static_cast<BView*>(fUsualFolder) })
        if (auto* control = dynamic_cast<BControl*>(view)) control->SetTarget(this);
    for (const char* name : { "import-passwords", "export-passwords", "primary-password", "check-passwords", "choose-download-folder" })
        if (auto* button = dynamic_cast<BButton*>(FindView(name))) button->SetTarget(this);
    fSpellingLanguage->Menu()->SetTargetForItems(this);
    fMinimumFontSize->Menu()->SetTargetForItems(this);
    fEnergySaver->Menu()->SetTargetForItems(this);
    fMemorySaver->Menu()->SetTargetForItems(this);
    fUnloadUnused->Menu()->SetTargetForItems(this);
    fAccounts->SetTarget(this);
    fApps->SetTarget(this);
    fRemoveApp->SetTarget(this);
    const std::string language = BWebKitSpellCheckingLanguage();
    fSpellingInfo->SetText(language.empty() ? "No dictionary is in use."
        : ("Dictionary: " + language + ". Words you add are kept in your settings folder.").c_str());
    fShow->SetEnabled(false);
    fRemove->SetEnabled(false);
    ShowDownloadFolder(fFolder);
}

void BrowsingPreferences::ShowAccounts()
{
    // The key store may ask the user first: read it on another thread.
    std::thread([target = BMessenger(this)] {
        BMessage accounts(accountsRead);
        for (const auto& account : PasswordStore::Accounts()) {
            accounts.AddString("origin", account.origin.c_str());
            accounts.AddString("username", account.username.c_str());
        }
        for (const auto& passkey : PasskeyStore::Passkeys()) {
            accounts.AddString("passkey_site", passkey.site.c_str());
            accounts.AddString("passkey_credential", passkey.credential.c_str());
            accounts.AddString("passkey_account", (passkey.displayName.empty() || passkey.displayName == passkey.userName
                ? passkey.userName : passkey.displayName + " (" + passkey.userName + ")").c_str());
            accounts.AddBool("passkey_hidden", passkey.hidden);
        }
        target.SendMessage(&accounts);
    }).detach();
}

void BrowsingPreferences::Send(const char* name, bool value)
{
    BMessage changed(kPreferencesChanged);
    changed.AddBool(name, value);
    fOwner.SendMessage(&changed);
}

void BrowsingPreferences::MessageReceived(BMessage* message)
{
    auto selectedPasskey = [&]() -> const PasskeyRow* {
        auto* row = fAccounts->CurrentSelection();
        for (const auto& passkey : fPasskeyRows)
            if (row && passkey.row == row) return &passkey;
        return nullptr;
    };
    auto selected = [&]() -> std::optional<SavedAccount> {
        auto* row = fAccounts->CurrentSelection();
        if (!row || selectedPasskey()) return std::nullopt;
        const std::string site = static_cast<BStringField*>(row->GetField(0))->String();
        const std::string username = static_cast<BStringField*>(row->GetField(1))->String();
        for (const auto& account : PasswordStore::Accounts())
            if (account.username == username && (account.origin == "https://" + site || account.origin == site)) return account;
        return std::nullopt;
    };
    switch (message->what) {
    case accountsRead: {
        fAccounts->Clear();
        const char* origin = nullptr;
        for (int32 i = 0; message->FindString("origin", i, &origin) == B_OK; ++i) {
            const std::string text = origin;
            auto* row = new BRow();
            row->SetField(new BStringField((text.rfind("https://", 0) == 0 ? text.substr(8) : text).c_str()), 0);
            row->SetField(new BStringField(message->GetString("username", i, "")), 1);
            fAccounts->AddRow(row);
        }
        fPasskeyRows.clear();
        const char* site = nullptr;
        for (int32 i = 0; message->FindString("passkey_site", i, &site) == B_OK; ++i) {
            const std::string account = message->GetString("passkey_account", i, "");
            auto* row = new BRow();
            row->SetField(new BStringField(site), 0);
            row->SetField(new BStringField((account + (message->GetBool("passkey_hidden", i, false)
                ? " — passkey, hidden by the site" : " — passkey")).c_str()), 1);
            fAccounts->AddRow(row);
            fPasskeyRows.push_back({row, site, message->GetString("passkey_credential", i, ""), account});
        }
        fShow->SetEnabled(false);
        fRemove->SetEnabled(false);
        return;
    }
    case appSelected: fRemoveApp->SetEnabled(fApps->CurrentSelection() != nullptr); return;
    case removeApp: {
        auto* row = fApps->CurrentSelection();
        const int32 index = row ? fApps->IndexOf(row) : -1;
        if (index < 0 || index >= int32(fAppIDs.size())) return;
        BMessage remove(kRemoveWebApp);
        remove.AddString("id", fAppIDs[index].c_str());
        fOwner.SendMessage(&remove);
        fApps->RemoveRow(row);
        delete row;
        fAppIDs.erase(fAppIDs.begin() + index);
        fRemoveApp->SetEnabled(false);
        return;
    }
    case spellingToggled: Send("spell_checking", fSpelling->Value() == B_CONTROL_ON); return;
    case aidToggled: {
        BControl* source = nullptr;
        if (message->FindPointer("source", reinterpret_cast<void**>(&source)) == B_OK && source)
            Send(message->GetString("field", ""), source->Value() == B_CONTROL_ON);
        return;
    }
    case memorySaverChosen: {
        const char* mode = message->GetString("mode", "balanced");
        fMemorySaverHint->SetText(MemorySaverText(memory::ParseMode(mode)).c_str());
        BMessage changed(kPreferencesChanged);
        changed.AddString("memory_saver", mode);
        fOwner.SendMessage(&changed);
        return;
    }
    case energyChosen: {
        BMessage changed(kPreferencesChanged);
        changed.AddString("energy_saver", message->GetString("mode", "battery"));
        fOwner.SendMessage(&changed);
        return;
    }
    case unloadUnusedChosen: {
        BMessage changed(kPreferencesChanged);
        changed.AddInt32("unload_unused_minutes", message->GetInt32("minutes", 30));
        fOwner.SendMessage(&changed);
        return;
    }
    case keepAwakeTyped:
        fKeepAwakeProblem->Clear(fKeepAwake);
        return;
    case keepAwakeEdited: {
        // The sites of the line are taken, the word that is none is not.
        std::string wrong;
        energy::SiteList(fKeepAwake->Text(), &wrong);
        fKeepAwakeProblem->Refuse(fKeepAwake, desktop::SiteListProblem(wrong));
        BMessage changed(kPreferencesChanged);
        changed.AddString("keep_awake_sites", fKeepAwake->Text());
        fOwner.SendMessage(&changed);
        return;
    }
    case minimumFontChosen: {
        BMessage changed(kPreferencesChanged);
        changed.AddInt32("minimum_font_size", message->GetInt32("size", 0));
        fOwner.SendMessage(&changed);
        return;
    }
    case spellingLanguageChosen: {
        BMessage changed(kPreferencesChanged);
        changed.AddString("spelling_language", message->GetString("language", ""));
        fOwner.SendMessage(&changed);
        // The engine opens the new dictionary at the next word it checks.
        fSpellingInfo->SetText("Words are checked against the new dictionary from the next one you type.");
        return;
    }
    case passwordsToggled: Send("save_passwords", fSavePasswords->Value() == B_CONTROL_ON); return;
    case accountSelected: {
        const bool any = fAccounts->CurrentSelection() != nullptr;
        fShow->SetEnabled(any);
        fRemove->SetEnabled(any);
        return;
    }
    case showPassword: {
        if (auto* passkey = selectedPasskey()) {
            (new BAlert("Saved passkey — Summit", ("Site: " + passkey->site + "\nAccount: " + passkey->account
                + "\n\nA passkey Summit made for this site. Its private key stays in the key store (keyring "
                "\u201cSummit passkeys\u201d) and is never shown.").c_str(), "OK"))->Go(nullptr);
            return;
        }
        // Shown only after the user is confirmed (#421): fingerprint or
        // primary password.
        if (auto* row = fAccounts->CurrentSelection(); row && !selectedPasskey()) {
            BMessage allowed(showAllowed);
            allowed.AddPointer("row", row);
            vault::RunWhenAllowed(BMessenger(this), allowed, BMessage(), "show a saved password", true);
        }
        return;
    }
    case showAllowed: {
        if (fAccounts->CurrentSelection() != message->GetPointer("row", nullptr)) return;
        if (auto account = selected()) {
            (new BAlert("Saved password — Summit", ("Site: " + account->origin + "\nAccount: " + account->username
                + "\nPassword: " + (account->locked ? std::string("(locked)") : account->password)).c_str(), "OK"))->Go(nullptr);
            std::fill(account->password.begin(), account->password.end(), '\0');
        }
        return;
    }
    case primaryPassword: vault::ShowPrimaryPasswordWindow(); return;
    case checkPasswords: {
        // Password health (#423): weak and reused passwords are found here;
        // the breach check asks Have I Been Pwned, only when the user says so.
        auto* question = new BAlert("Check passwords — Summit", "Summit looks for weak and reused passwords on this "
            "computer.\n\nIt can also check them against passwords known from data breaches with Have I Been Pwned "
            "(haveibeenpwned.com): only the first 5 characters of each password's SHA-1 hash are sent, never the password "
            "or the site.", "Cancel", "Check here only", "Also check breaches", B_WIDTH_AS_USUAL, B_IDEA_ALERT);
        question->SetShortcut(0, B_ESCAPE);
        const int32 answer = question->Go();
        if (answer < 1) return;
        BMessage allowed(checkAllowed);
        allowed.AddBool("breaches", answer == 2);
        vault::RunWhenAllowed(BMessenger(this), allowed, BMessage(), "check your saved passwords", false);
        return;
    }
    case checkAllowed: {
        std::thread([target = BMessenger(this), breaches = message->GetBool("breaches", false)] {
            auto accounts = PasswordStore::Accounts();
            std::map<std::string, std::vector<std::string>> byPassword;
            std::vector<std::string> weak;
            for (const auto& account : accounts) {
                if (account.locked || account.password.empty()) continue;
                const std::string label = (account.origin.starts_with("https://") ? account.origin.substr(8) : account.origin)
                    + (account.username.empty() ? "" : " (" + account.username + ")");
                byPassword[account.password].push_back(label);
                if (WeakPassword(account.password)) weak.push_back(label);
            }
            std::vector<std::string> reused, breached;
            std::string error;
            // Summit's own connections (#625): the breach check needs its switch.
            if (breaches && !summit::OwnConnectionAllowed("password-check"))
                error = summit::OwnConnectionOffText("password-check"), error.pop_back();
            for (const auto& [password, labels] : byPassword) {
                if (labels.size() > 1)
                    for (const auto& label : labels) reused.push_back(label);
                if (!breaches || !error.empty()) continue;
                unsigned char digest[SHA_DIGEST_LENGTH];
                SHA1(reinterpret_cast<const unsigned char*>(password.data()), password.size(), digest);
                static constexpr char hex[] = "0123456789ABCDEF";
                std::string sha1;
                for (unsigned char byte : digest) { sha1 += hex[byte >> 4]; sha1 += hex[byte & 15]; }
                const std::string url = "https://api.pwnedpasswords.com/range/" + sha1.substr(0, 5);
                std::string body;
                network::OwnRequest request(url);
                curl_slist* headers = curl_slist_append(nullptr, "Add-Padding: true");
                curl_easy_setopt(request.Handle(), CURLOPT_HTTPHEADER, headers);
                request.TimeLimit(std::chrono::seconds(30));
                request.Body(+[](char* data, size_t size, size_t count, void* out) {
                    auto* text = static_cast<std::string*>(out);
                    if (text->size() < 4 * 1024 * 1024) text->append(data, size * count);
                    return size * count;
                }, &body);
                const CURLcode result = request.Perform();
                curl_slist_free_all(headers);
                if (result != CURLE_OK || request.Status() != 200) {
                    error = result != CURLE_OK ? request.Error() : "the server answered " + std::to_string(request.Status());
                    while (error.ends_with('.')) error.pop_back();
                    continue;
                }
                if (const unsigned long count = BreachCount(body, sha1))
                    for (const auto& label : labels) breached.push_back(label + ", seen " + std::to_string(count) + " times");
            }
            for (auto& account : accounts) OPENSSL_cleanse(account.password.data(), account.password.size());
            std::string text;
            auto section = [&](const char* title, const std::vector<std::string>& labels) {
                if (labels.empty()) return;
                text += std::string(title) + "\n";
                for (size_t i = 0; i < labels.size() && i < 12; ++i) text += "  \u2022 " + labels[i] + "\n";
                if (labels.size() > 12) text += "  and " + std::to_string(labels.size() - 12) + " more\n";
                text += "\n";
            };
            section("Found in data breaches (change these first):", breached);
            section("Used on more than one site:", reused);
            section("Weak (easy to guess):", weak);
            if (text.empty()) text = accounts.empty() ? "No passwords are saved." : "No weak or reused passwords were found"
                + std::string(breaches && error.empty() ? ", and none is known from a data breach." : ".");
            if (breaches && !error.empty()) text += "\nThe breach check did not finish: " + error + ".";
            BMessage done(checkDone);
            done.AddString("text", text.c_str());
            target.SendMessage(&done);
        }).detach();
        return;
    }
    case checkDone:
        (new BAlert("Check passwords — Summit", message->GetString("text", ""), "OK", nullptr, nullptr, B_WIDTH_AS_USUAL,
            B_INFO_ALERT))->Go(nullptr);
        return;
    case removeAccount: {
        // A removed passkey cannot sign in again; the site keeps its public
        // key until the account's settings remove it there too.
        auto* confirmed = new BMessage(removeAccountConfirmed);
        BAlert* alert = nullptr;
        const auto whose = [](const std::string& user, const std::string& site) {
            return (user.empty() ? std::string() : " of “" + DisplayText(user, 80) + "”") + " for " + DisplayText(site, 120);
        };
        if (auto* passkey = selectedPasskey()) {
            confirmed->AddString("site", passkey->site.c_str());
            confirmed->AddString("credential", passkey->credential.c_str());
            alert = LossAlert("Remove passkey", ("Remove the passkey" + whose(passkey->account, passkey->site)
                + "?\n\nYou can no longer sign in with it. The site may not let you in unless you have another way to sign in.").c_str(), "Remove");
        } else if (auto account = selected()) {
            confirmed->AddString("origin", account->origin.c_str());
            confirmed->AddString("username", account->username.c_str());
            std::fill(account->password.begin(), account->password.end(), '\0');
            alert = LossAlert("Remove password", ("Remove the saved password" + whose(account->username, account->origin.substr(account->origin.find("://") == std::string::npos ? 0 : account->origin.find("://") + 3))
                + "?\n\nSummit cannot bring it back.").c_str(), "Remove");
        }
        if (alert) alert->Go(new BInvoker(confirmed, this));
        else delete confirmed;
        return;
    }
    case removeAccountConfirmed:
        if (message->GetInt32("which", 0) != 1) return;
        if (message->HasString("credential")) PasskeyStore::Remove(message->GetString("site", ""), message->GetString("credential", ""));
        else PasswordStore::Remove(message->GetString("origin", ""), message->GetString("username", ""));
        ShowAccounts();
        return;
    case chooseFolder: {
        BMessenger target(this);
        BMessage chosen(folderChosen);
        fPanel = std::make_unique<BFilePanel>(B_OPEN_PANEL, &target, nullptr, B_DIRECTORY_NODE, false, &chosen);
        fPanel->Window()->SetTitle("Folder for downloads — Summit");
        fPanel->SetButtonLabel(B_DEFAULT_BUTTON, "Choose");
        std::string ignored;
        if (const auto now = DownloadFolderNow({ fFolder, false }, ignored); !now.empty()) fPanel->SetPanelDirectory(now.c_str());
        fPanel->Show();
        return;
    }
    case useUsualFolder: case folderChosen: {
        std::string folder;
        if (message->what == folderChosen) {
            entry_ref ref;
            if (message->FindRef("refs", &ref) != B_OK) return;
            BEntry entry(&ref, true);
            BPath path;
            if (entry.InitCheck() != B_OK || entry.GetPath(&path) != B_OK) return;
            folder = path.Path();
            if (const auto problem = downloads::FolderProblem(folder); !problem.empty()) {
                fFolderProblem->Refuse(nullptr, folder + " " + problem + ".");
                return;
            }
            std::string ignored;
            if (folder == UsualDownloadFolder(ignored)) folder.clear();
        }
        fFolderProblem->Clear(nullptr);
        ShowDownloadFolder(folder);
        BMessage changed(kPreferencesChanged);
        changed.AddString("download_folder", folder.c_str());
        fOwner.SendMessage(&changed);
        return;
    }
    case exportPasswords: {
        // Warned before anything is written, and the user confirmed (#421).
        auto* question = new BAlert("Export passwords — Summit", "The file will hold your saved passwords unencrypted: "
            "anyone and any program that can read it gets them. Keep it safe, and delete it when you no longer need it.",
            "Cancel", "Export…", nullptr, B_WIDTH_AS_USUAL, B_WARNING_ALERT);
        question->SetShortcut(0, B_ESCAPE);
        const int32 answer = question->Go();
        if (answer == 1) vault::RunWhenAllowed(BMessenger(this), BMessage(exportAllowed), BMessage(), "export your saved passwords", true);
        return;
    }
    case importPasswords: case exportAllowed: {
        BMessenger target(this);
        const bool import = message->what == importPasswords;
        BMessage chosen(import ? importChosen : exportChosen);
        fPanel = std::make_unique<BFilePanel>(import ? B_OPEN_PANEL : B_SAVE_PANEL, &target, nullptr, 0, false, &chosen);
        if (!import) fPanel->SetSaveText("Summit passwords.csv");
        fPanel->Window()->SetTitle(import ? "Import passwords (CSV) — Summit" : "Export passwords — Summit");
        fPanel->Show();
        return;
    }
    case importChosen: {
        entry_ref ref;
        if (message->FindRef("refs", &ref) != B_OK) return;
        BPath path(&ref);
        std::ifstream file(path.Path());
        std::stringstream text;
        text << file.rdbuf();
        std::string error;
        const size_t imported = PasswordStore::ImportCSV(text.str(), error);
        (new BAlert("Import passwords — Summit", imported ? ("Imported " + std::to_string(imported)
            + (imported == 1 ? " account." : " accounts.")).c_str() : error.c_str(), "OK"))->Go(nullptr);
        ShowAccounts();
        return;
    }
    case exportChosen: {
        entry_ref directory;
        const char* name = nullptr;
        if (message->FindRef("directory", &directory) != B_OK || message->FindString("name", &name) != B_OK) return;
        BPath path(&directory);
        path.Append(name);
        auto csv = PasswordStore::ExportCSV();
        BFile file(path.Path(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
        // Readable by the user only, before anything is in it.
        const bool written = file.InitCheck() == B_OK && file.SetPermissions(0600) == B_OK
            && file.Write(csv.data(), csv.size()) == ssize_t(csv.size());
        std::fill(csv.begin(), csv.end(), '\0');
        if (written) BNodeInfo(&file).SetType("text/csv");
        else (new BAlert("Export passwords — Summit", "The file could not be written.", "OK"))->Go(nullptr);
        return;
    }
    }
    BGroupView::MessageReceived(message);
}
}
