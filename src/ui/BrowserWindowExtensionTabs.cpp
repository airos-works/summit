// What extensions ask of a window's tabs and of the window beyond the other
// browser commands (B_WEBKIT_BROWSER_TABS): Firefox's tabs.hide() and
// show(), successorTabId, autoDiscardable, zoom settings, print and
// saveAsPDF, titlePreface, sessions' tab and window values; Chrome's split
// views (tab tiles, #336) and windows.update({focused: false}); and what
// extensions are told back (SetBrowserTabProperties, SetBrowserWindowProperties).
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "Chrome.h"
#include "FeatureMessages.h"
#include "PrintJob.h"
#include <WebKit/WebKitView.h>
#include <FilePanel.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace summit {
using json = nlohmann::json;

void BrowserWindow::ExtensionTabsCommand(const BMessage& message, uint64 identifier)
{
    auto fail = [&](status_t status, const char* error) { RespondToCommand(identifier, status, { }, error); };
    auto answer = [&](const json& value) { fWebKitContext->RespondToBrowserCommandWithData(identifier, B_OK, value.dump().c_str()); };
    if (fClosingWindow) { fail(B_BUSY, "The window is closing."); return; }
    const std::string method = message.GetString("method", "");
    const auto arguments = json::parse(message.GetString("arguments", "{}"), nullptr, false);
    if (!arguments.is_object()) { fail(B_BAD_VALUE, "The arguments are not an object."); return; }
    // The tabs, by id: what the command does may change fTabs.
    std::vector<int64> ids;
    BMessenger view;
    for (int32 i = 0; message.FindMessenger("view", i, &view) == B_OK; ++i) {
        auto* tab = FindTab(view);
        if (!tab) { fail(B_ENTRY_NOT_FOUND, "The tab is not open in this window."); return; }
        ids.push_back(tab->id);
    }
    auto first = [&]() -> Tab* { return ids.empty() ? nullptr : FindTabByID(ids.front()); };

    if (method == "hide" || method == "show") {
        // Never the shown tab (or tile), a pinned one, nor one that captures.
        const bool hide = method == "hide";
        json changed = json::array();
        for (size_t i = 0; i < ids.size(); ++i) {
            auto* tab = FindTabByID(ids[i]);
            if (!tab) continue;
            if (hide && (tab->id == fSelected || TabOnScreen(tab->id) || tab->pinned
                || tab->capturingCamera || tab->capturingMicrophone || tab->capturingScreen))
                continue;
            tab->hidden = hide;
            changed.push_back(i);
        }
        RefreshChrome();
        SaveSession();
        answer(hide ? json{{"hidden", changed}} : json(nullptr));
        return;
    }
    if (method == "autoDiscardable") {
        for (const int64 id : ids)
            if (auto* tab = FindTabByID(id)) tab->autoDiscardable = arguments.value("value", true);
        answer(nullptr);
        return;
    }
    if (method == "successors") {
        // Parallel to the views; an invalid messenger: none.
        for (size_t i = 0; i < ids.size(); ++i) {
            auto* tab = FindTabByID(ids[i]);
            if (!tab) continue;
            BMessenger successor;
            const auto* next = message.FindMessenger("successor", int32(i), &successor) == B_OK && successor.IsValid() ? FindTab(successor) : nullptr;
            tab->successor = next && next->id != tab->id ? next->id : 0;
        }
        answer(nullptr);
        return;
    }
    if (method == "zoomSettings") {
        auto* tab = first();
        if (!tab) { fail(B_BAD_VALUE, "A tab is needed."); return; }
        const std::string mode = arguments.value("mode", "automatic"), scope = arguments.value("scope", "per-origin");
        tab->zoomDisabled = mode == "disabled";
        tab->zoomPerTab = mode != "automatic" || scope == "per-tab";
        if (tab->zoomDisabled) SetTabZoom(*tab, 1.0);
        else if (!tab->zoomPerTab) {
            // Back to the site's zoom.
            tab->zoomKey.clear();
            ApplySiteZoom(*tab);
        }
        answer(nullptr);
        return;
    }
    if (method == "print" || method == "printPreview") {
        // Firefox prints the shown tab; the print dialog previews it.
        auto* tab = first();
        if (tab && tab->id != fSelected) SelectTab(tab->id);
        PrintPage();
        answer(nullptr);
        return;
    }
    if (method == "saveAsPDF") {
        auto* tab = first();
        if (!tab) tab = ActiveTab();
        if (!tab || tab->processExited) { fail(B_NOT_ALLOWED, "The tab has no page to save."); return; }
        if (fPDFCommand) { fail(B_BUSY, "Another page is being saved as PDF."); return; }
        // Firefox's pageSettings: inches (paperSizeUnit 0) or millimetres (1).
        const json settings = arguments.contains("pageSettings") && arguments["pageSettings"].is_object() ? arguments["pageSettings"] : json::object();
        const double unit = settings.value("paperSizeUnit", 0) == 1 ? 72.0 / 25.4 : 72.0;
        auto number = [&](const char* name, double fallback) {
            auto found = settings.find(name);
            return found != settings.end() && found->is_number() && std::isfinite(found->get<double>()) ? found->get<double>() : fallback;
        };
        fPDFPaperWidth = float(std::clamp(number("paperWidth", 0) * unit, 0.0, 14400.0));
        fPDFPaperHeight = float(std::clamp(number("paperHeight", 0) * unit, 0.0, 14400.0));
        if (settings.value("orientation", 0) == 1) {
            const auto paper = PrintJob::DefaultPaper();
            const float width = fPDFPaperWidth > 0 ? fPDFPaperWidth : paper.Width(), height = fPDFPaperHeight > 0 ? fPDFPaperHeight : paper.Height();
            fPDFPaperWidth = std::max(width, height);
            fPDFPaperHeight = std::min(width, height);
        }
        auto margin = [&](const char* name) { return float(std::clamp(number(name, 0.5) * 72.0, 0.0, 720.0)); };
        fPDFMargins = BRect(margin("marginLeft"), margin("marginTop"), margin("marginRight"), margin("marginBottom"));
        fPDFScale = float(std::clamp(number("scaling", 1), 0.1, 10.0));
        fPDFCommand = identifier;
        fPDFCommandChosen = fPDFCommandReplaces = false;
        fPDFCommandRequest = 0;
        BMessenger target(this);
        BMessage chosen(kSaveAsPDFChosen);
        chosen.AddInt64("tab", tab->id);
        chosen.AddBool("command", true);
        fPDFPanel = std::make_unique<BFilePanel>(B_SAVE_PANEL, &target, nullptr, 0, false, &chosen);
        std::string name = settings.value("toFileName", std::string());
        if (name.empty()) name = (tab->title.empty() ? "page" : tab->title) + ".pdf";
        for (auto& character : name) if (character == '/' || character == ':') character = '-';
        if (name.size() > 120) name.resize(120);
        fPDFPanel->SetSaveText(name.c_str());
        fPDFPanel->Window()->SetTitle("Save as PDF — Summit");
        fPDFPanel->Show();
        // Answered when the file is written, or the panel closes (B_CANCEL).
        return;
    }
    if (method == "split") {
        // Chrome's tabs.createSplit(): two tiles side by side.
        if (ids.size() != 2 || !FindTabByID(ids[0]) || !FindTabByID(ids[1])) { fail(B_BAD_VALUE, "Two tabs are needed."); return; }
        if (TilingOf(ids[0]) || TilingOf(ids[1])) { fail(B_NOT_ALLOWED, "A tab is already in a split view."); return; }
        if (const auto error = TileTab(ids[1], ids[0], TileSide::Right, false); !error.empty()) { fail(B_NOT_ALLOWED, error.c_str()); return; }
        const auto* tiling = TilingOf(ids[0]);
        if (!tiling) { fail(B_ERROR, "The tabs could not be split."); return; }
        const int64 split = tiling->id;
        RefreshChrome();
        SaveSession();
        answer({{"splitViewId", split}});
        return;
    }
    if (method == "unsplit") {
        const int64 split = arguments.value("splitViewId", int64(-1));
        std::vector<int64_t> tiles;
        for (const auto& tiling : fTilings)
            if (tiling.id == split) tiles = tiling.Tabs();
        if (tiles.empty()) { fail(B_ENTRY_NOT_FOUND, "No split view with that id."); return; }
        for (const auto id : tiles) UntileTab(id, false);
        ApplyTiling();
        RefreshChrome();
        SaveSession();
        answer(nullptr);
        return;
    }
    if (method == "titlePreface" || method == "windowAttention" || method == "unfocus") {
        const bool movingFocus = method == "unfocus" && IsActive() && FocusAnotherWindow();
        if (arguments.contains("value"))
            fTitlePreface = arguments.value("value", std::string());
        if (arguments.contains("drawAttention"))
            fWindowAttention = arguments.value("drawAttention", false) && (movingFocus || !IsActive());
        RefreshChrome();
        answer(nullptr);
        return;
    }
    if (method == "sessionValue") {
        // {extension: {key: value JSON}} with the tab (a view) or the window.
        const std::string extension = message.GetString("extension_identifier", "");
        const std::string key = arguments.value("key", std::string());
        if (extension.empty() || key.empty()) { fail(B_BAD_VALUE, "A key is needed."); return; }
        auto* tab = first();
        if (!ids.empty() && !tab) { fail(B_ENTRY_NOT_FOUND, "The tab is not open in this window."); return; }
        std::string& stored = tab ? tab->sessionValues : fWindowSessionValues;
        json values = json::parse(stored.empty() ? "{}" : stored, nullptr, false);
        if (!values.is_object()) values = json::object();
        auto value = arguments.find("value");
        if (value != arguments.end() && value->is_string()) values[extension][key] = value->get<std::string>();
        else if (values.contains(extension) && values[extension].is_object()) {
            values[extension].erase(key);
            if (values[extension].empty()) values.erase(extension);
        }
        stored = values.empty() ? std::string() : values.dump();
        SaveSession();
        answer(nullptr);
        return;
    }
    fail(B_NOT_SUPPORTED, ("Unknown tabs method: " + method + ".").c_str());
}

