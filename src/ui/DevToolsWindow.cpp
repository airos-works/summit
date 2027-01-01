#if SUMMIT_MODERN_WEBKIT
#include "DevToolsWindow.h"
#include "Messages.h"
#include "ResponsiveDesign.h"
#include "core/DevToolsFormat.h"
#include "core/Favicon.h"
#include <WebKit/WebKitContext.h>
#include <WebKit/WebKitInspector.h>
#include <WebKit/WebKitView.h>
#include <Application.h>
#include <Bitmap.h>
#include <Button.h>
#include <DataIO.h>
#include <GroupView.h>
#include <InterfaceDefs.h>
#include <LayoutBuilder.h>
#include <MessageRunner.h>
#include <Screen.h>
#include <ScrollView.h>
#include <TabView.h>
#include <TextControl.h>
#include <TextView.h>
#include <TranslationUtils.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace summit {
using namespace devtools;
namespace {
constexpr uint32 kPulse = 'dvpu', kTogglePicker = 'dvpk', kFocusSearch = 'dvfs', kToggleDock = 'dvtd', kDockTo = 'dvdt';
// The extension panel bar: its search field (typed, Enter) and buttons ("button").
constexpr uint32 kExtensionSearch = 'dvxs', kExtensionSearchNext = 'dvxn', kExtensionButton = 'dvxb';
// Where the last Developer Tools window was, for the next one, and whether it
// was docked.
BRect sLastFrame;
bool sDocked = false;
// Where docked tools go: 0 under the page, 1 beside it.
int32 sDockSide = 0;
// Tools windows' identifiers for the engine (extensions' DEVTOOLS commands).
uint64 sNextToolsIdentifier = 0;

BMessage* DockMessage(int32 side)
{
    auto* message = new BMessage(kDockTo);
    message->AddInt32("side", side);
    return message;
}

BRect FrameBeside(BRect browser)
{
    const BRect screen = BScreen().Frame();
    BRect frame = sLastFrame.IsValid() ? sLastFrame.OffsetByCopy(24, 24) : BRect(0, 0, 1039, 759);
    if (!sLastFrame.IsValid()) {
        // Over the lower part of the page it is about.
        frame.OffsetTo(browser.left + 40, browser.top + 60);
    }
    frame.right = std::min(frame.right, frame.left + screen.Width() - 20);
    frame.bottom = std::min(frame.bottom, frame.top + screen.Height() - 50);
    if (frame.right > screen.right - 5) frame.OffsetBy(screen.right - 5 - frame.right, 0);
    if (frame.bottom > screen.bottom - 5) frame.OffsetBy(0, screen.bottom - 5 - frame.bottom);
    if (frame.left < 5) frame.OffsetTo(5, frame.top);
    if (frame.top < 30) frame.OffsetTo(frame.left, 30);
    return frame;
}

// The tabs, in their order; extensions' panels follow them.
const char* const kPanels[] = {"elements", "network", "console", "storage", "sources", "performance"};
constexpr int32 kBuiltInPanels = static_cast<int32>(std::size(kPanels));
enum { kElementsPanel, kNetworkPanel, kConsolePanel, kStoragePanel, kSourcesPanel, kPerformancePanel };

int32 PanelIndex(const char* name)
{
    for (int32 i = 0; i < static_cast<int32>(std::size(kPanels)); ++i)
        if (!std::strcmp(name, kPanels[i])) return i;
    return kElementsPanel;
}

std::string TitleFor(const std::string& page)
{
    return page.empty() ? std::string("Developer tools") : "Developer tools — " + page;
}

// An image an extension gave (devtools.panels.create's icon, a button's):
// its bytes as base64, decoded by the system's translators.
std::shared_ptr<BBitmap> IconFrom(const std::string& base64)
{
    std::string bytes;
    if (base64.empty() || !DecodeBase64(base64, bytes) || bytes.empty()) return nullptr;
    BMemoryIO stream(bytes.data(), bytes.size());
    std::shared_ptr<BBitmap> bitmap(BTranslationUtils::GetBitmap(&stream));
    return bitmap && bitmap->IsValid() ? bitmap : nullptr;
}

// A panel's tab with its extension's icon before the title (the label
// starts with room for it).
constexpr float kTabIconSize = 16;
class IconTab final : public BTab {
public:
    explicit IconTab(std::shared_ptr<BBitmap> icon) : fIcon(std::move(icon)) { }
    void DrawLabel(BView* owner, BRect frame) override
    {
        BTab::DrawLabel(owner, frame);
        if (!fIcon) return;
        const float left = frame.left + 6;
        const float top = std::floor(frame.top + (frame.Height() - kTabIconSize) / 2);
        owner->PushState();
        owner->SetDrawingMode(B_OP_ALPHA);
        owner->SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
        owner->DrawBitmap(fIcon.get(), fIcon->Bounds(), BRect(left, top, left + kTabIconSize - 1, top + kTabIconSize - 1), B_FILTER_BITMAP_BILINEAR);
        owner->PopState();
    }
private:
    std::shared_ptr<BBitmap> fIcon;
};

// An extension's status bar button: its icon, or its tooltip's first letter.
void SetButtonIcon(BButton* button, const std::shared_ptr<BBitmap>& icon)
{
    if (!icon) return;
    BBitmap scaled(BRect(0, 0, kTabIconSize - 1, kTabIconSize - 1), B_BITMAP_ACCEPTS_VIEWS, B_RGBA32);
    if (scaled.InitCheck() != B_OK) return;
    auto* view = new BView(scaled.Bounds(), "icon", 0, 0);
    scaled.AddChild(view);
    if (scaled.Lock()) {
        view->SetHighColor(0, 0, 0, 0);
        view->SetDrawingMode(B_OP_COPY);
        view->FillRect(scaled.Bounds());
        view->SetDrawingMode(B_OP_ALPHA);
        view->SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
        view->DrawBitmap(icon.get(), icon->Bounds(), scaled.Bounds(), B_FILTER_BITMAP_BILINEAR);
        view->Sync();
        scaled.RemoveChild(view);
        scaled.Unlock();
    }
    delete view;
    button->SetIcon(&scaled);
    button->SetLabel(nullptr);
}

// HAR's type names (Chrome's _resourceType) from the inspector's.
std::string ResourceType(const std::string& type)
{
    std::string lower;
    for (const char c : type) lower += static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
    return lower.empty() ? std::string("other") : lower;
}
}

