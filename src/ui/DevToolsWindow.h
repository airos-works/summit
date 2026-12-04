#pragma once
#if SUMMIT_MODERN_WEBKIT
#include "DevToolsPanels.h"
#include "core/DevTools.h"
#include <Messenger.h>
#include <Window.h>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

class BBitmap;
class BGroupView;
class BMessageRunner;
class BScrollView;
class BTextControl;
class BTextView;
class BTabView;
class BButton;
class BWebKitContext;
class BWebKitInspectorSession;
class BWebKitView;

namespace summit {
// View › Developer Tools: a tab's page's DOM and styles, what it requests
// from the network and writes to its console, and its storage. One window
// for each tab that has asked for one; it records from the moment it opens
// (and shows the console messages the page kept from before).
// docs/developer-tools.md describes it.
//
// The window owns the model (devtools::Session) and gives it the engine's
// protocol messages on its own thread, so a busy page's log costs the browser
// window nothing.
class DevToolsWindow final : public BWindow, private DevToolsHost {
public:
    // owner hears kDeveloperToolsClosed ("tab") when the window closes.
    // context: the inspected tab's, for extensions' devtools pages.
    DevToolsWindow(BMessenger owner, int64 tab, const std::string& pageTitle, BRect browserFrame,
        std::shared_ptr<BWebKitContext> context = nullptr);
    ~DevToolsWindow() override;
    // Extensions' developer tools (docs/webextensions-devtools.md): the
    // window's identifier in the engine's DEVTOOLS commands, and its theme
    // ("light" or "dark", from the system's colours).
    uint64 ToolsIdentifier() const { return fToolsIdentifier; }
    static const char* Theme();
    // On the application thread with this window locked
    // (kCreateDevToolsPanelOnApp: "panel", "title", "command", "icon" the
    // tab's icon's bytes, "pane" for a sidebar pane's page): the page of a
    // panel an extension created, in a tab of its own, or of a sidebar
    // pane (setPage); answers the browser command.
    void AddExtensionPanel(const BMessage& message);
    // Before Show(): the connection to the tab's page, whose messages are
    // announced to this window, and the page's target ("page-N") if it is
    // known, which the engine tells only the page's first connection.
    void SetInspector(std::shared_ptr<BWebKitInspectorSession> inspector, const std::string& pageTarget = { });
    void MessageReceived(BMessage* message) override;
    bool QuitRequested() override;
    // Whether new tools open docked: as the last ones were left.
    static bool DockedByDefault();
    // 0 under the page, 1 beside it.
    static int32 DockSideByDefault();

private:
    // Docked under the browser's page (kDeveloperToolsDock), or a window of
    // its own again.
    void Dock(const BMessage& place);
    void Undock();
    void UpdateDockButtons(int32 side);
    void Sync() override;
    void DispatchMessage(BMessage* message, BHandler* handler) override;
    // Tells the panels which one is shown, when that changed.
    void PanelShown();
    void Drain();
    void Trace(const devtools::Changes& changes);
    void Command(const BMessage& message, BMessage& reply);
    std::string StateJSON();
    // An extension devtools page's DEVTOOLS browser command.
    void ExtensionCommand(const BMessage& message);
    // Tells extensions what changed: panels shown, navigations, finished
    // requests, the Elements selection; answers their evaluations.
    void ExtensionEvents(const devtools::Changes& changes);
    void ExtensionResults();
    void ExtensionPanelState(const BMessage& message);
    // Sidebar panes shown or hidden (their panel and their tab), the bar of
    // the shown extension panel (its buttons and the search field).
    void ExtensionSidebarState();
    void UpdateExtensionBar();
    // Answers an extension's sidebar, button and handler commands; false
    // for other methods.
    bool ExtensionUICommand(const std::string& method, const std::string& arguments, uint64 identifier);
    // A resource the tools would open (a style sheet), for an extension's
    // open-resource handler: true when one has it.
    bool OpenResourceInExtension(const std::string& url, const std::string& type, int line);
    std::shared_ptr<BWebKitContext> fContext;
    uint64 fToolsIdentifier;
    struct ExtensionPage {
        BWebKitView* view;
        std::string extension;
    };
    std::vector<ExtensionPage> fExtensionPages;
    // Tabs after the built-in panels, in order.
    struct ExtensionPanel {
        uint64 panel;
        std::string title;
        BWebKitView* view;
        bool loaded = false;
    };
    std::vector<ExtensionPanel> fExtensionPanels;
    // Extensions' sidebar panes: tabs of the Elements panel's side or the
    // Sources panel's; an object or expression's value as text, or a page.
    struct ExtensionPane {
        uint64 pane;
        std::string title;
        bool sources;
        BGroupView* holder;
        BScrollView* textScroll;
        BTextView* text;
        BWebKitView* page = nullptr;
        bool loaded = false;
    };
    std::vector<ExtensionPane> fExtensionPanes;
    ExtensionPane* FindPane(uint64 pane);
    std::set<uint64> fShownPanes;
    // Extension panels' status bar buttons, shown while their panel is.
    struct ExtensionButton {
        uint64 button;
        uint64 panel;
        BButton* view;
        bool shown = true;
        bool icon = false;
    };
    std::vector<ExtensionButton> fExtensionButtons;
    BGroupView* fExtensionBar;
    BTextControl* fExtensionSearch;
    bool fExtensionBarShown = true;
    std::string fSearchTold;
    // Sidebar panes' expressions being evaluated: the session's serial, the
    // command's identifier and the pane.
    std::map<uint64_t, std::pair<uint64, uint64>> fPaneEvaluations;
    // Extensions with an open-resource handler (panels.setOpenResourceHandler).
    int fOpenResourceHandlers = 0;
    std::string fThemeTold;
    bool fProfilingTold = false;
    BView* fExtensionPageHolder;
    // The panel extensions were told is shown (0: none).
    uint64 fShownExtensionPanel = 0;
    // Evaluations for extensions: the session's serial, the command's identifier.
    std::map<uint64_t, uint64> fExtensionEvaluations;
    uint64_t fNavigationsTold = 0;
    // panels.openResource before the Sources panel has listed the page's
    // scripts (the debugger starts when it is first shown): tried again as
    // scripts arrive, for a few seconds.
    struct PendingResource {
        uint64 command;
        std::string url;
        bigtime_t deadline;
        int line = 0;
        int column = 0;
    };
    std::vector<PendingResource> fPendingResources;
    // network.getContent while the body is read from the page.
    struct PendingContent {
        uint64 command;
        uint64_t serial;
        bigtime_t deadline;
    };
    std::vector<PendingContent> fPendingContents;
    bool OpenResource(const std::string& url, std::string& error);
    int fSelectionTold = 0;
    std::set<uint64_t> fRequestsTold;
    BMessenger fOwner;
    int64 fTab;
    devtools::Session fSession;
    std::shared_ptr<BWebKitInspectorSession> fInspector;
    std::unique_ptr<BMessageRunner> fPulse;
    BTabView* fTabs;
    ElementsPanel* fElements;
    NetworkPanel* fNetwork;
    ConsolePanel* fConsole;
    StoragePanel* fStorage;
    SourcesPanel* fSources;
    PerformancePanel* fPerformance;
    int32 fShownPanel = -1;
    BButton* fDockButton;
    BButton* fDockRightButton;
    BButton* fUndockButton;
    BButton* fResponsiveButton;
    bool fDocked = false;
    BWindow* fDockOwner = nullptr;
    BRect fUndockedFrame;
    bool fSyncing = false;
    bool fOverflowShown = false;
    // SUMMIT_DEVTOOLS_TRACE=1: requests and messages also go to standard error.
    bool fTrace = false;
    // SUMMIT_DEVTOOLS_TRACE=2: every protocol message received as well.
    bool fTraceProtocol = false;
    size_t fTracedEntries = 0;
};
}
#endif