std::string BrowserWindow::SetWindowState(const std::string& state)
{
    if (state != "normal" && state != "minimized" && state != "maximized" && state != "fullscreen")
        return "Unknown window state: " + state + ".";
    if (state == "minimized") {
        if (!IsMinimized()) Minimize(true);
    } else {
        if (IsMinimized()) Minimize(false);
        if (state != "fullscreen" && fFullScreenTab) ExitPageFullScreen();
        // Zoom() toggles between the screen and the frame before.
        if (state == "normal" && IsMaximized()) BWindow::Zoom();
        else if (state == "maximized" && !IsMaximized()) BWindow::Zoom();
        else if (state == "fullscreen" && !fFullScreenTab && !SetPageFullScreen(fSelected, true, true))
            return "The window could not go full screen.";
    }
    ReportExtensionTabProperties();
    return { };
}

void BrowserWindow::Zoom(BPoint origin, float width, float height)
{
    // The zoom button toggles between the screen (less the Deskbar) and the
    // frame before: a larger frame is the maximized one.
    const BRect before = Frame();
    BrowserWindowBase::Zoom(origin, width, height);
    const BRect after = Frame();
    const bool larger = after.Width() * after.Height() > before.Width() * before.Height();
    fMaximizedFrame = larger ? after : BRect();
    fNormalFrame = larger ? before : BRect();
    ReportExtensionTabProperties();
}