DevToolsWindow::DevToolsWindow(BMessenger owner, int64 tab, const std::string& pageTitle, BRect browserFrame,
    std::shared_ptr<BWebKitContext> context)
    : BWindow(FrameBeside(browserFrame), TitleFor(pageTitle).c_str(), B_DOCUMENT_WINDOW,
        B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS)
    , fOwner(owner)
    , fTab(tab)
    , fContext(std::move(context))
    , fToolsIdentifier(++sNextToolsIdentifier)
{
    const char* trace = std::getenv("SUMMIT_DEVTOOLS_TRACE");
    fTrace = trace && (!std::strcmp(trace, "1") || !std::strcmp(trace, "2"));
    fTraceProtocol = trace && !std::strcmp(trace, "2");
    fElements = new ElementsPanel(fSession, *this);
    fNetwork = new NetworkPanel(fSession, *this);
    fConsole = new ConsolePanel(fSession, *this);
    fStorage = new StoragePanel(fSession, *this);
    fSources = new SourcesPanel(fSession, *this);
    fPerformance = new PerformancePanel(fSession, *this);
    fTabs = new BTabView("panels", B_WIDTH_FROM_LABEL);
    fTabs->SetBorder(B_NO_BORDER);
    const auto add = [this](BView* panel, const char* label) {
        auto* tab = new BTab();
        fTabs->AddTab(panel, tab);
        tab->SetLabel(label);
    };
    add(fElements, "Elements");
    add(fNetwork, "Network");
    add(fConsole, "Console");
    add(fStorage, "Storage");
    add(fSources, "Sources");
    add(fPerformance, "Performance");
    fDockButton = new BButton("dock", "Dock below", DockMessage(0));
    fDockButton->SetToolTip("Show the tools under the page in the browser window");
    fDockRightButton = new BButton("dock-right", "Dock beside", DockMessage(1));
    fDockRightButton->SetToolTip("Show the tools beside the page in the browser window");
    fUndockButton = new BButton("undock", "Undock", DockMessage(-1));
    fUndockButton->SetToolTip("Show the tools in a window of their own");
    fUndockButton->SetEnabled(false);
    // The page at a phone's or tablet's size in its browser window (#155);
    // pressed while the tab is in the mode.
    fResponsiveButton = new BButton("responsive", "Responsive design mode", new BMessage(kResponsiveDesign));
    fResponsiveButton->SetBehavior(BButton::B_TOGGLE_BEHAVIOR);
    fResponsiveButton->SetToolTip("Show the page at a phone's, tablet's or chosen size");
    // The shown extension panel's bar: its search field and buttons.
    fExtensionSearch = new BTextControl("extension-search", nullptr, "", new BMessage(kExtensionSearchNext));
    fExtensionSearch->SetModificationMessage(new BMessage(kExtensionSearch));
    fExtensionSearch->SetToolTip("Search the panel (Enter: the next result)");
    fExtensionSearch->SetExplicitMinSize(BSize(140, B_SIZE_UNSET));
    fExtensionBar = new BGroupView(B_HORIZONTAL, 4);
    fExtensionBar->AddChild(fExtensionSearch);
    // Extensions' devtools pages run here unseen, one per extension.
    fExtensionPageHolder = new BView(BRect(0, 0, 9, 9), "extension-devtools-pages", B_FOLLOW_NONE, 0);
    fExtensionPageHolder->Hide();
    BLayoutBuilder::Group<>(this, B_VERTICAL, 0)
        // On the left: a narrow dock clips the tools' right side.
        .AddGroup(B_HORIZONTAL, 4).SetInsets(4, 2, 4, 0)
            .Add(fDockButton)
            .Add(fDockRightButton)
            .Add(fUndockButton)
            .AddStrut(8)
            .Add(fResponsiveButton)
            .AddGlue()
            .Add(fExtensionBar)
        .End()
        .Add(fTabs)
        .Add(fExtensionPageHolder);
    SetSizeLimits(560, 10000, 360, 10000);
    // The element picker, as in other browsers; Alt+F finds in the tree.
    AddShortcut('C', B_SHIFT_KEY, new BMessage(kTogglePicker));
    AddShortcut('F', 0, new BMessage(kFocusSearch));
    // Docks or undocks, as the button does.
    AddShortcut('D', B_SHIFT_KEY, new BMessage(kToggleDock));
    // The browser window's shortcuts for Responsive Design Mode.
    AddShortcut('R', B_SHIFT_KEY | B_OPTION_KEY, new BMessage(kResponsiveDesign));
    AddShortcut('M', B_SHIFT_KEY, new BMessage(kResponsiveDesign));
    UpdateExtensionBar();
    // "Show in Style Sheet" goes to an extension that asked to open resources.
    fElements->openResource = [this](const std::string& url, int line) { return OpenResourceInExtension(url, "stylesheet", line); };
}

DevToolsWindow::~DevToolsWindow() = default;

void DevToolsWindow::SetInspector(std::shared_ptr<BWebKitInspectorSession> inspector, const std::string& pageTarget)
{
    fInspector = std::move(inspector);
    fSession.Start();
    fSession.AssumePageTarget(pageTarget);
    for (const auto& message : fSession.TakeOutgoing()) fInspector->Send(message.c_str());
    // An announcement that found the window's port full is made up for here.
    BMessage pulse(kPulse);
    fPulse = std::make_unique<BMessageRunner>(BMessenger(this), &pulse, 500000);
}

bool DevToolsWindow::DockedByDefault() { return sDocked; }
int32 DevToolsWindow::DockSideByDefault() { return sDockSide; }

// The buttons of the places the tools are not in.
void DevToolsWindow::UpdateDockButtons(int32 side)
{
    fDockButton->SetEnabled(side != 0);
    fDockRightButton->SetEnabled(side != 1);
    fUndockButton->SetEnabled(side >= 0);
}

void DevToolsWindow::Dock(const BMessage& place)
{
    BWindow* owner = nullptr;
    if (place.FindPointer("owner", reinterpret_cast<void**>(&owner)) != B_OK || !owner) return;
    if (!fDocked || fDockOwner != owner) {
        if (!fDocked) fUndockedFrame = Frame();
        if (fDockOwner && fDockOwner != owner) RemoveFromSubset(fDockOwner);
        fDocked = true;
        fDockOwner = owner;
        // Over the browser window's dock, above that window only.
        SetLook(B_NO_BORDER_WINDOW_LOOK);
        SetFeel(B_FLOATING_SUBSET_WINDOW_FEEL);
        AddToSubset(owner);
        // The dock sets the size: the panels' minimum would otherwise make
        // the window taller than the dock (and cover the window's bottom).
        SetFlags(Flags() & ~B_AUTO_UPDATE_SIZE_LIMITS);
        SetSizeLimits(100, 100000, 60, 100000);
    }
    UpdateDockButtons(place.GetInt32("side", 0));
    BRect frame;
    const bool shown = place.GetBool("shown", false) && place.FindRect("frame", &frame) == B_OK && frame.IsValid();
    if (shown) {
        MoveTo(frame.LeftTop());
        ResizeTo(frame.Width(), frame.Height());
        if (IsHidden()) Show();
    } else if (!IsHidden()) Hide();
}

