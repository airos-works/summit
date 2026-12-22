// The browser's own parts that extensions reach (#359, #373, #374, #391):
// the extensions' items in the toolbar button's and the tab strip's menus,
// Options pages, page action buttons at the end of the address field, and
// the address field in an extension's keyword mode (omnibox).
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "AddressSuggestions.h"
#include "Chrome.h"
#include "ExtensionInstaller.h"
#include "Messages.h"
#include "SharedProfile.h"
#include "core/Address.h"
#include <WebKit/WebKitContext.h>
#include <WebKit/WebKitView.h>
#include <Bitmap.h>
#include <GroupView.h>
#include <LayoutBuilder.h>
#include <Menu.h>
#include <MenuItem.h>
#include <StringView.h>
#include <TextControl.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <functional>

namespace summit {
namespace {
// Each window's keyword requests are numbered apart, as the engine answers
// whichever window is in front.
std::atomic<uint64> sOmniboxRequests { 0 };

std::string Shortened(const std::string& text, size_t limit)
{
    if (text.size() <= limit) return text;
    size_t end = limit;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80) --end;
    return text.substr(0, end) + "…";
}

std::shared_ptr<const BBitmap> MenuIcon(const BMessage& entry)
{
    const void* pixels = nullptr;
    ssize_t length = 0;
    if (entry.FindData("icon_bgra", B_RAW_TYPE, &pixels, &length) != B_OK || length != 16 * 16 * 4) return nullptr;
    auto bitmap = std::make_shared<BBitmap>(BRect(0, 0, 15, 15), B_RGBA32);
    if (bitmap->InitCheck() != B_OK) return nullptr;
    for (int row = 0; row < 16; ++row)
        std::memcpy(static_cast<uint8*>(bitmap->Bits()) + row * bitmap->BytesPerRow(),
            static_cast<const uint8*>(pixels) + row * 16 * 4, 16 * 4);
    return bitmap;
}
}

void BrowserWindow::RequestExtensionMenu(const BMessage& pending, const char* extension, const char* context, BWebKitView* tab,
    bool pageAction, const char* bookmark)
{
    fPendingExtensionMenu = pending;
    // One of these menus at a time: an open toolbar button menu goes.
    if (fExtensionMenuCancelled) *fExtensionMenuCancelled = true;
    const auto status = fExtensionsEnabled && fWebKitContext
        ? fWebKitContext->GetExtensionMenu(extension && *extension ? extension : nullptr, context, tab, BMessenger(this),
            ++fExtensionMenuRequest, pageAction, bookmark)
        : B_NOT_SUPPORTED;
    if (status == B_OK) return;
    // No extension items: the menu as it was.
    BMessage none(B_WEBKIT_EXTENSION_MENU);
    none.AddUInt64("identifier", fExtensionMenuRequest);
    none.AddInt32("error", status);
    ExtensionMenuReceived(none);
}

void BrowserWindow::ExtensionMenuReceived(const BMessage& reply)
{
    if (reply.GetUInt64("identifier", 0) != fExtensionMenuRequest || !fPendingExtensionMenu.what) return;
    const BMessage pending = std::exchange(fPendingExtensionMenu, BMessage());
    const BMessage* items = reply.GetInt32("error", B_OK) == B_OK && reply.HasMessage("menu") ? &reply : nullptr;
    if (IsClosing()) {
        if (items) fWebKitContext->ExtensionMenuClosed();
        return;
    }
    if (pending.what == kTabMenu) ShowTabMenu(pending, items);
    else if (pending.what == kExtensionActionMenu) ShowExtensionActionMenu(pending, items);
    else if (pending.what == BookmarksBar::kBookmarkBarMenu) {
        BMessage closed(kExtensionBrowserMenuClosed);
        closed.AddUInt64("request", fExtensionMenuRequest);
        if (!items) fBookmarksBar->ShowContextMenu(pending.GetInt32("index", -1), pending.GetPoint("where", BPoint()));
        else fBookmarksBar->ShowContextMenu(pending.GetInt32("index", -1), pending.GetPoint("where", BPoint()),
            [this, items](BMenu* menu) { AddBrowserExtensionMenuItems(menu, *items, this, false); }, &closed);
    }
    else if (items) fWebKitContext->ExtensionMenuClosed();
}

