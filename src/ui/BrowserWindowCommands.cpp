// The address field as a command palette (#631): browser commands,
// Preferences sections, the calculator and "*.new" quick create as rows
// under the field (core/Commands.h). A command runs its menu item, so it
// does what the menu does, and its row shows the menu item's keys.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "Chrome.h"
#include "AddressSuggestions.h"
#include "ExtensionShortcuts.h"
#include "FeatureMessages.h"
#include "FeedService.h"
#include "Messages.h"
#include "PageTweaksPanel.h"
#include "PageTranslation.h"
#include "ResponsiveDesign.h"
#include "SharedProfile.h"
#include "ShortcutKeys.h"
#include "SourceView.h"
#include "core/Commands.h"
#include "core/SettingsIndex.h"
#include "core/Shortcuts.h"
#include <OS.h>
#include <cctype>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <Application.h>
#include <MenuBar.h>
#include <MessageRunner.h>
#include <MenuItem.h>
#include <StringView.h>
#include <TextControl.h>
#include <WebKit/WebKitView.h>
#include <ctime>

namespace summit {
namespace {
// The registry's ids and the messages of the menu items that run them.
struct Binding {
    std::string_view id;
    uint32 what;
    // Not in a menu: the message is sent as it is (the toolbar's Reader
    // button, the tab menu's Duplicate Tab).
    bool menu = true;
    // The message's "action", where several items share one (Tiling).
    const char* action = nullptr;
};
constexpr Binding kBindings[] = {
    {"new-tab", kNewTab}, {"new-live-folder", kNewLiveFolder}, {"new-small-window", kNewSmallWindow}, {"small-window", kSmallWindow}, {"back", kBack, false}, {"forward", kForward, false},
    {"scroll-top", kScrollToTop, false}, {"scroll-bottom", kScrollToBottom, false}, {"new-window", kNewWindow}, {"new-private-window", kNewPrivateWindow},
    {"new-tor-window", kNewTorWindow}, {"new-tor-circuit", kNewTorCircuit}, {"reopen-closed-tab", kReopenTab},
    {"close-tab", kCloseTab}, {"duplicate-tab", kDuplicateTab, false}, {"reload", kReload}, {"focus-address", kFocusAddress},
    {"reader", kToggleReader, false}, {"picture-in-picture", kPictureInPicture}, {"translate-page", kTranslatePage},
    {"find", kFind}, {"find-replace", kFindReplace}, {"find-selection", kFindSelection},
    {"jump-to-selection", kJumpToSelection}, {"email-page", kEmailPage}, {"print", kPrint}, {"save-page", kSavePage}, {"save-pdf", kSaveAsPDF},
    {"capture-visible", kCaptureVisible}, {"capture-page", kCapturePage}, {"capture-area", kCaptureArea},
    {"view-source", kViewPageSource}, {"developer-tools", kShowDeveloperTools}, {"responsive-design", kResponsiveDesign},
    {"zoom-in", kZoomIn}, {"zoom-out", kZoomOut}, {"actual-size", kZoomReset}, {"bookmark", kBookmark},
    {"show-bookmarks", kShowBookmarks}, {"show-history", kShowHistory}, {"clear-history", kClearHistory},
    {"downloads", kToggleDownloadsPanel}, {"extensions", kShowExtensions}, {"add-reading-list", kAddToReadingList},
    {"show-reading-list", kShowReadingList}, {"show-archive", kShowArchive}, {"feeds", kShowFeeds}, {"privacy-report", kShowPrivacyReport},
    {"copy-clean-link", kCopyCleanLink}, {"copy-address", kCopyAddress}, {"copy-markdown", kCopyMarkdown},
    {"copy-highlight-link", kCopyLinkWithHighlight}, {"start-speaking", kStartSpeaking}, {"share", kSharePage},
    {"install-app", kInstallWebApp}, {"vertical-tabs", kToggleVerticalTabs}, {"sidebar-side", kSidebarSide}, {"bookmarks-bar", kToggleBookmarksBar},
    {"compact-mode", kToggleCompactMode}, {"page-tweaks", kTogglePageTweaks}, {"focus-mode", kToggleFocusMode}, {"task-manager", kShowTaskManager},
    {"mute-site", kToggleSiteMute}, {"next-tab", kNextTab}, {"previous-tab", kPreviousTab},
    {"next-space", kSwitchSpace, true, "next"}, {"previous-space", kSwitchSpace, true, "previous"},
    {"merge-windows", kMergeWindows}, {"rename-tab", kRenameTab}, {"tab-icon", kChangeTabIcon}, {"tidy-tabs", kTidyTabs},
    {"split-view", kTileCommand, false, "toggle"}, {"next-pane", kTileCommand, true, "next-tile"}, {"previous-pane", kTileCommand, true, "previous-tile"},
    {"device-tabs", kShowDeviceTabs, false}, {"undo-tabs", kUndoTabChange},
    {"import-browser", kImportFromBrowser}, {"media-controls", kMediaMenu}, {"add-search-engine", kAddSearchEngine},
    {"redo-tabs", kRedoTabChange},
    {"mute-all-tabs", kTabCommand, false, "mute-all-tabs"}, {"pause-all-media", kTabCommand, false, "pause-all-media"},
    {"new-space", kTabCommand, false, "new-space"}, {"move-to-space", kTabCommand, false, "move-to-space"}, {"clear-space", kTabCommand, false, "clear-space"},
    {"watch-page", kTabCommand, false, "watch-page"},
    {"lock-space", kTabCommand, false, "lock-space"}, {"lock-spaces", kTabCommand, false, "lock-spaces"},
    {"space-1", kTabCommand, false, "space-1"}, {"space-2", kTabCommand, false, "space-2"}, {"space-3", kTabCommand, false, "space-3"},
    {"space-4", kTabCommand, false, "space-4"}, {"space-5", kTabCommand, false, "space-5"}, {"space-6", kTabCommand, false, "space-6"},
    {"space-7", kTabCommand, false, "space-7"}, {"space-8", kTabCommand, false, "space-8"}, {"space-9", kTabCommand, false, "space-9"},
    {"pin-tab", kTabCommand, false, "pin-tab"}, {"favorite-tab", kTabCommand, false, "favorite-tab"}, {"back-to-pin", kTabCommand, false, "back-to-pin"},
    {"return-pins", kTabCommand, false, "return-pins"}, {"copy-space-links", kTabCommand, false, "copy-space-links"}, {"export-spaces", kTabCommand, false, "export-spaces"}, {"new-pin-folder", kTabCommand, false, "new-pin-folder"}, {"unload-tab", kTabCommand, false, "unload-tab"},
    {"close-other-tabs", kTabCommand, false, "close-other-tabs"}, {"close-duplicate-tabs", kTabCommand, false, "close-duplicate-tabs"},
    {"sort-tabs-site", kTabCommand, false, "sort-tabs-site"}, {"sort-tabs-title", kTabCommand, false, "sort-tabs-title"},
    {"pane-left", kTabCommand, false, "pane-left"}, {"pane-right", kTabCommand, false, "pane-right"},
    {"pane-up", kTabCommand, false, "pane-up"}, {"pane-down", kTabCommand, false, "pane-down"},
    {"lock-private-windows", kLockPrivateWindows}, {"preferences", kShowPreferences},
};

const Binding* FindBinding(std::string_view id)
{
    for (const auto& binding : kBindings)
        if (binding.id == id) return &binding;
    return nullptr;
}

BMenuItem* FindItem(BMenu* menu, uint32 what, const char* action = nullptr)
{
    if (!menu) return nullptr;
    for (int32 i = 0; auto* item = menu->ItemAt(i); ++i) {
        if (auto* submenu = item->Submenu()) {
            if (auto* found = FindItem(submenu, what, action)) return found;
            continue;
        }
        // Developer Tools itself, not Select Element in Page (a panel).
        if (item->Message() && item->Message()->what == what && !item->Message()->HasString("panel")
            && (!action || std::string_view(item->Message()->GetString("action", "")) == action)) return item;
    }
    return nullptr;
}

// Keys menus can show (BMenuItem shortcuts are characters): the registry's
// names and the characters for them.
constexpr struct {
    const char* name;
    char key;
} kNamedKeys[] = {
    {"Tab", B_TAB}, {"Space", B_SPACE}, {"Up", B_UP_ARROW}, {"Down", B_DOWN_ARROW}, {"Left", B_LEFT_ARROW},
    {"Right", B_RIGHT_ARROW}, {"Home", B_HOME}, {"End", B_END}, {"PageUp", B_PAGE_UP}, {"PageDown", B_PAGE_DOWN},
    {"Delete", B_DELETE},
};

std::string KeyText(char key)
{
    for (const auto& named : kNamedKeys)
        if (key == named.key) return named.name;
    if (key >= 'a' && key <= 'z') return std::string(1, static_cast<char>(key - 'a' + 'A'));
    return std::string(1, key);
}

constexpr uint32 kShortcutModifiers = B_SHIFT_KEY | B_OPTION_KEY | B_CONTROL_KEY;

// "Mod+Shift+L" -> 'L' and B_SHIFT_KEY; false for keys a menu cannot have.
bool MenuKeys(const std::string& text, char& key, uint32& modifiers)
{
    const auto keys = shortcuts::Parse(text);
    if (!keys) return false;
    modifiers = (keys->shift ? B_SHIFT_KEY : 0) | (keys->option ? B_OPTION_KEY : 0) | (keys->control ? B_CONTROL_KEY : 0);
    if (keys->key.size() == 1) {
        key = keys->key[0];
        return true;
    }
    for (const auto& named : kNamedKeys)
        if (keys->key == named.name) {
            key = named.key;
            return true;
        }
    return false;
}

std::string RegistryKeys(char key, uint32 modifiers)
{
    if (!key) return {};
    shortcuts::Keys keys;
    keys.shift = modifiers & B_SHIFT_KEY;
    keys.option = modifiers & B_OPTION_KEY;
    keys.control = modifiers & B_CONTROL_KEY;
    keys.key = KeyText(key);
    return shortcuts::Format(keys);
}

int64 NowMs()
{
    return system_time() / 1000;
}
}

std::string ShortcutKeysOf(const BMessage& keyDown)
{
    const uint32 modifiers = keyDown.GetInt32("modifiers", 0);
    if (!(modifiers & B_COMMAND_KEY)) return {};
    int32 raw = keyDown.GetInt32("raw_char", 0);
    if (!raw) raw = static_cast<unsigned char>(keyDown.GetString("bytes", "")[0]);
    if (raw <= 0 || raw > 0x7e) return {};
    return RegistryKeys(static_cast<char>(std::tolower(raw)), modifiers & kShortcutModifiers);
}

// What the shortcut editor shows for registry keys, in this keyboard's
// names (as the menus show them): "Shift+Alt+L".
std::string ShortcutKeysLabel(const std::string& text)
{
    const auto keys = shortcuts::Parse(text);
    if (!keys) return text;
    std::string label;
    if (keys->shift) label += "Shift+";
    if (keys->control) label += ExtensionShortcuts::ControlKeyName() + "+";
    if (keys->option) label += ExtensionShortcuts::OptionKeyName() + "+";
    return label + ExtensionShortcuts::CommandKeyName() + "+" + keys->key;
}

bool HasShortcutRow(std::string_view command)
{
    return FindBinding(command);
}

bool ShortcutKeysForMenu(const std::string& text)
{
    char key = 0;
    uint32 modifiers = 0;
    return text.empty() || MenuKeys(text, key, modifiers);
}

void BrowserWindow::ApplyShortcutSettings()
{
    auto settings = fShared->Read([](const Profile& profile) { return profile.shortcuts; });
    if (fShortcutsApplied && settings == fShortcutSettings) return;
    BMenuBar* bar = KeyMenuBar();
    if (!bar) return;
    // The menus' own keys, once: the defaults, and the registry's for this
    // front end where they differ (air/OS's Copy Address).
    static bool defaultsSet = false;
    // The spaces' menu has no items in a private window, which may be the
    // first one.
    std::map<std::string, std::string> frontEndDefaults {
        {"next-space", RegistryKeys(kNextSpaceKey, kSwitchSpaceModifiers)},
        {"previous-space", RegistryKeys(kPreviousSpaceKey, kSwitchSpaceModifiers)},
    };
    // Items whose keys change get them in a second pass: BWindow keeps one
    // shortcut per key, and an item giving up its keys removes that key's
    // shortcut, which may already be the item that took the keys.
    std::vector<std::tuple<BMenuItem*, char, uint32>> changes;
    // Keys somebody chose for a command are not a default's any more.
    std::set<std::string> chosen;
    for (const auto& [id, keys] : settings.keys) if (!keys.empty()) chosen.insert(keys);
    // Commands without a menu item (Back, Duplicate Tab) have their chosen
    // keys as the window's own shortcuts, set after the menus'.
    for (const auto& [id, keys] : fWindowShortcuts) RemoveShortcut(keys.first, keys.second | B_COMMAND_KEY);
    fWindowShortcuts.clear();
    for (const auto& binding : kBindings) {
        if (!binding.menu) continue;
        auto* item = FindItem(bar, binding.what, binding.action);
        if (!item) continue;
        auto [entry, added] = fMenuShortcutDefaults.try_emplace(std::string(binding.id));
        if (added) {
            uint32 modifiers = 0;
            const char key = item->Shortcut(&modifiers);
            entry->second = { key, modifiers & kShortcutModifiers };
        }
        const std::string menuDefault = RegistryKeys(entry->second.first, entry->second.second);
        if (const auto* command = commands::Find(binding.id); command && menuDefault != shortcuts::Normalize(command->shortcut))
            frontEndDefaults[std::string(binding.id)] = menuDefault;
        char key = entry->second.first;
        uint32 modifiers = entry->second.second;
        if (auto custom = settings.keys.find(std::string(binding.id)); custom != settings.keys.end()
            && !MenuKeys(custom->second, key, modifiers))
            key = 0, modifiers = 0;
        else if (custom == settings.keys.end() && chosen.contains(menuDefault)) key = 0, modifiers = 0;
        uint32 current = 0;
        const char now = item->Shortcut(&current);
        if (now != key || (current & kShortcutModifiers) != modifiers) {
            item->SetShortcut(0, 0);
            changes.emplace_back(item, key, modifiers);
        }
    }
    for (const auto& [item, key, modifiers] : changes)
        if (key) item->SetShortcut(key, modifiers | B_COMMAND_KEY);
    for (const auto& [id, keys] : settings.keys) {
        const auto* binding = FindBinding(id);
        char key = 0;
        uint32 modifiers = 0;
        if (!binding || binding->menu || keys.empty() || !MenuKeys(keys, key, modifiers) || !key) continue;
        auto* run = new BMessage(kRunCommand);
        run->AddString("command", id.c_str());
        AddShortcut(key, modifiers | B_COMMAND_KEY, run);
        fWindowShortcuts[id] = { key, modifiers };
    }
    if (!defaultsSet && fWebApp.empty() && !fPopup) {
        defaultsSet = true;
        shortcuts::SetFrontEndDefaults(std::move(frontEndDefaults));
        // The system's accessibility_keys filter (#1099): it takes S always,
        // the others while the screen reader runs.
        std::map<std::string, std::string> reader;
        for (const char* key : { "S", "F", "W", "R", "X", "Up", "Down", "H", "K", "J", "L", "D" }) reader[std::string("Mod+Option+") + key] = "the screen reader";
        for (const char* key : { "Up", "Down", "H", "K", "J", "L", "D" }) reader[std::string("Mod+Shift+Option+") + key] = "the screen reader";
        shortcuts::SetFrontEndKept(std::move(reader));
    }
    fShortcutSettings = std::move(settings);
    fShortcutsApplied = true;
    fPressAgain.Clear();
    // Extensions' keys give way to Summit's (ExtensionShortcuts), now these.
    // Not a Tor window's: its own command would take Command+Shift+U in every
    // window (#1045).
    if (fWebApp.empty() && !fPopup && !fTor) {
        std::vector<std::pair<ExtensionShortcutKeys, std::string>> shortcuts;
        CollectMenuShortcuts(bar, shortcuts);
        for (unsigned number = '1'; number <= '9'; ++number)
            shortcuts.emplace_back(ExtensionShortcutKeys { number, ExtensionShortcutKeys::Command }, "Select tab " + std::string(1, char(number)));
        ExtensionShortcuts::Default().SetBrowserShortcuts(std::move(shortcuts));
    }
}

// An item of a menu that is filled again and again, before it is added: its
// default keys, and the user's instead once they are known.
void BrowserWindow::SetCommandKeys(BMenuItem* item, const std::string& id, char key, uint32 modifiers)
{
    fMenuShortcutDefaults.try_emplace(id, key, modifiers);
    if (auto custom = fShortcutSettings.keys.find(id); fShortcutsApplied && custom != fShortcutSettings.keys.end()
        && !MenuKeys(custom->second, key, modifiers))
        key = 0, modifiers = 0;
    item->SetShortcut(key, key ? modifiers | B_COMMAND_KEY : 0);
}

std::string BrowserWindow::CommandForKey(const BMessage& keyDown) const
{
    const std::string keys = ShortcutKeysOf(keyDown);
    if (keys.empty()) return {};
    BMenuBar* bar = const_cast<BrowserWindow*>(this)->KeyMenuBar();
    for (const auto& binding : kBindings) {
        if (!binding.menu) continue;
        auto* item = FindItem(bar, binding.what, binding.action);
        // One space: nothing to switch to, and the keys are the page's.
        if (binding.what == kSwitchSpace && item && !item->IsEnabled()) continue;
        uint32 modifiers = 0;
        const char key = item ? item->Shortcut(&modifiers) : 0;
        if (key && RegistryKeys(static_cast<char>(std::tolower(static_cast<unsigned char>(key))), modifiers & kShortcutModifiers)
            == keys)
            return std::string(binding.id);
    }
    for (const auto& [id, shortcut] : fWindowShortcuts)
        if (RegistryKeys(static_cast<char>(std::tolower(static_cast<unsigned char>(shortcut.first))), shortcut.second) == keys) return id;
    return {};
}

// Whether a Command key press stays Summit's rather than going to the page
// first (#465): the command's policy (#642), or a press within 3 s of the
// page having used the keys of an "ask" command.
bool BrowserWindow::ShortcutReserved(const BMessage& keyDown, const std::string& command)
{
    if (command.empty()) return false;
    if (shortcuts::PolicyFor(fShortcutSettings, command) == shortcuts::Policy::Browser) return true;
    if (fPressAgain.Take(ShortcutKeysOf(keyDown), NowMs()) == command) {
        if (!fFullScreenNotice->IsHidden(fFullScreenNotice)) fFullScreenNotice->Hide();
        return true;
    }
    return false;
}

// The page answers every Command key it is given: B_WEBKIT_KEY_NOT_HANDLED
// when it did not use it (Summit's shortcut then runs), B_WEBKIT_KEY_HANDLED
// when it did (PageKeyUsed).

void BrowserWindow::GaveKeyToPage(const BMessage& keyDown, const std::string& command)
{
    if (command.empty() || keyDown.GetInt32("be:key_repeat", 0) > 0 || fFullScreenTab
        || shortcuts::PolicyFor(fShortcutSettings, command) != shortcuts::Policy::Ask)
        return;
    fAskPending = {command, ShortcutKeysOf(keyDown)};
}

void BrowserWindow::PageKeyReturned(const BMessage& keyDown)
{
    // The page did not use it: Summit's command runs (the caller), and a
    // notice for an earlier press goes.
    if (!fAskPending.command.empty() && fAskPending.keys == ShortcutKeysOf(keyDown)) fAskPending = {};
    if (fPressAgain.Take(ShortcutKeysOf(keyDown), NowMs()).size() && !fFullScreenNotice->IsHidden(fFullScreenNotice))
        fFullScreenNotice->Hide();
}

// The page used an "ask" command's keys: "Press Alt+L again to Focus
// Address", for 3 s.
void BrowserWindow::PageKeyUsed(const BMessage& keyDown)
{
    if (fAskPending.command.empty() || fAskPending.keys != ShortcutKeysOf(keyDown)) return;
    const auto pending = fAskPending;
    fAskPending = {};
    const auto* entry = commands::Find(pending.command);
    if (!entry || fFullScreenTab) return;
    fPressAgain.PageUsed(pending.command, pending.keys, NowMs());
    fFullScreenNotice->SetText(shortcuts::PressAgainText(CommandShortcut(pending.command), entry->label).c_str());
    if (fFullScreenNotice->IsHidden(fFullScreenNotice)) fFullScreenNotice->Show();
    BMessage hide('fsnh');
    hide.AddInt32("serial", ++fFullScreenNoticeSerial);
    fFullScreenNoticeTimer = std::make_unique<BMessageRunner>(BMessenger(this), &hide, shortcuts::kPressAgainMs * 1000, 1);
}

BMenuItem* BrowserWindow::CommandMenuItem(std::string_view id) const
{
    const auto* binding = FindBinding(id);
    if (!binding || !binding->menu) return nullptr;
    return FindItem(const_cast<BrowserWindow*>(this)->KeyMenuBar(), binding->what, binding->action);
}

std::string BrowserWindow::CommandShortcut(std::string_view id) const
{
    auto* item = CommandMenuItem(id);
    uint32 modifiers = 0;
    char key = item ? item->Shortcut(&modifiers) : 0;
    if (const auto own = fWindowShortcuts.find(id); own != fWindowShortcuts.end()) std::tie(key, modifiers) = own->second;
    if (!key) return {};
    // In the order ExtensionShortcutLabel names them (Haiku's menus).
    std::string text;
    if (modifiers & B_SHIFT_KEY) text += "Shift+";
    if (modifiers & B_CONTROL_KEY) text += ExtensionShortcuts::ControlKeyName() + "+";
    if (modifiers & B_OPTION_KEY) text += ExtensionShortcuts::OptionKeyName() + "+";
    return text + ExtensionShortcuts::CommandKeyName() + "+" + KeyText(key);
}

std::vector<Suggestion> BrowserWindow::CommandRows(const std::string& typed)
{
    if (fPopup || !fWebApp.empty()) return {};
    const auto* tab = ActiveTab();
    const commands::Where where{tab && tab->view && (tab->url.starts_with("http://") || tab->url.starts_with("https://")
        || tab->url.starts_with("file:")), fPrivate, fTor};
    auto supported = [this](std::string_view id) {
        if (id.starts_with("settings:")) return true;
        if (id.starts_with("setting:")) {
            const auto* setting = settings::Find(id.substr(8));
            return setting && (setting->platforms & settings::kAirOS);
        }
        if (id == "split-view" && (fMobile || (fTabs.size() < 2 && !TilingOf(fSelected)))) return false;
        if ((id == "next-pane" || id == "previous-pane") && !ShownTiling()) return false;
        if ((id == "next-space" || id == "previous-space") && (!SpacesOn() || fSpaceList.size() < 2)) return false;
        const auto* binding = FindBinding(id);
        if (binding && binding->what == kTabCommand) return TabCommandFits(std::string(id));
        return binding && (!binding->menu || CommandMenuItem(id));
    };
    auto shortcut = [this](std::string_view id) { return CommandShortcut(id); };
    const int64_t now = std::time(nullptr);
    // Not inside Read(): what fits this window may look into the profile too.
    const auto picks = fShared->Read([](const Profile& profile) { return profile.commandPicks; });
    return commands::Suggest(typed, where, picks, now, 5, supported, shortcut);
}

bool HasCommand(std::string_view id)
{
    return FindBinding(id) != nullptr;
}

bool BrowserWindow::RunCommand(const std::string& id, const std::string& typed)
{
    const auto* command = commands::Find(id);
    if (!command) return false;
    // Learning (#631): never from private or Tor windows, nor from an
    // off-the-record visit's tab.
    if (!fPrivate && !fTor && !Unrecorded(ActiveTab()))
        fShared->Change([&](Profile& profile) -> uint32 {
            commands::RecordPick(profile.commandPicks, typed, id, std::time(nullptr));
            return SharedProfile::kCommandPicksChanged;
        }, BMessenger(), false, true);
    RevertAddress();
    return PerformCommand(id);
}

void BrowserWindow::RevertAddress()
{
    HideSuggestions();
    // As after Escape.
    fAddressTyped.clear();
    fAutofill = { };
    if (auto* tab = ActiveTab()) {
        fAddressShown = DisplayURL(tab->ShownURL());
        fAddress->SetText(fAddressShown.c_str());
        FocusShown(*tab);
    }
}

bool BrowserWindow::PerformCommand(const std::string& id)
{
    const auto* command = commands::Find(id);
    if (!command) return false;
    if (commands::IsSettings(*command)) {
        BMessage show(kShowPreferences);
        show.AddString("tab", std::string(commands::Section(*command)).c_str());
        be_app->PostMessage(&show);
        return true;
    }
    if (commands::IsSetting(*command)) {
        BMessage show(kShowPreferences);
        show.AddString("setting", std::string(commands::SettingID(*command)).c_str());
        be_app->PostMessage(&show);
        return true;
    }
    if (auto* item = CommandMenuItem(id); item && item->Message()) {
        // As choosing the item: its message, to its target (this window
        // unless it names another).
        BMessage message(*item->Message());
        BLooper* looper = nullptr;
        if (BHandler* handler = item->Target(&looper); handler && looper) looper->PostMessage(&message, handler);
        else if (item->Messenger().IsValid()) item->Messenger().SendMessage(&message);
        else PostMessage(&message);
        return true;
    }
    if (const auto* binding = FindBinding(id); binding && !binding->menu) {
        BMessage message(binding->what);
        if (binding->action) message.AddString("action", binding->action);
        PostMessage(&message);
        return true;
    }
    return false;
}
}
#endif