void DevToolsWindow::Undock()
{
    if (!fDocked) return;
    fDocked = false;
    if (fDockOwner) RemoveFromSubset(fDockOwner);
    fDockOwner = nullptr;
    SetLook(B_DOCUMENT_WINDOW_LOOK);
    SetFeel(B_NORMAL_WINDOW_FEEL);
    SetSizeLimits(560, 10000, 360, 10000);
    SetFlags(Flags() | B_AUTO_UPDATE_SIZE_LIMITS);
    if (fUndockedFrame.IsValid()) {
        MoveTo(fUndockedFrame.LeftTop());
        ResizeTo(fUndockedFrame.Width(), fUndockedFrame.Height());
    }
    UpdateDockButtons(-1);
    if (IsHidden()) Show();
    Activate();
}

bool DevToolsWindow::QuitRequested()
{
    sLastFrame = fDocked && fUndockedFrame.IsValid() ? fUndockedFrame : Frame();
    fPulse.reset();
    // The page's highlight and picker go with the tools, whoever else is
    // connected to it.
    if (fInspector) {
        fSession.DOM().SetPicking(false);
        fSession.DOM().HideHighlight();
        // Throttling is the whole profile's: it ends with the tools.
        fSession.SetThrottling(0, 0);
        for (const auto& message : fSession.TakeOutgoing()) fInspector->Send(message.c_str());
    }
    // Extensions waiting for an evaluation hear that it will not come.
    if (fContext) {
        for (const auto& [serial, command] : std::exchange(fExtensionEvaluations, { }))
            fContext->RespondToBrowserCommandWithData(command, B_ERROR, nullptr, "The developer tools were closed.");
        for (const auto& pending : std::exchange(fPendingResources, { }))
            fContext->RespondToBrowserCommandWithData(pending.command, B_ERROR, nullptr, "The developer tools were closed.");
        for (const auto& [serial, pane] : std::exchange(fPaneEvaluations, { }))
            fContext->RespondToBrowserCommandWithData(pane.first, B_ERROR, nullptr, "The developer tools were closed.");
        // What the engine keeps for the tools (the extensions' inspector session) ends.
        fContext->DevToolsExtensionEvent(fToolsIdentifier, "closed");
    }
    // The page stops reporting when its session ends.
    fInspector.reset();
    BMessage closed(kDeveloperToolsClosed);
    closed.AddInt64("tab", fTab);
    closed.AddMessenger("window", BMessenger(this));
    fOwner.SendMessage(&closed);
    return true;
}

void DevToolsWindow::MessageReceived(BMessage* message)
{
    switch (message->what) {
        case B_WEBKIT_INSPECTOR_MESSAGES:
        case kPulse:
            PanelShown();
            Drain();
            // Docked tools hidden or shown again: their extensions' panel too.
            ExtensionEvents({ });
            // Styles the page changed are read again a moment later.
            if (fSession.DOM().StylesWaiting()) Sync();
            break;
        case kResponsiveDesign: {
            // The browser window decides, and says what it did.
            BMessage toggle(kResponsiveDesign);
            toggle.AddInt64("tab", fTab);
            fOwner.SendMessage(&toggle);
            break;
        }
        case kResponsiveDesignState:
            fResponsiveButton->SetValue(message->GetBool("active", false) ? B_CONTROL_ON : B_CONTROL_OFF);
            break;
        case kToggleDock:
        case kDockTo: {
            // -1 undocks, 0 docks under the page, 1 beside it; the shortcut
            // undocks, or docks where the tools last were. The browser window
            // places docked tools; it is asked.
            const int32 side = message->what == kToggleDock ? (fDocked ? -1 : sDockSide) : message->GetInt32("side", -1);
            sDocked = side >= 0;
            if (side >= 0) sDockSide = side;
            BMessage dock(kDockDeveloperTools);
            dock.AddInt64("tab", fTab);
            dock.AddBool("docked", side >= 0);
            dock.AddInt32("side", std::max<int32>(side, 0));
            fOwner.SendMessage(&dock);
            break;
        }
        case kDeveloperToolsDock:
            if (message->GetBool("docked", false)) Dock(*message);
            else Undock();
            break;
        case kTogglePicker:
            fTabs->Select(kElementsPanel);
            PanelShown();
            fElements->SetPicking(!fElements->Picking());
            break;
        case kFocusSearch:
            if (fTabs->Selection() == kElementsPanel) fElements->FocusSearch();
            else if (fShownExtensionPanel) fExtensionSearch->MakeFocus(true);
            break;
        case kDeveloperToolsPage: {
            const char* title = nullptr;
            if (message->FindString("title", &title) == B_OK) SetTitle(TitleFor(title).c_str());
            break;
        }
        case kShowDeveloperTools: {
            // "panel": which one to show ("elements", "network", "console" or
            // "storage"), if any. "pick": the element picker is started, and
            // the page keeps the focus. "inspect": the element at that point
            // of the page view, whose zoom is "zoom", is selected.
            const char* panel = nullptr;
            if (message->FindString("panel", &panel) == B_OK) fTabs->Select(PanelIndex(panel));
            PanelShown();
            BPoint where;
            if (message->FindPoint("inspect", &where) == B_OK) {
                const double zoom = std::max(0.1, message->GetDouble("zoom", 1));
                fElements->InspectAt(static_cast<float>(where.x / zoom), static_cast<float>(where.y / zoom));
            }
            if (message->GetBool("pick", false)) {
                fElements->SetPicking(true);
                if (!IsHidden()) break;
            }
            if (IsMinimized()) Minimize(false);
            Activate(true);
            break;
        }
        case kDeveloperToolsCommand: {
            BMessage reply(B_REPLY);
            Command(*message, reply);
            message->SendReply(&reply);
            break;
        }
        case kDevToolsExtensionPages: {
            // Made on the application thread; owned here from now on.
            void* pointer = nullptr;
            for (int32 i = 0; message->FindPointer("view", i, &pointer) == B_OK; ++i) {
                auto* view = static_cast<BWebKitView*>(pointer);
                fExtensionPageHolder->AddChild(view);
                fExtensionPages.push_back({view, message->GetString("extension", i, "")});
            }
            fNavigationsTold = fSession.Navigations();
            fSelectionTold = fSession.DOM().Selected();
            break;
        }
        case B_WEBKIT_BROWSER_COMMAND:
            if (message->GetUInt32("command", 0) == B_WEBKIT_BROWSER_DEVTOOLS) ExtensionCommand(*message);
            break;
        case B_WEBKIT_STATE_CHANGED:
            ExtensionPanelState(*message);
            break;
        case B_COLORS_UPDATED:
            // The theme extensions draw in may have changed.
            BWindow::MessageReceived(message);
            ExtensionEvents({ });
            break;
        case kExtensionSearch:
        case kExtensionSearchNext: {
            // ExtensionPanel.onSearch: performSearch as the text changes,
            // cancelSearch when it is cleared, nextSearchResult on Enter.
            if (!fContext || !fShownExtensionPanel) break;
            const std::string text = fExtensionSearch->Text();
            std::string action = message->what == kExtensionSearchNext ? "nextSearchResult" : text.empty() ? "cancelSearch" : "performSearch";
            if (message->what == kExtensionSearch && text == fSearchTold) break;
            if (message->what == kExtensionSearchNext && (modifiers() & B_SHIFT_KEY)) action = "previousSearchResult";
            if (message->what == kExtensionSearch) fSearchTold = text;
            nlohmann::json search = {{"action", action}};
            if (action == "performSearch") search["queryString"] = text;
            fContext->DevToolsExtensionEvent(fToolsIdentifier, "search", search.dump().c_str(), fShownExtensionPanel);
            break;
        }
        case kExtensionButton:
            if (fContext) fContext->DevToolsExtensionEvent(fToolsIdentifier, "button-clicked", "{}", message->GetUInt64("button", 0));
            break;
        default: BWindow::MessageReceived(message);
    }
}