void BrowserWindow::AddBrowserExtensionMenuItems(BMenu* menu, const BMessage& reply, BHandler* target, bool flat)
{
    std::function<void(BMenu*, const BMessage&)> add = [&](BMenu* into, const BMessage& from) {
        BMessage entry;
        for (int32 i = 0; from.FindMessage("item", i, &entry) == B_OK; ++i) {
            if (entry.GetBool("separator", false)) { into->AddSeparatorItem(); continue; }
            const std::string title = Shortened(entry.GetString("title", ""), 60);
            BMenuItem* item;
            if (entry.HasMessage("item")) {
                auto* submenu = new BMenu(title.c_str());
                add(submenu, entry);
                item = new BMenuItem(submenu);
            } else {
                auto* invocation = new BMessage(kExtensionBrowserMenuItem);
                invocation->AddUInt64("token", entry.GetUInt64("token", 0));
                // Item icons (menus icons, #374).
                auto icon = MenuIcon(entry);
                item = icon ? NewPageMenuItem(title.c_str(), invocation, icon) : new BMenuItem(title.c_str(), invocation);
                item->SetTarget(target);
                item->SetMarked((entry.GetBool("checkable", false) || entry.GetBool("radio", false)) && entry.GetBool("checked", false));
            }
            item->SetEnabled(entry.GetBool("enabled", true));
            into->AddItem(item);
        }
    };
    BMessage extension;
    for (int32 i = 0; reply.FindMessage("menu", i, &extension) == B_OK; ++i) {
        BMessage only;
        const bool single = extension.FindMessage("item", 1, &only) != B_OK && extension.FindMessage("item", 0, &only) == B_OK
            && !only.HasMessage("item");
        if (flat || single) add(menu, extension);
        else {
            auto* submenu = new BMenu(Shortened(extension.GetString("name", "Extension"), 40).c_str());
            add(submenu, extension);
            submenu->SetTargetForItems(target);
            menu->AddItem(new BMenuItem(submenu));
        }
    }
}

void BrowserWindow::OpenExtensionOptions(const std::string& extension)
{
    std::string url;
    for (const auto& info : fShared->ExtensionUI())
        if (info.identifier == extension) url = info.optionsURL;
    if (url.empty()) { fStatus->SetText("This extension has no options page."); return; }
    // Its tab when one shows it, as runtime.openOptionsPage does.
    const std::string page = url.substr(0, url.find('#'));
    // From the Extensions window too: this window comes to the front.
    Activate();
    for (const auto& tab : fTabs) {
        if (tab.url.substr(0, tab.url.find('#')) == page) {
            SelectTab(tab.id);
            return;
        }
    }
    CreateTab(url, true);
}

void BrowserWindow::PageActionsReceived(std::vector<BMessage> actions)
{
    // Only the page actions shown for the shown tab, and pinned to the field.
    std::vector<BMessage> shown;
    for (auto& action : actions)
        if (action.GetBool("shown", false) && action.GetBool("pinned", true)) shown.push_back(action);
    bool same = shown.size() == fPageActionButtons.size();
    for (size_t i = 0; same && i < shown.size(); ++i)
        same = fPageActionButtons[i]->Identifier() == shown[i].GetString("extension_identifier", "");
    if (!same) {
        while (auto* child = fPageActions->ChildAt(0)) { child->RemoveSelf(); delete child; }
        fPageActionButtons.clear();
        for (const auto& action : shown) {
            auto* button = new ExtensionActionButton(action.GetString("extension_identifier", ""), true);
            BLayoutBuilder::Group<>(fPageActions).Add(button);
            button->SetTarget(this);
            fPageActionButtons.push_back(button);
        }
    }
    for (size_t i = 0; i < shown.size(); ++i) fPageActionButtons[i]->SetAction(shown[i], fExtensionActionSnapshot);
    fPageActionState = std::move(actions);
    if (fPageActionButtons.empty()) {
        if (!fPageActions->IsHidden(fPageActions)) fPageActions->Hide();
    } else if (fPageActions->IsHidden(fPageActions)) fPageActions->Show();
}

