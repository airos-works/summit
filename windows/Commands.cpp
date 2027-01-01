#include "Browser.h"
#include "PageTweaks.h"
#include "DeviceTabs.h"
#include "Import.h"
#include "LiveFolders.h"
#include "PageTools.h"
#include "PictureInPicture.h"
#include "Preferences.h"
#include "Script.h"
#include "Translation.h"
#include "core/Commands.h"
#include "core/SettingsIndex.h"
#include "core/PageLinks.h"
#include "core/LinkPrivacy.h"
#include "core/Shortcuts.h"
#include <shellapi.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKPageFullScreenClient.h>
#include <WebKit/WKPagePrivate.h>
#include <WebKit/WKScriptMessageRef.h>
#include <WebKit/WKString.h>
#include <WebKit/WKUserContentControllerRef.h>
#include <WebKit/WKUserScriptRef.h>

// The shared command registry (core/Commands.h) and this front end's
// commands: the address field's palette, the menus' shortcut texts and the
// keys all go by the registry's ids.
namespace summit::win {
namespace {
struct Entry { std::string_view id; unsigned command; };
constexpr Entry entries[] = {
    { "new-tab", NewTab }, { "new-window", NewWindow }, { "new-private-window", PrivateWindow }, { "new-tor-window", TorWindow },
    { "reopen-closed-tab", UndoClose }, { "close-tab", CloseTab }, { "duplicate-tab", DuplicateTab },
    { "next-tab", NextTab }, { "previous-tab", PreviousTab }, { "next-space", NextSpace }, { "previous-space", PreviousSpace }, { "undo-tabs", UndoTabs }, { "redo-tabs", RedoTabs },
    { "back", Back }, { "forward", Forward }, { "reload", Reload }, { "scroll-top", ScrollTop }, { "scroll-bottom", ScrollBottom },
    { "focus-address", AddressBar }, { "find", Find }, { "find-replace", FindReplace }, { "capture-visible", CaptureVisible }, { "capture-page", CapturePage }, { "capture-area", CaptureArea }, { "developer-tools", Inspect },
    { "zoom-in", ZoomIn }, { "zoom-out", ZoomOut }, { "actual-size", ZoomReset }, { "bookmark", Star },
    { "device-tabs", OtherDevicesTabs }, { "import-browser", ImportBrowser }, { "new-live-folder", NewLiveFolder },
    { "new-small-window", NewSmallWindow }, { "small-window", OpenInSmallWindow },
    { "show-bookmarks", ShowBookmarks }, { "add-reading-list", AddReading }, { "show-reading-list", ShowReading }, { "feeds", ShowFeeds }, { "install-app", InstallApp }, { "privacy-report", ShowPrivacyReport }, { "bookmarks-bar", BookmarksBar }, { "show-history", HistoryMenu }, { "clear-history", ClearHistory }, { "downloads", Downloads }, { "save-page", SavePage }, { "view-source", ViewSource }, { "print", PrintPage }, { "save-pdf", SavePDF }, { "copy-highlight-link", CopyHighlightLink }, { "start-speaking", ReadAloud }, { "task-manager", ShowTasks }, { "page-tweaks", ShowPageTweaks }, { "responsive-design", ResponsiveMode }, { "new-tor-circuit", TorNewConnection }, { "compact-mode", CompactModeOn }, { "focus-mode", FocusModeOn }, { "lock-private-windows", LockPrivate },
    { "extensions", ManageExtensions }, { "copy-address", CopyAddress }, { "copy-clean-link", CopyCleanLink },
    { "copy-markdown", CopyMarkdown }, { "email-page", EmailPage }, { "share", SharePage }, { "vertical-tabs", VerticalTabs }, { "sidebar-side", SidebarSide },
    { "preferences", Preferences }, { "reader", ReaderView }, { "picture-in-picture", PopVideo }, { "media-controls", MediaMenu }, { "rename-tab", RenameTab }, { "tab-icon", TabIcon }, { "tidy-tabs", TidyTabs }, { "mute-site", MuteSite }, { "merge-windows", MergeWindows }, { "jump-to-selection", JumpToSelection }, { "find-selection", FindSelection }, { "translate-page", TranslatePage }, { "split-view", SplitView }, { "pane-left", PaneLeft }, { "pane-right", PaneRight }, { "pane-up", PaneUp }, { "pane-down", PaneDown }, { "mute-all-tabs", MuteAllTabs }, { "pause-all-media", PauseAllMedia },
    { "new-space", NewSpace }, { "space-1", GoToSpace }, { "space-2", GoToSpace + 1 }, { "space-3", GoToSpace + 2 }, { "space-4", GoToSpace + 3 }, { "space-5", GoToSpace + 4 }, { "space-6", GoToSpace + 5 }, { "space-7", GoToSpace + 6 }, { "space-8", GoToSpace + 7 }, { "space-9", GoToSpace + 8 },
    { "move-to-space", MoveToSpace }, { "clear-space", ClearSpace }, { "lock-space", LockSpace }, { "lock-spaces", LockSpaces }, { "copy-space-links", CopySpaceLinks }, { "export-spaces", ExportSpaces }, { "watch-page", WatchPage }, { "show-archive", ShowCleaned }, { "pin-tab", PinTab }, { "favorite-tab", FavoriteTab }, { "back-to-pin", BackToPin }, { "return-pins", ReturnPins }, { "new-pin-folder", NewPinFolderHere },
    { "close-other-tabs", CloseOtherTabs }, { "close-duplicate-tabs", CloseDuplicateTabs }, { "sort-tabs-site", SortBySite }, { "sort-tabs-title", SortByTitle }, { "unload-tab", UnloadTab },
    { "next-pane", NextPane }, { "previous-pane", PreviousPane }, { "add-search-engine", AddEngine },
};

}

// The lists for links with tracking and redirectors, read when first used.
const linkprivacy::Rules& linkRules()
{
    static const auto rules = [] {
        linkprivacy::Rules lists;
        lists.AddQueryFilter(builtIn(L"QUERYFILTER"));
        lists.AddQueryFilter(builtIn(L"SUMMITQUERYFILTER"));
        lists.AddCleanURLs(builtIn(L"CLEANURLS"));
        lists.AddDebounce(builtIn(L"DEBOUNCE"));
        return lists;
    }();
    return rules;
}

std::string builtIn(const wchar_t* name)
{
    auto found = FindResourceW(nullptr, name, RT_RCDATA);
    auto loaded = found ? LoadResource(nullptr, found) : nullptr;
    auto* data = loaded ? static_cast<const char*>(LockResource(loaded)) : nullptr;
    return data ? std::string(data, SizeofResource(nullptr, found)) : std::string();
}

void startCommands()
{
    // Where Windows browsers have other keys than the registry.
    shortcuts::SetFrontEndDefaults({ { "show-history", "Mod+H" }, { "extensions", "Mod+Shift+A" }, { "responsive-design", "Mod+Shift+M" }, { "clear-history", "Mod+Shift+Delete" },
        { "next-tab", "Mod+Tab" }, { "previous-tab", "Mod+Shift+Tab" },
        // Ctrl+B is bold in every editor on the web.
        { "show-bookmarks", "Mod+Shift+O" },
        { "reader", "Mod+Option+R" }, { "next-pane", "Mod+Option+]" }, { "previous-pane", "Mod+Option+[" },
        // None: Ctrl+Alt is AltGr here, and with Shift and L it types a letter
        // on many keyboards (Polish, Portuguese, #1045).
        { "copy-clean-link", "" } });
}

unsigned commandNumber(std::string_view id)
{
    for (const auto& entry : entries) if (entry.id == id) return entry.command;
    return 0;
}

std::string_view commandName(unsigned command)
{
    for (const auto& entry : entries) if (entry.command == command) return entry.id;
    return {};
}

std::wstring shortcutLabel(std::string_view keys)
{
    if (keys.empty()) return {};
    // "Mod++" ends with the plus key.
    auto text = wide(std::string(keys));
    auto replace = [&](std::wstring_view from, std::wstring_view to) {
        if (auto at = text.find(from); at != text.npos) text.replace(at, from.size(), to);
    };
    replace(L"Mod+", L"Ctrl+");
    replace(L"Option+", L"Alt+");
    replace(L"PageUp", L"PgUp");
    replace(L"PageDown", L"PgDn");
    replace(L"Delete", L"Del");
    // Ctrl, Alt, Shift: Windows' order.
    if (text.starts_with(L"Ctrl+Shift+Alt+")) text.replace(5, 10, L"Alt+Shift+");
    return text;
}

std::wstring shortcutFor(std::string_view id) { return shortcutLabel(shortcuts::ShortcutFor(Application::shared->profile.shortcuts, id)); }

bool typesCharacter(const MSG& msg)
{
    if (GetKeyState(VK_CONTROL) >= 0 || GetKeyState(VK_MENU) >= 0) return false;
    if (GetKeyState(VK_RMENU) < 0) return true;
    BYTE state[256];
    if (!GetKeyboardState(state)) return false;
    // 4: an accent waiting for its letter stays as it is (Windows 10 1607).
    wchar_t text[8];
    const int length = ToUnicodeEx(UINT(msg.wParam), UINT(msg.lParam >> 16 & 0xff), state, text, int(std::size(text)), 4, GetKeyboardLayout(0));
    return length < 0 || (length > 0 && text[0] >= L' ' && text[0] != 0x7f);
}

std::string pressedKeys(const MSG& msg)
{
    const bool ctrl = GetKeyState(VK_CONTROL) < 0, alt = GetKeyState(VK_MENU) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    if (!ctrl) return {};
    const auto key = unsigned(msg.wParam);
    std::string name;
    // Ctrl+- makes the page smaller also where the key is a digit's (the 6 on
    // a French keyboard); every other digit key is its digit, with Shift or without.
    if (key >= '0' && key <= '9' && !shift && (MapVirtualKeyW(key, MAPVK_VK_TO_CHAR) & 0x7fffffff) == '-') name = "-";
    else if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9')) name = char(key);
    else if (key >= VK_F1 && key <= VK_F12) name = "F" + std::to_string(key - VK_F1 + 1);
    else if (key >= VK_NUMPAD0 && key <= VK_NUMPAD9) name = char('0' + key - VK_NUMPAD0);
    else switch (key) {
    case VK_TAB: name = "Tab"; break;
    case VK_SPACE: name = "Space"; break;
    case VK_UP: name = "Up"; break;
    case VK_DOWN: name = "Down"; break;
    case VK_LEFT: name = "Left"; break;
    case VK_RIGHT: name = "Right"; break;
    case VK_HOME: name = "Home"; break;
    case VK_END: name = "End"; break;
    case VK_PRIOR: name = "PageUp"; break;
    case VK_NEXT: name = "PageDown"; break;
    case VK_DELETE: name = "Delete"; break;
    case VK_ADD: name = "+"; break;
    case VK_SUBTRACT: name = "-"; break;
    default:
        // The character the key has on this layout, without Shift.
        if (const auto c = MapVirtualKeyW(key, MAPVK_VK_TO_CHAR) & 0x7fffffff; c > 32 && c < 127) name = char(c >= 'a' && c <= 'z' ? c - 32 : c);
    }
    if (name.empty()) return {};
    // "+" is Shift and "=" on many layouts: Ctrl+= zooms in as well.
    if (name == "=") return std::string("Mod+") + (alt ? "Option+" : "") + "+";
    return std::string("Mod+") + (shift && name != "+" ? "Shift+" : "") + (alt ? "Option+" : "") + name;
}

void copyText(HWND owner, const std::wstring& text)
{
    if (text.empty() || !OpenClipboard(owner)) return;
    EmptyClipboard();
    const auto bytes = (text.size() + 1) * sizeof(wchar_t);
    if (auto memory = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        std::memcpy(GlobalLock(memory), text.c_str(), bytes);
        GlobalUnlock(memory);
        if (!SetClipboardData(CF_UNICODETEXT, memory)) GlobalFree(memory);
    }
    CloseClipboard();
}

std::wstring clipboardText(HWND owner)
{
    std::wstring text;
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(owner)) return text;
    if (const auto memory = GetClipboardData(CF_UNICODETEXT))
        if (const auto* data = static_cast<const wchar_t*>(GlobalLock(memory))) {
            text.assign(data, wcsnlen(data, GlobalSize(memory) / sizeof(wchar_t)));
            GlobalUnlock(memory);
        }
    CloseClipboard();
    return text;
}