void DevToolsWindow::Command(const BMessage& message, BMessage& reply)
{
    // A way to run script in any page must not be open to every program.
    const char* allowed = std::getenv("SUMMIT_ENABLE_INPUT_SYNTHESIS");
    if (!allowed || std::strcmp(allowed, "1")) {
        reply.AddString("error", "Refused: Summit was not started with SUMMIT_ENABLE_INPUT_SYNTHESIS=1");
        return;
    }
    const std::string action = message.GetString("action", ""), argument = message.GetString("argument", "");
    std::string error;
    Drain();
    if (action == "panel") {
        // A built-in panel's name, or an extension panel's title.
        int32 index = PanelIndex(argument.c_str());
        for (size_t i = 0; i < fExtensionPanels.size(); ++i)
            if (fExtensionPanels[i].title == argument) index = kBuiltInPanels + static_cast<int32>(i);
        fTabs->Select(index);
        PanelShown();
    } else if (action == "dock") {
        // "on" (under the page), "right" or "off", as the buttons do (the
        // browser window answers).
        std::unique_ptr<BMessage> dock(DockMessage(argument == "off" ? -1 : argument == "right" ? 1 : 0));
        MessageReceived(dock.get());
    } else if (action != "state" && !fElements->Command(action, argument, error) && !fNetwork->Command(action, argument, error)
        && !fConsole->Command(action, argument, error) && !fStorage->Command(action, argument, error)
        && !fSources->Command(action, argument, error) && !fPerformance->Command(action, argument, error))
        error = "Unknown action";
    Drain();
    if (!error.empty()) reply.AddString("error", error.c_str());
    reply.AddString("json", StateJSON().c_str());
}

std::string DevToolsWindow::StateJSON()
{
    using nlohmann::json;
    static const char* const levels[] = {"debug", "log", "info", "warning", "error"};
    static const char* const kinds[] = {"message", "navigation", "input", "result"};
    static const char* const bodies[] = {"none", "waiting", "loaded", "failed"};
    json requests = json::array(), entries = json::array();
    for (const auto& request : fSession.Requests()) {
        requests.push_back({{"serial", request.serial}, {"url", request.url}, {"name", request.Name()}, {"method", request.method},
            {"status", request.StatusLabel()}, {"type", request.type}, {"mimeType", request.mimeType}, {"size", request.size},
            {"transferred", request.transferred}, {"duration", request.Duration()}, {"pending", request.Pending()},
            {"error", request.IsError()}, {"redirected", request.redirected}, {"source", request.source},
            {"initiator", request.initiator}, {"requestHeaders", request.requestHeaders.size()},
            {"responseHeaders", request.responseHeaders.size()}, {"hasRequestBody", request.hasRequestBody},
            {"body", bodies[static_cast<int>(request.bodyState)]}, {"bodySize", request.body.size()}, {"bodyError", request.bodyError}});
    }
    for (const auto& entry : fSession.Entries()) {
        entries.push_back({{"kind", kinds[static_cast<int>(entry.kind)]}, {"level", levels[static_cast<int>(entry.level)]},
            {"text", entry.text}, {"place", entry.Location()}, {"repeat", entry.repeat}, {"stack", entry.stack},
            {"source", entry.source}});
    }
    json pages = json::array(), panels = json::array();
    for (const auto& page : fExtensionPages) pages.push_back({{"extension", page.extension}});
    for (const auto& panel : fExtensionPanels)
        panels.push_back({{"panel", panel.panel}, {"title", panel.title}, {"loaded", panel.loaded}, {"shown", panel.panel == fShownExtensionPanel}});
    const int32 selection = fTabs->Selection();
    const std::string panelName = selection >= kBuiltInPanels && selection - kBuiltInPanels < static_cast<int32>(fExtensionPanels.size())
        ? fExtensionPanels[selection - kBuiltInPanels].title : kPanels[std::clamp<int32>(selection, 0, kBuiltInPanels - 1)];
    json state = {{"title", Title()}, {"panel", panelName}, {"page", fSession.PageURL()},
        {"tools", fToolsIdentifier}, {"theme", Theme()}, {"extensionPages", pages}, {"extensionPanels", panels},
        {"requests", requests}, {"entries", entries}, {"elements", json::parse(fElements->StateJSON())},
        {"network", json::parse(fNetwork->StateJSON())}, {"console", json::parse(fConsole->StateJSON())},
        {"storage", json::parse(fStorage->StateJSON())}, {"sources", json::parse(fSources->StateJSON())},
        {"performance", json::parse(fPerformance->StateJSON())}, {"docked", fDocked}, {"dockSide", sDockSide}, {"hidden", IsHidden()},
        {"frame", {Frame().left, Frame().top, Frame().right, Frame().bottom}}};
    return state.dump(-1, ' ', false, json::error_handler_t::replace);
}