bool BrowserWindow::ShowOmniboxSuggestions(const std::string& typed)
{
    // "keyword text": the extension whose keyword starts the field.
    std::string extension, keyword, name;
    for (const auto& info : fShared->ExtensionUI()) {
        if (info.omniboxKeyword.empty() || typed.size() <= info.omniboxKeyword.size()) continue;
        if (typed.compare(0, info.omniboxKeyword.size(), info.omniboxKeyword) == 0 && typed[info.omniboxKeyword.size()] == ' ') {
            extension = info.identifier;
            keyword = info.omniboxKeyword;
            name = info.name;
            break;
        }
    }
    if (extension.empty()) {
        EndOmnibox(true);
        return false;
    }
    const std::string text = typed.substr(keyword.size() + 1);
    if (extension != fOmniboxExtension) {
        EndOmnibox(true);
        fOmniboxExtension = extension;
        fOmniboxKeyword = keyword;
        fOmniboxText.clear();
        fOmniboxSuggestions.clear();
        fWebKitContext->NotifyExtensionUIEvent(extension.c_str(), "omnibox.inputStarted", "{}");
    }
    const bool sameText = text == fOmniboxText;
    if (!sameText) {
        fOmniboxText = text;
        fOmniboxRequest = ++sOmniboxRequests;
        const std::string changed = nlohmann::json{{"text", text}, {"request", fOmniboxRequest}}.dump();
        fWebKitContext->NotifyExtensionUIEvent(extension.c_str(), "omnibox.inputChanged", changed.c_str());
    }
    fAutofill = { };
    std::vector<SuggestionRow> rows;
    // First what Enter does: the default suggestion (setDefaultSuggestion,
    // "%s" the text), else the text for the extension.
    SuggestionRow first;
    first.kind = SuggestionRow::Kind::Extension;
    std::string description = fShared->OmniboxDefault(extension);
    if (description.empty()) {
        first.title = text.empty() ? "…" : text;
        first.detail = name;
    } else {
        std::string escaped;
        for (char c : text) escaped += c == '<' ? "&lt;" : c == '>' ? "&gt;" : c == '&' ? "&amp;" : std::string(1, c);
        for (size_t at = description.find("%s"); at != std::string::npos; at = description.find("%s", at + escaped.size()))
            description.replace(at, 2, escaped);
        first.runs = OmniboxMarkup(description);
        for (const auto& run : first.runs) first.title += run.text;
    }
    first.content = text;
    first.fill = typed;
    first.url = typed;
    rows.push_back(std::move(first));
    for (const auto& suggestion : fOmniboxSuggestions) {
        if (rows.size() >= 9) break;
        SuggestionRow row;
        row.kind = SuggestionRow::Kind::Extension;
        row.runs = OmniboxMarkup(suggestion.description);
        for (const auto& run : row.runs) row.title += run.text;
        if (row.title.empty()) row.title = suggestion.content;
        row.content = suggestion.content;
        row.deletable = suggestion.deletable;
        row.fill = keyword + " " + suggestion.content;
        row.url = row.fill;
        rows.push_back(std::move(row));
    }
    // The extension's own rows come after the text was shown.
    const auto frame = fAddress->ConvertToScreen(fAddress->Bounds());
    if (sameText) fSuggestions->Update(frame, std::move(rows));
    else fSuggestions->Show(frame, std::move(rows));
    return true;
}

void BrowserWindow::EndOmnibox(bool cancelled)
{
    if (fOmniboxExtension.empty()) return;
    const std::string extension = std::exchange(fOmniboxExtension, std::string());
    fOmniboxKeyword.clear();
    fOmniboxText.clear();
    fOmniboxSuggestions.clear();
    fOmniboxRequest = 0;
    if (cancelled) fWebKitContext->NotifyExtensionUIEvent(extension.c_str(), "omnibox.inputCancelled", "{}");
}