void Window::runScript(const char* script)
{
    if (tab()) askWorld(*tab(), L"summit-scroll", script, {});
}

bool Window::webPage() const
{
    const auto* current = tab();
    if (!current || !current->page || current->failed) return false;
    const auto& url = current->record.url;
    return url.starts_with("http://") || url.starts_with("https://") || url.starts_with("file:");
}

// Whether the palette and the menus can offer a command now.
bool Window::available(std::string_view id) const
{
    const auto* command = commands::Find(id);
    if (!command || !commands::Available(*command, { webPage(), privateMode, tor })) return false;
    if (const auto offered = offersTabCommand(commandNumber(id))) return *offered;
    if (id == "small-window") return canBeSmall();
    if (id == "install-app") return webApp.empty() && !unrecorded() && !tab()->record.url.starts_with("file:");
    if (compact && (id == "split-view" || id == "pin-tab" || id == "rename-tab" || id == "tab-icon" || id == "group-tab" || id == "next-tab" || id == "previous-tab")) return false;
    if (id == "lock-private-windows") return std::ranges::any_of(app.windows, [](auto& window) { return window->privateMode; });
    if (id == "add-reading-list") return !unrecorded() && !tab()->failed && IsReadingListURL(tab()->record.url);
    if (id == "next-space" || id == "previous-space") return spacesOn() && app.spaces().size() > 1;
    if (id == "compact-mode" || id == "focus-mode") return !compact;
    if (id == "merge-windows") return std::ranges::any_of(app.windows, [this](auto& window) { return takesTabsOf(*window); });
    if (id == "new-tor-circuit") return app.torReady();
    if (id == "responsive-design") return canBeResponsive();
    if (id == "page-tweaks") return !PageTweakHost(tab()->record.url).empty();
    if (id == "mute-site") return canMuteSite(*tab());
    if (id == "find-replace" || id.starts_with("capture-")) return tab()->page && !tab()->popped;
    if (id == "undo-tabs") return changes.CanUndo();
    if (id == "redo-tabs") return changes.CanRedo();
    if (id == "back") return tab()->canGoBack();
    if (id == "forward") return tab()->page && WKPageCanGoForward(tab()->page);
    if (id == "reopen-closed-tab") return !privateMode && !app.closedID().empty();
    if (id == "reader") return tab()->readerAvailable || tab()->readerActive;
    if (id == "translate-page") return !tor && !tab()->readerActive;
    if (id == "next-pane" || id == "previous-pane") return shownTiling();
    if (id == "extensions") return !privateMode && app.extensions;
    if (!app.containers && (id == "settings:containers" || id.find("container-") != id.npos)) return false;
    if (commands::IsSettings(*command)) return !preferencePageFor(commands::Section(*command)).empty();
    if (commands::IsSetting(*command)) {
        const auto* setting = settings::Find(commands::SettingID(*command));
        return setting && (setting->platforms & settings::kWindows);
    }
    return commandNumber(id) != 0;
}