void DevToolsWindow::PanelShown()
{
    // The Storage panel reads the page only while it is looked at; the
    // Elements panel reads the document the first time it is.
    const int32 panel = fTabs->Selection();
    if (panel == fShownPanel) return;
    fShownPanel = panel;
    fStorage->SetShown(panel == kStoragePanel);
    fElements->SetShown(panel == kElementsPanel);
    fSources->SetShown(panel == kSourcesPanel);
    ExtensionEvents({ });
}

void DevToolsWindow::DispatchMessage(BMessage* message, BHandler* handler)
{
    // Escape stops the element picker, wherever the focus is.
    if (message->what == B_KEY_DOWN && fElements->Picking()) {
        const char* bytes = nullptr;
        if (message->FindString("bytes", &bytes) == B_OK && bytes && bytes[0] == B_ESCAPE) {
            fElements->SetPicking(false);
            return;
        }
    }
    BWindow::DispatchMessage(message, handler);
    // A click on a tab changes the selection without telling the window.
    if (message->what == B_MOUSE_UP || message->what == B_KEY_DOWN) {
        PanelShown();
        ExtensionSidebarState();
    }
}

void DevToolsWindow::Drain()
{
    if (!fInspector) return;
    ExtensionResults();
    std::vector<std::string> messages;
    if (fInspector->Take(messages)) {
        for (const auto& message : messages) {
            if (fTraceProtocol) std::fprintf(stderr, "Summit devtools protocol: %.400s\n", message.c_str());
            fSession.Receive(message);
        }
        Sync();
    }
    if (!fOverflowShown && fInspector->Overflowed()) {
        fOverflowShown = true;
        std::fprintf(stderr, "Summit developer tools: the page reported faster than its tools could read; some of it was lost\n");
    }
}

void DevToolsWindow::Sync()
{
    // A panel that is shown a change may ask the session for more (a body);
    // the question is sent and its effect shown in the next round.
    if (fSyncing) return;
    fSyncing = true;
    for (int round = 0; round < 8; ++round) {
        bool sent = false;
        if (fInspector) {
            for (const auto& message : fSession.TakeOutgoing()) {
                fInspector->Send(message.c_str());
                sent = true;
            }
        }
        const auto changes = fSession.TakeChanges();
        if (!changes.Any() && !sent) break;
        if (fTrace) Trace(changes);
        fElements->Apply(changes);
        fNetwork->Apply(changes);
        fConsole->Apply(changes);
        fStorage->Apply(changes);
        fSources->Apply(changes);
        fPerformance->Apply(changes);
        ExtensionEvents(changes);
    }
    fSyncing = false;
    ExtensionResults();
    // An element chosen in the page is shown.
    if (fElements->TakePicked()) {
        fTabs->Select(kElementsPanel);
        PanelShown();
        if (IsMinimized()) Minimize(false);
        Activate(true);
    }
}

void DevToolsWindow::Trace(const Changes& changes)
{
    if (changes.origins) {
        std::string origins;
        for (const auto& origin : fSession.StorageOrigins()) origins += " " + origin;
        std::fprintf(stderr, "Summit devtools: origins%s\n", origins.c_str());
    }
    if (changes.requestsReset) std::fprintf(stderr, "Summit devtools: requests reset, %zu kept\n", fSession.Requests().size());
    for (const auto serial : changes.requests) {
        const auto* request = fSession.FindRequest(serial);
        if (!request || request->Pending()) continue;
        std::fprintf(stderr, "Summit devtools: request %s %s %s %s %s %s\n", request->StatusLabel().c_str(), request->method.c_str(),
            request->type.c_str(), FormatBytes(request->size).c_str(), FormatDuration(request->Duration()).c_str(), request->url.c_str());
    }
    for (const auto serial : changes.bodies) {
        const auto* request = fSession.FindRequest(serial);
        if (!request) continue;
        std::fprintf(stderr, "Summit devtools: body %s %zu bytes %s %s\n", request->bodyState == BodyState::Loaded ? "loaded" : "unavailable",
            request->body.size(), request->bodyError.c_str(), request->url.c_str());
    }
    if (changes.consoleReset) {
        std::fprintf(stderr, "Summit devtools: console reset, %zu kept\n", fSession.Entries().size());
        fTracedEntries = 0;
    }
    const auto& entries = fSession.Entries();
    static const char* const levels[] = {"debug", "log", "info", "warning", "error"};
    for (size_t i = std::min(fTracedEntries, entries.size()); i < entries.size(); ++i)
        std::fprintf(stderr, "Summit devtools: console %s %s [%s]\n", levels[static_cast<int>(entries[i].level)],
            entries[i].text.c_str(), entries[i].Location().c_str());
    fTracedEntries = entries.size();
}

const char* DevToolsWindow::Theme()
{
    // Dark when the system's documents are: extensions draw their panels to match.
    const rgb_color background = ui_color(B_DOCUMENT_BACKGROUND_COLOR);
    return background.red * 299 + background.green * 587 + background.blue * 114 < 128000 ? "dark" : "light";
}

void DevToolsWindow::AddExtensionPanel(const BMessage& message)
{
    const uint64 panel = message.GetUInt64("panel", 0), command = message.GetUInt64("command", 0);
    const bool forPane = message.GetBool("pane", false);
    auto* pane = forPane ? FindPane(panel) : nullptr;
    status_t status = B_NO_INIT;
    BWebKitView* view = fContext && (!forPane || pane)
        ? fContext->CreateExtensionDevToolsPanel(BRect(0, 0, 399, 299), panel, BMessenger(this), &status) : nullptr;
    if (!view) {
        if (fContext && command)
            fContext->RespondToBrowserCommandWithData(command, B_ERROR, nullptr, ("The page could not be made: " + std::string(std::strerror(status))).c_str());
        return;
    }
    if (pane) {
        // setPage: the page instead of the text (a later page replaces it).
        if (pane->page) {
            pane->holder->RemoveChild(pane->page);
            delete pane->page;
        } else
            pane->textScroll->Hide();
        pane->page = view;
        pane->loaded = false;
        pane->holder->GroupLayout()->AddView(view, 1);
        fShownPanes.erase(panel);
        if (command) fContext->RespondToBrowserCommandWithData(command, B_OK, "null");
        return;
    }
    const std::string title = message.GetString("title", "");
    auto icon = IconFrom(message.GetString("icon", ""));
    auto* tab = icon ? new IconTab(icon) : new BTab();
    fTabs->AddTab(view, tab);
    // Room for the icon before the title.
    tab->SetLabel(icon ? ("      " + title).c_str() : title.c_str());
    fExtensionPanels.push_back({panel, title, view});
    if (command) fContext->RespondToBrowserCommandWithData(command, B_OK, "null");
}

DevToolsWindow::ExtensionPane* DevToolsWindow::FindPane(uint64 pane)
{
    for (auto& entry : fExtensionPanes)
        if (entry.pane == pane) return &entry;
    return nullptr;
}