bool BrowserWindow::IsMaximized() const
{
    return !IsMinimized() && !fFullScreenTab && FillsScreen(Frame());
}

bool BrowserWindow::FillsScreen(const BRect& frame) const
{
    if (!fMaximizedFrame.IsValid()) return false;
    return std::fabs(frame.left - fMaximizedFrame.left) < 2 && std::fabs(frame.top - fMaximizedFrame.top) < 2
        && std::fabs(frame.Width() - fMaximizedFrame.Width()) < 2 && std::fabs(frame.Height() - fMaximizedFrame.Height()) < 2;
}

void BrowserWindow::ReportExtensionTabProperties()
{
    if (!fWebKitContext || fClosingWindow) return;
    const char* type = fPopup ? "popup" : "normal";
    const char* state = IsMinimized() ? "minimized" : fFullScreenTab ? "fullscreen" : IsMaximized() ? "maximized" : "normal";
    const std::string reported = std::string(type) + "/" + state;
    if (reported != fReportedWindowState) {
        BMessage properties;
        properties.AddString("type", type);
        properties.AddString("state", state);
        // The values extensions kept with the window, after a restart.
        if (fReportedWindowState.empty() && !fWindowSessionValues.empty())
            properties.AddString("session_values", fWindowSessionValues.c_str());
        fReportedWindowState = reported;
        fWebKitContext->SetBrowserWindowProperties(BMessenger(this), properties);
    }
    for (auto& tab : fTabs) {
        const auto* tiling = TilingOf(tab.id);
        const int64 split = tiling ? tiling->id : -1;
        if (tab.hidden == tab.reportedHidden && split == tab.reportedSplitView) continue;
        BMessage properties;
        properties.AddBool("hidden", tab.hidden);
        properties.AddInt32("split_view", int32(split));
        tab.reportedHidden = tab.hidden;
        tab.reportedSplitView = split;
        fWebKitContext->SetBrowserTabProperties(tab.view, properties);
    }
}