void Window::runCommand(std::string_view id)
{
    if (const auto* found = commands::Find(id); found && commands::IsSetting(*found)) showPreferences({}, commands::SettingID(*found));
    else if (id.starts_with("settings:")) showPreferences(preferencePageFor(id.substr(9)));
    else if (auto number = commandNumber(id)) command(number);
}

// Ctrl+Z, Ctrl+Shift+Z and Ctrl+Y are the page's first (#724): last of the
// window's listeners, so that a page that uses the key itself (a drawing
// program, a spreadsheet) keeps it, and text fields always do.
void Window::installUndoKeys(WKUserContentControllerRef controller)
{
    static constexpr char script[] = R"JS((() => {
const other = ['button', 'checkbox', 'color', 'file', 'image', 'radio', 'range', 'reset', 'submit'];
const handler = window.webkit?.messageHandlers?.summitTabKeys;
if (!handler) return;
const last = event => {
    if (!event.isTrusted || event.defaultPrevented || !event.ctrlKey || event.altKey || event.metaKey) return;
    const key = event.key.toLowerCase();
    if (key !== 'z' && !(key === 'y' && !event.shiftKey)) return;
    const target = event.composedPath()[0];
    if (target instanceof Element && (target.isContentEditable || target.localName === 'textarea' || target.localName === 'iframe'
        || (target.localName === 'input' && !other.includes(target.type)))) return;
    if (document.designMode === 'on') return;
    event.preventDefault();
    handler.postMessage('');
};
addEventListener('keydown', event => {
    if (!event.ctrlKey) return;
    removeEventListener('keydown', last);
    addEventListener('keydown', last);
}, true);
})())JS";
    setWorldScript(controller, "summit-keys", "summitTabKeys", script,
        [](WKScriptMessageRef message, WKCompletionListenerRef listener, const void*) {
            if (listener) WKCompletionListenerComplete(listener, adopt(WKStringCreateWithUTF8CString("")).get());
            auto frame = WKScriptMessageGetFrameInfo(message);
            auto page = frame ? WKFrameInfoGetPage(frame) : nullptr;
            if (!page || !Application::shared) return;
            for (auto& window : Application::shared->windows) {
                if (window->closing || !window->tab() || window->tab()->page != page) continue;
                // Only for a key the person has just pressed.
                const auto key = std::exchange(window->undoKey, {});
                if (key.time && GetTickCount64() - key.time < 2000) window->undoTabs(key.redo);
                return;
            }
        });
}