void DevToolsWindow::ExtensionCommand(const BMessage& message)
{
    using nlohmann::json;
    const uint64 identifier = message.GetUInt64("identifier", 0);
    if (!identifier || !fContext) return;
    const auto fail = [&](const std::string& error) {
        fContext->RespondToBrowserCommandWithData(identifier, B_ERROR, nullptr, error.c_str());
    };
    if (message.GetUInt64("tools", 0) != fToolsIdentifier) {
        fail("These developer tools have closed.");
        return;
    }
    const std::string method = message.GetString("method", "");
    const auto arguments = json::parse(message.GetString("arguments", "{}"), nullptr, false);
    const auto text = [&](const char* key) {
        const auto found = arguments.is_object() ? arguments.find(key) : arguments.end();
        return found != arguments.end() && found->is_string() ? found->get<std::string>() : std::string();
    };
    if (method == "panels.create") {
        // Its view is made on WebKit's application thread, this window locked.
        BMessage create(kCreateDevToolsPanelOnApp);
        create.AddMessenger("window", BMessenger(this));
        create.AddUInt64("panel", message.GetUInt64("panel", 0));
        create.AddString("title", text("title").c_str());
        create.AddString("icon", text("icon").c_str());
        create.AddUInt64("command", identifier);
        if (be_app->PostMessage(&create) != B_OK) fail("The browser is not available.");
    } else if (method == "inspectedWindow.eval") {
        if (arguments.is_object() && (arguments.value("useContentScriptContext", false) || arguments.contains("contextSecurityOrigin"))) {
            // The engine evaluates in content scripts' worlds itself; the
            // tools' session sees only the page's own.
            fContext->RespondToBrowserCommandWithData(identifier, B_OK, json({{"exceptionInfo", {{"isError", true},
                {"code", "E_NOTSUPPORTED"}, {"description", "useContentScriptContext is not supported"}, {"details", json::array()}}}}).dump().c_str());
            return;
        }
        fExtensionEvaluations[fSession.EvaluateForExtension(text("expression"), text("frameURL"))] = identifier;
        Sync();
    } else if (method == "network.getHAR") {
        // All requests the tools hold (Chrome's are those since they opened).
        std::vector<const devtools::Request*> requests;
        for (const auto& request : fSession.Requests()) requests.push_back(&request);
        auto archive = json::parse(NetworkPanel::Har(requests), nullptr, false);
        auto log = archive.is_object() && archive.contains("log") ? archive["log"] : json::object();
        // Chrome's _resourceType, in the order of the requests.
        if (log.contains("entries") && log["entries"].is_array() && log["entries"].size() == requests.size())
            for (size_t i = 0; i < requests.size(); ++i) {
                log["entries"][i]["_resourceType"] = ResourceType(requests[i]->type);
                log["entries"][i]["_serial"] = requests[i]->serial;
            }
        fContext->RespondToBrowserCommandWithData(identifier, B_OK, log.dump(-1, ' ', false, json::error_handler_t::replace).c_str());
    } else if (method == "network.getContent") {
        // A finished request's body, read from the page if the Network panel
        // has not yet (ExtensionResults answers once it is there).
        const auto serial = arguments.is_object() && arguments.contains("serial") && arguments["serial"].is_number()
            ? static_cast<uint64_t>(arguments["serial"].get<double>()) : 0;
        if (!fSession.FindRequest(serial)) {
            fContext->RespondToBrowserCommandWithData(identifier, B_OK, json({{"content", nullptr}, {"encoding", ""}}).dump().c_str());
            return;
        }
        fSession.RequestBody(serial);
        fPendingContents.push_back({identifier, serial, system_time() + 10000000});
        Sync();
        ExtensionResults();
    } else if (method == "panels.openResource") {
        fTabs->Select(kSourcesPanel);
        PanelShown();
        if (IsMinimized()) Minimize(false);
        Activate(true);
        std::string error;
        const auto url = text("url");
        const auto number = [&](const char* key) {
            const auto found = arguments.is_object() ? arguments.find(key) : arguments.end();
            return found != arguments.end() && found->is_number() ? static_cast<int>(found->get<double>()) : 0;
        };
        if (OpenResource(url, error)) {
            fSources->RevealLine(number("lineNumber"), number("columnNumber"));
            fContext->RespondToBrowserCommandWithData(identifier, B_OK, "{}");
        } else if (url.empty()) fail("No address");
        else fPendingResources.push_back({identifier, url, system_time() + 3000000, number("lineNumber"), number("columnNumber")});
    } else if (!ExtensionUICommand(method, message.GetString("arguments", "{}"), identifier))
        fContext->RespondToBrowserCommandWithData(identifier, B_NOT_SUPPORTED, nullptr, "Summit's developer tools do not offer this.");
}

