// The address field as a command palette (#631): browser commands,
// Preferences sections, the calculator and "*.new" quick create as rows
// under the field (core/Commands.h). A command runs its menu item, so it
// does what the menu does, and its row shows the menu item's keys.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "AddressSuggestions.h"
#include "ExtensionShortcuts.h"
#include "FeatureMessages.h"
#include "FeedService.h"
#include "Messages.h"
#include "PageTranslation.h"
#include "ResponsiveDesign.h"
#include "SharedProfile.h"
#include "SourceView.h"
#include "core/Commands.h"
#include <Application.h>
#include <MenuBar.h>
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
};
constexpr Binding kBindings[] = {
    {"new-tab", kNewTab}, {"new-window", kNewWindow}, {"new-private-window", kNewPrivateWindow},
    {"new-tor-window", kNewTorWindow}, {"new-tor-circuit", kNewTorCircuit}, {"reopen-closed-tab", kReopenTab},
    {"close-tab", kCloseTab}, {"duplicate-tab", kDuplicateTab, false}, {"reload", kReload},
    {"reader", kToggleReader, false}, {"picture-in-picture", kPictureInPicture}, {"translate-page", kTranslatePage},
    {"find", kFind}, {"print", kPrint}, {"save-page", kSavePage}, {"save-pdf", kSaveAsPDF},
    {"view-source", kViewPageSource}, {"developer-tools", kShowDeveloperTools}, {"responsive-design", kResponsiveDesign},
    {"zoom-in", kZoomIn}, {"zoom-out", kZoomOut}, {"actual-size", kZoomReset}, {"bookmark", kBookmark},
    {"show-bookmarks", kShowBookmarks}, {"show-history", kShowHistory}, {"clear-history", kClearHistory},
    {"downloads", kToggleDownloadsPanel}, {"extensions", kShowExtensions}, {"add-reading-list", kAddToReadingList},
    {"show-reading-list", kShowReadingList}, {"feeds", kShowFeeds}, {"privacy-report", kShowPrivacyReport},
    {"copy-clean-link", kCopyCleanLink}, {"copy-address", kCopyAddress}, {"copy-markdown", kCopyMarkdown},
    {"copy-highlight-link", kCopyLinkWithHighlight}, {"start-speaking", kStartSpeaking}, {"share", kSharePage},
    {"install-app", kInstallWebApp}, {"vertical-tabs", kToggleVerticalTabs}, {"bookmarks-bar", kToggleBookmarksBar},
    {"lock-private-windows", kLockPrivateWindows}, {"preferences", kShowPreferences},
};

const Binding* FindBinding(std::string_view id)
{
    for (const auto& binding : kBindings)
        if (binding.id == id) return &binding;
    return nullptr;
}

BMenuItem* FindItem(BMenu* menu, uint32 what)
{
    if (!menu) return nullptr;
    for (int32 i = 0; auto* item = menu->ItemAt(i); ++i) {
        if (auto* submenu = item->Submenu()) {
            if (auto* found = FindItem(submenu, what)) return found;
            continue;
        }
        // Developer Tools itself, not Select Element in Page (a panel).
        if (item->Message() && item->Message()->what == what && !item->Message()->HasString("panel")) return item;
    }
    return nullptr;
}

std::string KeyText(char key)
{
    if (key >= 'a' && key <= 'z') return std::string(1, static_cast<char>(key - 'a' + 'A'));
    return std::string(1, key);
}
}

BMenuItem* BrowserWindow::CommandMenuItem(std::string_view id) const
{
    const auto* binding = FindBinding(id);
    if (!binding || !binding->menu) return nullptr;
    return FindItem(const_cast<BrowserWindow*>(this)->KeyMenuBar(), binding->what);
}

std::string BrowserWindow::CommandShortcut(std::string_view id) const
{
    auto* item = CommandMenuItem(id);
    uint32 modifiers = 0;
    const char key = item ? item->Shortcut(&modifiers) : 0;
    if (!key) return {};
    // In the order ExtensionShortcutLabel names them (Haiku's menus).
    std::string text;
    if (modifiers & B_SHIFT_KEY) text += "Shift+";
    if (modifiers & B_CONTROL_KEY) text += ExtensionShortcuts::ControlKeyName() + "+";
    if (modifiers & B_OPTION_KEY) text += ExtensionShortcuts::OptionKeyName() + "+";
    return text + ExtensionShortcuts::CommandKeyName() + "+" + KeyText(key);
}

void BrowserWindow::AddCommandRows(const std::string& typed, std::vector<SuggestionRow>& rows)
{
    if (fPopup || !fWebApp.empty()) return;
    const auto* tab = ActiveTab();
    const commands::Where where{tab && tab->view && (tab->url.starts_with("http://") || tab->url.starts_with("https://")
        || tab->url.starts_with("file:")), fPrivate, fTor};
    auto supported = [this](std::string_view id) {
        if (id.starts_with("settings:")) return true;
        const auto* binding = FindBinding(id);
        return binding && (!binding->menu || CommandMenuItem(id));
    };
    auto shortcut = [this](std::string_view id) { return CommandShortcut(id); };
    const int64_t now = std::time(nullptr);
    auto found = fShared->Read([&](const Profile& profile) {
        return commands::Suggest(typed, where, profile.commandPicks, now, 5, supported, shortcut);
    });
    size_t at = rows.empty() ? 0 : 1;
    for (auto& found : found) {
        SuggestionRow row;
        row.fill = typed;
        if (found.kind == Suggestion::Kind::Calculator) {
            row.kind = SuggestionRow::Kind::Calculator;
            row.title = found.title;
            row.detail = "Enter copies " + found.url;
            row.url = found.url;
            rows.insert(rows.begin(), std::move(row));
            ++at;
            continue;
        }
        if (found.kind == Suggestion::Kind::QuickCreate) {
            row.kind = SuggestionRow::Kind::Visit;
            row.title = found.title;
            row.detail = ShortAddress(found.url);
            row.url = row.fill = found.url;
        } else {
            const auto* command = commands::Find(found.command);
            row.kind = SuggestionRow::Kind::Command;
            row.title = found.title;
            row.detail = command && commands::IsSettings(*command) ? "Preferences" : "";
            row.command = found.command;
            row.shortcut = found.label;
        }
        // Chosen for this text before: first (after a result), Enter's.
        const bool calculated = !rows.empty() && rows.front().kind == SuggestionRow::Kind::Calculator;
        rows.insert(rows.begin() + (found.preferred ? (calculated ? 1 : 0) : std::min(at, rows.size())), std::move(row));
        ++at;
    }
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
    HideSuggestions();
    // The field shows the page's address again, and the page has the focus,
    // as after Escape.
    fAddressTyped.clear();
    fAutofill = { };
    if (auto* tab = ActiveTab()) {
        fAddressShown = DisplayURL(tab->ShownURL());
        fAddress->SetText(fAddressShown.c_str());
        if (tab->view) tab->view->MakeFocus(true);
    }
    if (commands::IsSettings(*command)) {
        BMessage show(kShowPreferences);
        show.AddString("tab", std::string(commands::Section(*command)).c_str());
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
        PostMessage(binding->what);
        return true;
    }
    return false;
}
}
#endif