bool BrowserWindow::EnterOmnibox(int32 row, uint32 modifiers)
{
    if (fOmniboxExtension.empty()) return false;
    // The chosen (or selected) row's text; else what follows the keyword.
    if (row < 0 && fSuggestions->IsShowing()) row = fSuggestions->Selected();
    std::string text = fOmniboxText;
    if (row >= 0 && fSuggestions->IsShowing() && row < static_cast<int32>(fSuggestions->Rows().size())
        && fSuggestions->Rows()[row].kind == SuggestionRow::Kind::Extension)
        text = fSuggestions->Rows()[row].content;
    else {
        const std::string field = fAddress->Text();
        if (field.size() > fOmniboxKeyword.size() && field.compare(0, fOmniboxKeyword.size() + 1, fOmniboxKeyword + " ") == 0)
            text = field.substr(fOmniboxKeyword.size() + 1);
    }
    // Command+Enter opens a new tab; with Shift, in the background.
    const char* disposition = (modifiers & (B_COMMAND_KEY | B_OPTION_KEY))
        ? ((modifiers & B_SHIFT_KEY) ? "newBackgroundTab" : "newForegroundTab") : "currentTab";
    const std::string extension = fOmniboxExtension;
    EndOmnibox(false);
    HideSuggestions();
    const std::string entered = nlohmann::json{{"text", text}, {"disposition", disposition}}.dump();
    fWebKitContext->NotifyExtensionUIEvent(extension.c_str(), "omnibox.inputEntered", entered.c_str());
    // The field shows the page's address again; the extension navigates.
    fAddressTyped.clear();
    if (auto* tab = ActiveTab()) {
        fAddressShown = DisplayURL(tab->ShownURL());
        fAddress->SetText(fAddressShown.c_str());
        if (tab->view) tab->view->MakeFocus();
    }
    return true;
}

void BrowserWindow::OmniboxUpdate(const BMessage& message)
{
    const std::string extension = message.GetString("extension_identifier", "");
    if (extension.empty() || extension != fOmniboxExtension) return;
    const auto arguments = nlohmann::json::parse(message.GetString("arguments", "{}"), nullptr, false);
    if (!arguments.is_object()) return;
    if (std::string(message.GetString("method", "")) == "omnibox.suggest") {
        // Only the answer for the text as it stands.
        if (!arguments.contains("request") || !arguments["request"].is_number()
            || arguments["request"].get<uint64>() != fOmniboxRequest)
            return;
        fOmniboxSuggestions.clear();
        if (arguments.contains("suggestions") && arguments["suggestions"].is_array()) {
            for (const auto& item : arguments["suggestions"]) {
                if (!item.is_object() || !item.contains("content") || !item["content"].is_string()) continue;
                OmniboxSuggestion suggestion;
                suggestion.content = item["content"].get<std::string>();
                suggestion.description = item.value("description", suggestion.content);
                suggestion.deletable = item.value("deletable", false);
                fOmniboxSuggestions.push_back(std::move(suggestion));
            }
        }
    }
    if (fAddress->TextView()->IsFocus() && !fAddressTyped.empty()) ShowSuggestions(fAddressTyped);
}

// chrome.debugger attached to a tab or left it: the notice bar says so while
// any extension debugs the page, as Chrome's bar does, with Stop (#444).
void BrowserWindow::ExtensionDebuggerNotice(const BMessage& message)
{
    BMessenger view;
    Tab* tab = message.FindMessenger("view", &view) == B_OK ? FindTab(view) : nullptr;
    const std::string extension = message.GetString("extension_identifier", "");
    if (!tab || extension.empty()) return;
    if (message.GetBool("attached", false)) {
        std::string name = message.GetString("extension_name", "");
        tab->debuggers[extension] = name.empty() ? std::string("An extension") : name;
    } else
        tab->debuggers.erase(extension);
    if (tab == ActiveTab()) RefreshNoticeBar();
}

void BrowserWindow::StopExtensionDebugger(int64 id)
{
    Tab* tab = FindTabByID(id);
    if (!tab) return;
    for (const auto& [extension, name] : std::exchange(tab->debuggers, {}))
        if (fWebKitContext) fWebKitContext->NotifyExtensionUIEvent(extension.c_str(), "debugger.stop", "{}", tab->view);
    if (tab == ActiveTab()) RefreshNoticeBar();
}
}
#endif