bool DevToolsWindow::ExtensionUICommand(const std::string& method, const std::string& argumentsJSON, uint64 identifier)
{
    using nlohmann::json;
    const auto arguments = json::parse(argumentsJSON, nullptr, false);
    if (!arguments.is_object()) return false;
    const auto text = [&](const char* key) {
        const auto found = arguments.find(key);
        return found != arguments.end() && found->is_string() ? found->get<std::string>() : std::string();
    };
    const auto id = [&](const char* key) {
        const auto found = arguments.find(key);
        return found != arguments.end() && found->is_number() ? static_cast<uint64>(found->get<double>()) : uint64(0);
    };
    const auto answer = [&](status_t status, const char* data, const char* error = nullptr) {
        fContext->RespondToBrowserCommandWithData(identifier, status, data, error);
    };
    if (method == "panels.createSidebarPane") {
        // A tab of the panel's side: the pane's text, or its page later.
        const bool sources = text("panel") == "sources";
        auto* tabs = sources ? fSources->SidebarTabs() : fElements->SidebarTabs();
        const auto title = text("title");
        auto* holder = new BGroupView(B_VERTICAL, 0);
        holder->SetName(title.c_str());
        auto* textView = new BTextView("extension-pane-text");
        textView->MakeEditable(false);
        textView->SetStylable(false);
        textView->SetFontAndColor(be_fixed_font);
        textView->SetWordWrap(false);
        auto* scroll = new BScrollView("extension-pane-scroll", textView, 0, true, true, B_NO_BORDER);
        holder->GroupLayout()->AddView(scroll, 1);
        auto* tab = new BTab();
        tabs->AddTab(holder, tab);
        tab->SetLabel(title.c_str());
        fExtensionPanes.push_back({id("pane"), title, sources, holder, scroll, textView});
        answer(B_OK, "null");
        return true;
    }
    if (method.rfind("sidebar.", 0) == 0) {
        auto* pane = FindPane(id("pane"));
        if (!pane) {
            answer(B_ERROR, nullptr, "The sidebar pane is not in these developer tools.");
            return true;
        }
        const auto show = [&](const json& value) {
            // The value as JSON text, under its root title.
            std::string shown = text("rootTitle");
            if (!shown.empty()) shown += "\n";
            shown += value.is_null() ? std::string("null") : value.dump(2, ' ', false, json::error_handler_t::replace);
            pane->text->SetText(shown.c_str());
        };
        if (method == "sidebar.setObject") {
            show(arguments.contains("object") ? arguments["object"] : json());
            answer(B_OK, "null");
        } else if (method == "sidebar.setExpression") {
            // Evaluated in the inspected page; shown when the answer comes.
            fPaneEvaluations[fSession.EvaluateForExtension(text("expression"), { })] = {identifier, pane->pane};
            pane->text->SetText(text("rootTitle").c_str());
            Sync();
        } else if (method == "sidebar.setPage") {
            // The page is made on WebKit's application thread (AddExtensionPanel).
            BMessage create(kCreateDevToolsPanelOnApp);
            create.AddMessenger("window", BMessenger(this));
            create.AddUInt64("panel", pane->pane);
            create.AddBool("pane", true);
            create.AddUInt64("command", identifier);
            if (be_app->PostMessage(&create) != B_OK) answer(B_ERROR, nullptr, "The browser is not available.");
        } else if (method == "sidebar.setHeight") {
            const float height = arguments.contains("height") && arguments["height"].is_number() ? arguments["height"].get<float>() : 0;
            pane->holder->SetExplicitMinSize(BSize(B_SIZE_UNSET, std::max(20.0f, height)));
            pane->holder->SetExplicitPreferredSize(BSize(B_SIZE_UNSET, std::max(20.0f, height)));
            answer(B_OK, "null");
        } else
            return false;
        return true;
    }
    if (method == "panels.createStatusBarButton" || method == "button.update") {
        ExtensionButton* button = nullptr;
        for (auto& entry : fExtensionButtons)
            if (entry.button == id("button")) button = &entry;
        if (!button && method == "panels.createStatusBarButton") {
            auto* message = new BMessage(kExtensionButton);
            message->AddUInt64("button", id("button"));
            auto* view = new BButton("extension-button", "•", message);
            view->SetFlat(true);
            fExtensionBar->GroupLayout()->AddView(view);
            fExtensionButtons.push_back({id("button"), id("panel"), view});
            button = &fExtensionButtons.back();
        }
        if (!button) {
            answer(B_ERROR, nullptr, "No such button.");
            return true;
        }
        if (arguments.contains("tooltipText") && arguments["tooltipText"].is_string()) {
            const auto tooltip = text("tooltipText");
            button->view->SetToolTip(tooltip.c_str());
            if (!button->icon && !tooltip.empty()) button->view->SetLabel(tooltip.substr(0, 1).c_str());
        }
        if (arguments.contains("disabled") && arguments["disabled"].is_boolean()) button->view->SetEnabled(!arguments["disabled"].get<bool>());
        if (auto icon = IconFrom(text("icon"))) {
            SetButtonIcon(button->view, icon);
            button->icon = true;
        }
        UpdateExtensionBar();
        answer(B_OK, "null");
        return true;
    }
    if (method == "panels.setOpenResourceHandler") {
        const bool set = arguments.contains("set") && arguments["set"].is_boolean() && arguments["set"].get<bool>();
        fOpenResourceHandlers = std::max(0, fOpenResourceHandlers + (set ? 1 : -1));
        answer(B_OK, "null");
        return true;
    }
    return false;
}

bool DevToolsWindow::OpenResourceInExtension(const std::string& url, const std::string& type, int line)
{
    if (!fContext || fOpenResourceHandlers <= 0 || url.empty()) return false;
    const nlohmann::json event = {{"resource", {{"url", url}, {"type", type}}}, {"lineNumber", line}, {"columnNumber", 0}};
    return fContext->DevToolsExtensionEvent(fToolsIdentifier, "open-resource", event.dump().c_str()) == B_OK;
}

bool DevToolsWindow::OpenResource(const std::string& url, std::string& error)
{
    error.clear();
    return !url.empty() && fSources->Command("sources-open", url, error) && error.empty();
}

void DevToolsWindow::ExtensionResults()
{
    if (!fContext) return;
    // Resources asked for before the Sources panel listed them.
    std::erase_if(fPendingResources, [&](const PendingResource& pending) {
        std::string error;
        if (OpenResource(pending.url, error)) {
            fSources->RevealLine(pending.line, pending.column);
            fContext->RespondToBrowserCommandWithData(pending.command, B_OK, "{}");
            return true;
        }
        if (system_time() < pending.deadline) return false;
        const nlohmann::json answer = {{"isError", true}, {"code", "E_NOTFOUND"}, {"description", error + ": " + pending.url},
            {"details", nlohmann::json::array()}};
        fContext->RespondToBrowserCommandWithData(pending.command, B_OK, answer.dump().c_str());
        return true;
    });
    // Request bodies for HAR entries' getContent().
    std::erase_if(fPendingContents, [&](const PendingContent& pending) {
        const auto* request = fSession.FindRequest(pending.serial);
        const bool waiting = request && request->bodyState == devtools::BodyState::Waiting;
        if (waiting && system_time() < pending.deadline) return false;
        nlohmann::json answer = {{"content", nullptr}, {"encoding", ""}};
        if (request && request->bodyState == devtools::BodyState::Loaded) {
            // Text as it is; anything else (images, fonts...) as base64.
            const auto& mime = request->mimeType;
            const bool text = mime.starts_with("text/") || mime.find("json") != std::string::npos || mime.find("javascript") != std::string::npos
                || mime.find("xml") != std::string::npos || mime.find("svg") != std::string::npos;
            if (text && devtools::ValidUTF8(request->body) == request->body)
                answer["content"] = request->body;
            else {
                answer["content"] = Base64(request->body);
                answer["encoding"] = "base64";
            }
        }
        fContext->RespondToBrowserCommandWithData(pending.command, B_OK, answer.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace).c_str());
        return true;
    });
    for (const auto& [serial, answer] : fSession.TakeExtensionResults()) {
        if (const auto pane = fPaneEvaluations.find(serial); pane != fPaneEvaluations.end()) {
            // setExpression: the value, or what went wrong, in the pane.
            if (auto* entry = FindPane(pane->second.second)) {
                const auto result = nlohmann::json::parse(answer, nullptr, false);
                std::string shown = entry->text->Text();
                if (!shown.empty()) shown += "\n";
                if (result.is_object() && result.contains("exceptionInfo")) {
                    const auto& information = result["exceptionInfo"];
                    shown += "Error: " + (information.contains("value") ? information["value"].dump() : information.value("description", std::string()));
                } else if (result.is_object() && result.contains("result"))
                    shown += result["result"].dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
                else
                    shown += "undefined";
                entry->text->SetText(shown.c_str());
            }
            fContext->RespondToBrowserCommandWithData(pane->second.first, B_OK, "null");
            fPaneEvaluations.erase(pane);
            continue;
        }
        const auto found = fExtensionEvaluations.find(serial);
        if (found == fExtensionEvaluations.end()) continue;
        fContext->RespondToBrowserCommandWithData(found->second, B_OK, answer.c_str());
        fExtensionEvaluations.erase(found);
    }
}