// Commands that are the same few lines everywhere; false for others.
bool Window::pageCommand(unsigned id)
{
    if (id >= SendToDevice && id < SendToDevice + SendToDeviceLimit) {
        sendChosen(*this, id - SendToDevice);
        return true;
    }
    if (tabCommand(id)) return true;
    auto* current = tab();
    const auto& record = current->record;
    switch (id) {
    case Preferences: showPreferences(); return true;
    case SplitView: toggleSplit(); return true;
    case SiteInfo: showSiteInfo(); return true;
    case ReaderView: current->toggleReader(); return true;
    case PopVideo: app.pip->toggle(*current); return true;
    case AutoPicture: app.tools->allowPicture(*current, !app.tools->pictureAllowed(*current)); return true;
    case DarkPage: app.tools->setDarkens(*current, !app.tools->darkens(*current)); return true;
    case DarkPages:
        app.profile.darkPages.enabled = !app.profile.darkPages.enabled;
        app.applyPageTools();
        app.schedule();
        refreshPreferences();
        return true;
    case TranslatePage: app.translation->translatePage(*current); return true;
    case TranslateText: translateText(); return true;
    case TranslateMenu: {
        // Under its button, or the pointer when that is gone.
        POINT point {};
        GetCursorPos(&point);
        for (const auto& button : buttons)
            if (button.id == TranslateMenu) {
                point = { button.rect.left, button.rect.bottom };
                ClientToScreen(hwnd, &point);
            }
        app.translation->menu(*current, point);
        return true;
    }
    case ReaderAlways: setReaderAlways(!readerAlways()); return true;
    case NextPane: stepTile(1); return true;
    case PreviousPane: stepTile(-1); return true;
    case AddEngine: addPageEngine(*this); return true;
    case UndoTabs:
    case RedoTabs:
        if (id == UndoTabs ? changes.CanUndo() : changes.CanRedo()) undoTabs(id == RedoTabs);
        else showToast(id == UndoTabs ? L"No tab change to undo." : L"No tab change to redo.");
        return true;
    case RenameTab: renameTab(*current); return true;
    case TabIcon: chooseTabIcon(*current); return true;
    case TidyTabs: tidyTabs(); return true;
    case JumpToSelection: jumpToSelection(); return true;
    case FindSelection: findSelection(); return true;
    case FindReplace: showReplace(true); return true;
    case CaptureVisible: case CapturePage: case CaptureArea: capturePage(id); return true;
    case MergeWindows: {
        const auto count = app.mergeWindows(*this);
        showToast(!count ? std::wstring(L"There is no other window to merge.") : L"Moved " + std::to_wstring(count) + (count == 1 ? L" tab here." : L" tabs here."));
        return true;
    }
    case TabToNewWindow:
        app.moveToNewWindow(*current);
        return true;
    case MuteSite:
        if (canMuteSite(*current)) muteSite(*current);
        else showToast(L"Only a site of an ordinary window can be muted.");
        return true;
    case ScrollTop: runScript("window.scrollTo({top: 0})"); return true;
    case ScrollBottom: runScript("window.scrollTo({top: (document.scrollingElement || document.documentElement).scrollHeight})"); return true;
    case CopyAddress:
        if (!webPage()) return true;
        copyAddress(*current);
        return true;
    case CopyCleanLink:
        if (!webPage()) return true;
        copyText(hwnd, wide(linkRules().CleanForSharing(record.url)));
        showToast(L"Copied the link without tracking.");
        return true;
    case CopyMarkdown:
        if (!webPage()) return true;
        copyText(hwnd, wide(MarkdownLink(record.title, copied(record.url), record.url)));
        showToast(L"Copied the page as a Markdown link.");
        return true;
    case OtherDevicesTabs: showDeviceTabs(*this); return true;
    case ImportBrowser: showImport(*this); return true;
    case ExportBookmarksFile: exportBookmarks(); return true;
    case NewLiveFolder: editLiveFolder(*this); return true;
    case NewSmallWindow: app.openSmall(privateMode && !tor); return true;
    case OpenInSmallWindow: app.moveToSmall(*current); return true;
    case KeepAbove:
        setAbove(!above);
        layout();
        invalidate();
        announce(above ? L"This window stays above other windows." : L"This window no longer stays above other windows.");
        return true;
    case InstallApp: app.webApps->install(*current); return true;
    case RemoveApp:
        if (askQuestion(hwnd, L"Remove “" + wide(webAppName) + L"”?", L"It leaves the Start menu and Windows’ list of installed apps. What the site keeps on this computer stays.", L"Remove"))
            app.webApps->remove(std::string(webApp));
        return true;
    case OpenInMainWindow:
        if (!webApp.empty()) {
            if (auto* home = app.outsideWindow()) {
                home->open({ current->record.url });
                if (IsIconic(home->hwnd)) ShowWindow(home->hwnd, SW_RESTORE);
                SetForegroundWindow(home->hwnd);
            }
            return true;
        }
        if (auto& home = tabHome(); &home != this) app.moveToWindow(*current, home);
        return true;
    case SharePage: sharePage(); return true;
    case CopyHighlightLink: copyHighlightLink(); return true;
    case ReadAloud: readAloud(); return true;
    case CompactModeOn: setModes(!compactMode, focusMode); return true;
    case LockPrivate: app.lockPrivateWindows(); return true;
    case FocusModeOn: setModes(compactMode, !focusMode); return true;
    case ShowTasks: showTaskManager(app); return true;
    case TorNewConnection: app.newTorConnection(*tab()); return true;
    case ResponsiveMode: toggleResponsive(); return true;
    case ShowPageTweaks: showPageTweaks(*tab()); return true;
    case EmailPage:
        if (webPage()) ShellExecuteW(hwnd, L"open", wide("mailto:?subject=" + PercentEncode(record.title) + "&body=" + PercentEncode(copied(record.url))).c_str(),
            nullptr, nullptr, SW_SHOWNORMAL);
        return true;
    }
    return false;
}
}