int64 BrowserWindow::TabAfterClose(size_t index, int64 successor) const
{
    if (fTabs.empty()) return 0;
    if (successor)
        for (const auto& tab : fTabs) if (tab.id == successor) return successor;
    // One that is about to close with it would start loading for nothing, and
    // lose its title.
    const auto stays = [&](const Tab& tab) { return InStrip(tab) && !fBulkClose.pending.contains(tab.id); };
    for (size_t i = index; i < fTabs.size(); ++i) if (stays(fTabs[i])) return fTabs[i].id;
    for (size_t i = std::min(index, fTabs.size()); i-- > 0;) if (stays(fTabs[i])) return fTabs[i].id;
    // The next tab in the strip, else the one before (hidden tabs and
    // other spaces' are not in it, #629); then any tab that is not hidden
    // (its space is shown).
    for (size_t i = index; i < fTabs.size(); ++i) if (InStrip(fTabs[i])) return fTabs[i].id;
    for (size_t i = std::min(index, fTabs.size()); i-- > 0;) if (InStrip(fTabs[i])) return fTabs[i].id;
    for (size_t i = index; i < fTabs.size(); ++i) if (!fTabs[i].hidden) return fTabs[i].id;
    for (size_t i = std::min(index, fTabs.size()); i-- > 0;) if (!fTabs[i].hidden) return fTabs[i].id;
    return fTabs[std::min(index, fTabs.size() - 1)].id;
}

size_t BrowserWindow::TabIndexForStrip(size_t stripIndex, int64 id) const
{
    // fTabs without the moving tab, as MoveTabTo counts.
    size_t shown = 0, index = 0;
    for (const auto* listed : ListedTabs(false)) {
        const auto& tab = *listed;
        if (tab.id == id) continue;
        if (InStrip(tab)) {
            if (shown == stripIndex) return index;
            ++shown;
        }
        // A pin without a tab (#1030) is in the strip alone.
        if (tab.view) ++index;
    }
    return index;
}
}
#endif