void DevToolsWindow::ExtensionPanelState(const BMessage& message)
{
    // A panel's or pane's page has loaded once: its listeners may be told it is shown.
    BMessenger view;
    if (message.FindMessenger("view", &view) != B_OK || message.GetBool("loading", true)) return;
    for (auto& panel : fExtensionPanels) {
        if (panel.loaded || view != BMessenger(panel.view)) continue;
        panel.loaded = true;
        ExtensionEvents({ });
    }
    for (auto& pane : fExtensionPanes) {
        if (pane.loaded || !pane.page || view != BMessenger(pane.page)) continue;
        pane.loaded = true;
        ExtensionSidebarState();
    }
}

void DevToolsWindow::ExtensionSidebarState()
{
    if (!fContext || fExtensionPanes.empty()) return;
    // A pane shows when its panel and its tab do (a page once it has loaded).
    const int32 panel = fTabs->Selection();
    std::set<uint64> shown;
    for (const auto& pane : fExtensionPanes) {
        if (IsHidden() || panel != (pane.sources ? kSourcesPanel : kElementsPanel) || (pane.page && !pane.loaded)) continue;
        auto* tabs = pane.sources ? fSources->SidebarTabs() : fElements->SidebarTabs();
        const int32 selected = tabs->Selection();
        if (selected >= 0 && tabs->ViewForTab(selected) == pane.holder) shown.insert(pane.pane);
    }
    for (const auto pane : fShownPanes)
        if (!shown.count(pane)) fContext->DevToolsExtensionEvent(fToolsIdentifier, "sidebar-hidden", nullptr, pane);
    for (const auto pane : shown)
        if (!fShownPanes.count(pane)) fContext->DevToolsExtensionEvent(fToolsIdentifier, "sidebar-shown", nullptr, pane);
    fShownPanes = std::move(shown);
}

void DevToolsWindow::UpdateExtensionBar()
{
    // The bar of the extension panel shown: its buttons and the search field.
    const int32 selection = fTabs->Selection() - kBuiltInPanels;
    const uint64 panel = selection >= 0 && selection < static_cast<int32>(fExtensionPanels.size()) ? fExtensionPanels[selection].panel : 0;
    for (auto& button : fExtensionButtons) {
        const bool show = button.panel == panel;
        if (show == button.shown) continue;
        button.shown = show;
        if (show) button.view->Show();
        else button.view->Hide();
    }
    const bool bar = panel != 0;
    if (bar != fExtensionBarShown) {
        fExtensionBarShown = bar;
        if (bar) fExtensionBar->Show();
        else fExtensionBar->Hide();
        if (!bar && !fSearchTold.empty()) {
            fSearchTold.clear();
            fExtensionSearch->SetText("");
        }
    }
}

void DevToolsWindow::ExtensionEvents(const devtools::Changes& changes)
{
    UpdateExtensionBar();
    if (!fContext || (fExtensionPages.empty() && fExtensionPanels.empty())) return;
    using nlohmann::json;
    // The shown panel, once its page is there (onShown hands its window).
    const int32 selection = fTabs->Selection() - kBuiltInPanels;
    uint64 shown = 0;
    if (selection >= 0 && selection < static_cast<int32>(fExtensionPanels.size()) && fExtensionPanels[selection].loaded && !IsHidden())
        shown = fExtensionPanels[selection].panel;
    if (shown != fShownExtensionPanel) {
        if (fShownExtensionPanel) fContext->DevToolsExtensionEvent(fToolsIdentifier, "panel-hidden", nullptr, fShownExtensionPanel);
        fShownExtensionPanel = shown;
        if (shown) fContext->DevToolsExtensionEvent(fToolsIdentifier, "panel-shown", nullptr, shown);
    }
    ExtensionSidebarState();
    // panels.onThemeChanged: the system's colours changed.
    if (const std::string theme = Theme(); theme != fThemeTold) {
        if (!fThemeTold.empty()) fContext->DevToolsExtensionEvent(fToolsIdentifier, "theme", json(theme).dump().c_str());
        fThemeTold = theme;
    }
    // devtools.performance: the Performance panel's recording.
    if (fSession.TimelineRecording() != fProfilingTold) {
        fProfilingTold = fSession.TimelineRecording();
        fContext->DevToolsExtensionEvent(fToolsIdentifier, fProfilingTold ? "profiling-started" : "profiling-stopped");
    }
    if (fSession.Navigations() != fNavigationsTold) {
        fNavigationsTold = fSession.Navigations();
        fRequestsTold.clear();
        fContext->DevToolsExtensionEvent(fToolsIdentifier, "navigated", json(fSession.PageURL()).dump().c_str());
    }
    if (fSession.DOM().Selected() != fSelectionTold) {
        fSelectionTold = fSession.DOM().Selected();
        if (fSelectionTold) fContext->DevToolsExtensionEvent(fToolsIdentifier, "selection-changed");
    }
    for (const auto serial : changes.requests) {
        const auto* request = fSession.FindRequest(serial);
        if (!request || request->Pending() || !fRequestsTold.insert(serial).second) continue;
        // devtools.network.onRequestFinished: the request's HAR entry (and
        // the engine tells inspectedWindow.onResourceAdded of it).
        auto archive = json::parse(NetworkPanel::Har({request}), nullptr, false);
        if (!archive.is_object() || !archive["log"]["entries"].is_array() || archive["log"]["entries"].empty()) continue;
        auto& entry = archive["log"]["entries"][0];
        entry["_resourceType"] = ResourceType(request->type);
        // For the entry's getContent() (network.getContent).
        entry["_serial"] = request->serial;
        fContext->DevToolsExtensionEvent(fToolsIdentifier, "request-finished", entry.dump(-1, ' ', false, json::error_handler_t::replace).c_str());
    }
}
}
#endif
