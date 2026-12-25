#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "BlockElementWindow.h"
#include "core/ContentBlockerService.h"
#include <MessageRunner.h>
#include <StringView.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <utility>

// Block Element… (#320): resources/content-blocker/picker.js runs in the
// page's private isolated world (kept between calls, so the page's scripts
// never see it), the window looks at its state until an element is picked,
// then a BlockElementWindow turns the pick into a rule of My filters.
namespace summit {
using json = nlohmann::json;
namespace {
constexpr bigtime_t kPickerPoll = 150000;
constexpr const char* kPickerHint = "Click the element to block. ↑ and ↓ choose a larger or smaller one; Esc cancels.";

// The host name a rule names ("www.example.com"): no user, port or
// brackets.
std::string RuleHost(const std::string& url)
{
    const size_t scheme = url.find("://");
    if (scheme == std::string::npos) return { };
    std::string host = url.substr(scheme + 3, url.find_first_of("/?#", scheme + 3) - scheme - 3);
    if (const size_t at = host.rfind('@'); at != std::string::npos) host.erase(0, at + 1);
    if (!host.empty() && host.front() == '[') host = host.substr(1, host.find(']') - 1);
    else if (const size_t colon = host.find(':'); colon != std::string::npos) host.erase(colon);
    for (auto& character : host) character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    return host;
}
} // namespace

void BrowserWindow::StartElementPicker(Tab& tab, BPoint where)
{
    if (fPicker.tab) StopElementPicker(true);
    static const std::string script = ContentBlockerService::BuiltInText("picker");
    if (script.empty() || !tab.view || tab.processExited || fClosingWindow || tab.closeQueued) return;
    fPicker = { };
    fPicker.tab = tab.id;
    fPicker.generation = tab.loadGeneration;
    fPicker.session = ++fReaderRequest;
    // The menu's point is in the page view's pixels; the picker wants the
    // page's (CSS) pixels.
    const double zoom = std::max(0.1, tab.pageZoom);
    char point[64];
    std::snprintf(point, sizeof(point), "%.1f, %.1f", where.x / zoom, where.y / zoom);
    PickerScript(tab, "start", script + "\n;JSON.stringify(summitPicker.start(" + point + "))");
    BMessage tick(kElementPickerTick);
    fPickerTimer = std::make_unique<BMessageRunner>(BMessenger(this), &tick, kPickerPoll);
    // The picker's keys (Esc, Enter, the arrows) go to the page.
    tab.view->MakeFocus(true);
    fStatus->SetText(kPickerHint);
}

void BrowserWindow::PickerScript(Tab& tab, const char* action, const std::string& source)
{
    fPicker.request = ++fReaderRequest;
    fPicker.action = action;
    tab.view->EvaluateJavaScriptIsolated(source.c_str(), BMessenger(this), fPicker.request, fPicker.generation, true);
}

void BrowserWindow::StopElementPicker(bool finishInPage, const std::string& keep)
{
    if (!fPicker.tab) return;
    auto* tab = FindTabByID(fPicker.tab);
    if (finishInPage && tab && tab->view && !tab->processExited && tab->loadGeneration == fPicker.generation) {
        // A new rule hides its elements from the next page load on (once
        // the lists are converted again); until then the picker keeps them
        // hidden on this one.
        std::string script = "if (globalThis.summitPicker) { summitPicker.finish();";
        if (!keep.empty()) script += " summitPicker.preview(" + json(keep).dump() + ");";
        script += " }";
        tab->view->EvaluateJavaScriptIsolated(script.c_str(), BMessenger(), 0, fPicker.generation, true);
    }
    const BMessenger window = std::exchange(fPicker.window, BMessenger());
    fPicker = { };
    fPickerTimer.reset();
    if (window.IsValid()) window.SendMessage(B_QUIT_REQUESTED);
    if (std::string_view(fStatus->Text()) == kPickerHint) fStatus->SetText("");
}

void BrowserWindow::ElementPickerCommand(const BMessage& message)
{
    switch (message.what) {
    case kBlockElement: {
        BPoint where;
        auto* tab = FindTabByID(message.GetInt64("tab", fSelected));
        if (tab && tab->id == fSelected && message.FindPoint("where", &where) == B_OK) StartElementPicker(*tab, where);
        break;
    }
    case kElementPickerTick: {
        auto* tab = FindTabByID(fPicker.tab);
        // The page went away (another page, a closed tab, a crash).
        if (!tab || !tab->view || tab->processExited || tab->closeQueued || fClosingWindow
            || tab->loadGeneration != fPicker.generation) {
            StopElementPicker(false);
            break;
        }
        // Another tab was chosen while picking.
        if (tab->id != fSelected && !fPicker.window.IsValid()) {
            StopElementPicker(true);
            break;
        }
        // Once picked, a slower look is enough: Esc in the page cancels.
        if (fPicker.request || (fPicker.window.IsValid() && ++fPicker.ticks % 4)) break;
        PickerScript(*tab, "state", "JSON.stringify(globalThis.summitPicker ? summitPicker.state() : {state: 'cancelled'})");
        break;
    }
    case kElementPickerPreview: {
        auto* tab = FindTabByID(fPicker.tab);
        if (!tab || !tab->view || message.GetUInt64("session", 0) != fPicker.session || tab->loadGeneration != fPicker.generation)
            break;
        fPicker.previewing = message.GetString("selector", "");
        // A look at the state that is on its way is dropped for it.
        PickerScript(*tab, "preview", "JSON.stringify(summitPicker.preview(" + json(fPicker.previewing).dump() + "))");
        break;
    }
    case kElementPickerFinish:
        if (message.GetUInt64("session", 0) == fPicker.session) StopElementPicker(true, message.GetString("keep", ""));
        break;
    }
}

bool BrowserWindow::ElementPickerResult(const BMessage& message)
{
    if (!fPicker.request || message.GetUInt64("identifier", 0) != fPicker.request) return false;
    const std::string action = std::exchange(fPicker.action, { });
    fPicker.request = 0;
    BMessenger view;
    auto* tab = FindTabByID(fPicker.tab);
    if (!tab || !tab->view || message.FindMessenger("view", &view) != B_OK || view != BMessenger(tab->view)
        || message.GetUInt64("generation", 0) != fPicker.generation) {
        StopElementPicker(false);
        return true;
    }
    const std::string text = message.GetString("result", "");
    const json result = text.size() <= 1000000 ? json::parse(text, nullptr, false) : json();
    if (action == "preview") {
        BMessage previewed(kElementPickerPreviewed);
        previewed.AddString("selector", fPicker.previewing.c_str());
        previewed.AddInt32("count", !message.HasString("error") && result.is_number_integer() ? result.get<int32>() : -1);
        fPicker.window.SendMessage(&previewed);
        return true;
    }
    // start() returns true. Only state() must supply a state object.
    const bool started = action == "start" && result.is_boolean() && result.get<bool>();
    if (message.HasString("error") || (!started && !result.is_object())) {
        // The page would not run it (a page that is not HTML, an error page).
        if (action == "start") fStatus->SetText("Block element does not work on this page.");
        StopElementPicker(action != "start");
        return true;
    }
    if (action != "state") return true;
    const std::string state = result.value("state", "");
    if (state == "cancelled") {
        StopElementPicker(false);
        return true;
    }
    if (state != "picked" || fPicker.window.IsValid()) return true;
    std::vector<BlockElementWindow::Candidate> candidates;
    if (const auto found = result.find("candidates"); found != result.end() && found->is_array()) {
        for (const auto& entry : *found) {
            if (!entry.is_object() || !entry.contains("selector") || !entry["selector"].is_string()) continue;
            const auto count = entry.find("count");
            candidates.push_back({ entry["selector"].get<std::string>(),
                count != entry.end() && count->is_number_integer() ? count->get<int32>() : 0 });
        }
    }
    std::string url = tab->url;
    if (const auto found = result.find("url"); found != result.end() && found->is_string()) url = found->get<std::string>();
    if (std::string_view(fStatus->Text()) == kPickerHint) fStatus->SetText("");
    auto* window = new BlockElementWindow(this, fPicker.session, RuleHost(url), candidates);
    fPicker.window = BMessenger(window);
    window->Show();
    return true;
}
} // namespace summit
#endif
