// Summit for GNOME: a browser window (libadwaita), the interface of one
// summit::desktop::Window of the shared browser (linux/common/Browser.h).
#pragma once

#include "common/Browser.h"
#include "common/ReplaceSession.h"

#include <adwaita.h>

namespace summit::gnome {

// The names of the desktop's font families, sorted, each once.
std::vector<std::string> FontFamilies();

class BrowserWindow final : public summit::desktop::WindowDelegate {
public:
    // A window with no tabs yet (the caller opens them on window()).
    // tor: a private window with Tor (#556).
    static BrowserWindow* create(AdwApplication*, bool isPrivate, bool tor = false);
    GtkWindow* gtkWindow() const { return GTK_WINDOW(fWindow); }
    summit::desktop::Window& window() const { return *fModel; }
    void present();
    // The window shows a web app (#75, after Browser::makeWebApp): no tabs,
    // no address field, the page's title in their place.
    void becomeWebApp();

    // WindowDelegate
    void tabInserted(summit::desktop::Tab&, size_t index) override;
    void tabRemoving(summit::desktop::Tab&) override;
    void tabSelected(summit::desktop::Tab&) override;
    void tabChanged(summit::desktop::Tab&, unsigned changes) override;
    void pageCreated(summit::desktop::Tab&) override;
    void pagePicture(summit::desktop::Tab&, const summit::desktop::Icon*) override;
    void setPagesOccluded(bool) override;
    void pageDestroying(summit::desktop::Tab&) override;
    void tabMoved(summit::desktop::Tab&, size_t index) override;
    void requestClose() override;
    void fullscreenChanged(summit::desktop::Tab&, bool fullscreen) override;
    void showPermissionPrompt(summit::desktop::PermissionPrompt&) override;
    void permissionPromptCancelled(summit::desktop::PermissionPrompt&) override;
    bool showScriptDialog(summit::desktop::Tab&, WebKitScriptDialog*) override;
    void askQuestion(const summit::UploadFolderQuestion&, std::function<void(bool)> answer) override;
    std::function<void()> askToSendFormAgain(const summit::FormResendQuestion&, std::function<void(bool)> answer) override;
    bool showFileChooser(summit::desktop::Tab&, WebKitFileChooserRequest*) override;
    bool showOptionMenu(summit::desktop::Tab&, WebKitOptionMenu*, const WebKitRectangle&) override;
    bool showContextMenu(summit::desktop::ContextMenuInfo&) override;
    bool showColorChooser(summit::desktop::Tab&, WebKitColorChooserRequest*) override;
    void authenticate(summit::desktop::Tab&, WebKitAuthenticationRequest*) override;
    void signInHidden(WebKitAuthenticationRequest*) override;
    void offerToSavePassword(const summit::desktop::PasswordSaveOffer&) override;
    void showAutoFill(const summit::desktop::AutoFillList&) override;
    void showPasskeyPrompt(const summit::desktop::PasskeyPromptFields&) override;
    void passkeyNoteChanged(uint64_t identifier, const std::string& note) override;
    void closePasskeyPrompt(uint64_t identifier) override;
    void confirmUser(const std::string& what, std::function<void(bool)> done) override;
    int passkeyPromptAccount(uint64_t identifier) override;
    void vpnChanged(const summit::desktop::VpnState&) override;
    void hideAutoFill() override;
    void offerToSaveAddress(const summit::desktop::AddressSaveOffer&) override;
    void profilesChanged() override;
    void showTorSettings() override;
    void showClearData() override;
    void roundTorSize();
    void showNewProfile();
    void focusAddressField() override;
    bool windowIsActive() const override;
    void setExtensionTheme(const desktop::ExtensionTheme&) override;
    void extensionsChanged() override;
    void extensionActionsChanged() override;
    void extensionStatus(const std::string&) override;
    void blockingNotice(const std::string&, bool closable) override;
    void blockingChange() override { updateShield(); }
    void updateAvailable(const std::string& version, const std::string& page) override;
    void showCrashReport(const char* title, const std::string& report, const std::string& form) override;
    void showExtensionPopup(const summit::desktop::Extensions::Popup&) override;
    void sidebarChanged(WebKitWebView*, const std::string& title) override;
    void containersChanged() override;
    void closeExtensionPopup(const summit::desktop::Extensions::Popup&) override;
    void resizeExtensionPopup(const summit::desktop::Extensions::Popup&, int width, int height) override;
    void showExtensionApproval(const summit::desktop::Extensions::Pending&) override;
    std::function<void()> askExtensionAccess(const std::string& heading, const std::string& text, std::function<void(bool)> answer) override;
    void showExtensions() override;
    bool showExtensionOptions(const std::string& identifier, const std::string& url) override;
    void presentWindow() override { present(); }
    bool showShareMenu(std::shared_ptr<summit::desktop::ShareRequest>) override;
    // Responsive Design Mode (#155): the tab's bar and page size.
    void responsiveChanged(summit::desktop::Tab&) override;
    void setLocked(bool locked) override
    {
        gtk_widget_set_visible(fWindow, !locked);
        if (!locked)
            present();
    }
    void setWindowState(const std::string&) override;
    void setWindowSize(double width, double height) override;
    void setFrame(const summit::desktop::WindowFrame&) override;
    bool fSettingFrame = false;
    void setKeepAbove(bool) override;
    void bookmarksChanged() override { updateToolbar(); updateBookmarksBar(); }
    void closedTabsKept() override
    {
        if (auto* action = g_action_map_lookup_action(G_ACTION_MAP(fWindow), "reopen-tab"))
            g_simple_action_set_enabled(G_SIMPLE_ACTION(action), TRUE);
    }
    void siteIconChanged(const std::string&, const summit::desktop::Icon&) override;
    void aidsChanged() override;
    void printTab(desktop::Tab&, uint64_t frame, double width, double height) override;
    // The shield panel's View Certificate (BrowserWindowShield.cpp).
    void showCertificate(desktop::Tab&);
    // Edit Bookmark… / Edit Folder… (as air/OS's BookmarkEditor).
    // added: Add to Folder… made the bookmark, and Cancel takes it away.
    void editBookmark(int64_t id, bool added = false);
    void addToFolder();
    // Translate Text… / Translate Selection (#334): text, when given, is translated at once.
    void showTranslateText(const std::string& text = { });
    void downloadsChanged() override;
    void downloadStarted() override;
    void tabPinnedChanged(summit::desktop::Tab&) override;
    void windowChromeChanged() override;
    void reportWindowState();
    void confirm(const std::string& title, const std::string& message, const std::string& accept, std::function<void(bool)> answer) override;
    void confirmWithOption(const std::string& title, const std::string& message, const std::string& accept, const std::string& option,
        std::function<void(bool, bool)> answer) override;
    void notice(const std::string&) override;
    void searchSuggestionsArrived(const std::vector<summit::Suggestion>&) override;
    void askPageWatch(summit::desktop::Tab&) override;
    void confirmChoice(const std::string& title, const std::string& text, const std::string& button, std::function<void()> yes) override;
    void actionNotice(const std::string&, std::vector<summit::desktop::WindowDelegate::NoticeAction>) override;
    void offerUndo(const std::string&, std::function<void()> undo) override;
    void offerUndoClose(const std::string&) override;
    void showLinkPreview(summit::desktop::Tab&) override;
    void closeLinkPreview(summit::desktop::Tab&) override;
    void dismissNotice(const std::string&) override;
    void showBlockElement(const summit::desktop::ElementPicker::Request&) override;
    void closeBlockElement(uint64_t session) override;
    void remoteControlChanged() override;
    // MCP clients (#648, BrowserWindowAgent.cpp): approval, and who is in
    // control of the tabs (the toolbar's badge with Stop, the tabs' dots).
    std::function<void()> askMcpClient(const std::string& client, const std::string& address,
        std::function<void(summit::mcp::Approval)> answer) override;
    // First-run setup (#647, FirstRun.cpp).
    void showFirstRun(bool first) override;
    // Website colours, Page Tweaks, media and call cards (BrowserWindowLook.cpp).
    void websiteColorChanged() override;
    void pageTweaksChanged() override;
    void mediaCardsChanged() override;
    // Compact Mode and Focus Mode (#686, BrowserWindowChrome.cpp).
    void chromeChanged() override;
    ChromeInUse chromeInUse() override;
    void spacesChanged() override;
    void liveFoldersChanged() override;
    void chooseFile(const std::string& title, bool save, const std::string& suggestedName,
        std::function<void(const std::string&)> answer, bool unrecorded = false) override;
    // The window of a model window's id, while it is open.
    static BrowserWindow* fromWindowId(uint64_t);
    // Import from Another Browser (#726, ImportWindow.cpp).
    void showImport();
    // Whether it is a file from the downloads list, which the person chose. Any
    // other drag out of Summit may be a page's.
    static bool dragsDownload(GdkDrop*);
    // A tab's row or tile is dragged (0: no more), for the pins (#1030).
    static void tabDragged(uint64_t tab);

private:
    BrowserWindow() = default;
    ~BrowserWindow() override
    {
        g_clear_weak_pointer(&fPopupFocus);
        g_clear_weak_pointer(&fMenuFocus);
    }
    void build(AdwApplication*, bool isPrivate, bool tor);
    void installActions();
    summit::desktop::Tab* selectedTab() const;
    // The tab whose tab menu is open (else the selected one).
    summit::desktop::Tab* menuTab() const;
    uint64_t fMenuTab = 0;
    summit::desktop::Tab* tabForPage(AdwTabPage*) const;
    AdwTabPage* pageForTab(const summit::desktop::Tab&) const;
    GtkWidget* tabContainer(const summit::desktop::Tab&) const;
    // The tab's page widget, in its tab page or in the tile area.
    GtkWidget* webWidget(const summit::desktop::Tab&) const;
    // Tab tiling (#336): the tile area shows the selected tab's tiling.
    void tilingChanged() override;
    void tabGroupsChanged() override;
    // Name Group… (as air/OS's): asks for the group's title.
    void nameGroup(int64_t id);
    // Groups in groups, folders of pinned tabs and their panel (#736,
    // BrowserWindowGroups.cpp).
    struct GroupPanel;
    void installGroupActions();
    void endGroups();
    GMenu* groupMenu(int64_t id);
    void fillTabGroupMenu(const summit::desktop::Tab&);
    void toggleGroup(int64_t id);
    void nameFolder(int64_t id);
    GtkWidget* sidebarRow(AdwTabPage*, GtkWidget* tab);
    GtkWidget* groupHeader(int64_t id);
    GtkWidget* folderTile(AdwTabPage*);
    void fillSidebarRow(GtkWidget* row);
    void updateSidebarRows();
    void updateSidebarRowsSoon();
    void updatePinFolders();
    void bindPinnedTiles();
    bool sidebarHas(AdwTabPage*) const;
    bool pinGridHas(AdwTabPage*) const;
    void acceptTabDrops(GtkWidget*, bool folder);
    void watchPanelAnchor(GtkWidget*, bool folder);
    void showGroupPanel(GtkWidget* anchor, int64_t id, bool folder, bool focus);
    void groupPanelLeft();
    void closeGroupPanel(bool ending = false);
    struct PanelLine {
        uint64_t id = 0;
        std::string pin, text, detail, url;
        GIcon* icon = nullptr;
        AdwTabPage* page = nullptr;
        bool shown = false;
    };
    void showPanel(GtkWidget* anchor, int64_t id, const std::string& name, const std::vector<PanelLine>&, bool folder, bool focus);
    void openFromPanel(GtkWidget* row);
    std::shared_ptr<GroupPanel> fGroupPanel;
    std::map<uint64_t, summit::desktop::Window::SidebarRow> fSidebarRows; // empty: no groups
    std::string fPinTiles; // the folders as the grid shows them
    guint fSidebarRowsSoon = 0;
    bool fUpdatingSidebar = false;
    // The profile's pins (#1030, BrowserWindowPins.cpp): the space's, in one
    // list with the tabs, and the favorites' tiles. Null without them.
    using PinRow = summit::desktop::Window::PinRow;
    using PinCommand = summit::desktop::Window::PinCommand;
    using PinMenuItem = summit::desktop::Window::PinMenuItem;
    GListStore *fPinItems = nullptr, *fFavoriteItems = nullptr;
    std::vector<PinRow> fPinRows, fFavorites;
    std::map<std::string, GtkWidget*> fPinWidgets;
    std::vector<PinMenuItem> fPinCommands; // of the menu that is open
    guint fPinsSoon = 0, fPinHover = 0, fPinScroll = 0, fKeepSoon = 0;
    bool fPinsNarrow = false; // their rows are icons alone
    bool fKeepFocus = false; // the arrow keys go through the sidebar's rows
    double fPinScrollStep = 0;
    graphene_point_t fDragPoint {}; // in the sections
    std::string fFocusPin; // gets the keyboard at its new place
    int fPlaceFrames = 0;
    GtkWidget* fPinMarked = nullptr;
    const char* fPinMark = nullptr;
    void installPins();
    void endPins();
    GListModel* sidebarModel(GListModel* tabs);
    void pinsChanged() override;
    void showPinFolder(const std::string& id) override;
    void updatePinsSoon();
    void updatePin(const summit::desktop::Tab&);
    void pinIconChanged(const std::string& url);
    GtkWidget* pinWidget(const std::string& id, bool tile);
    void fillPin(GtkWidget*);
    const PinRow* pinRowOf(const std::string& id) const;
    bool bindPin(GtkListItem*);
    void unbindPin(GtkListItem*);
    void forgetPin(GtkWidget*);
    bool bindFavorites();
    bool selectPin(gpointer item);
    GtkWidget* pinOfPage(AdwTabPage*) const;
    // For the card of a loaded pin.
    GtkWidget* pinWidgetAt(GtkWidget* container, double x, double y) const;
    summit::desktop::Tab* pinTabOf(GtkWidget*) const;
    GtkWidget* pinWidgetOf(const summit::desktop::Tab&) const;
    bool isPinOfPage(gpointer item, AdwTabPage*) const;
    void markFavorite(GtkWidget* tile, const PinRow&);
    void markPins();
    void openPin(GtkWidget*);
    void closePin(const std::string& id);
    void showPinMenu(GtkWidget*, double x, double y);
    void fillPinItems(GMenu*, const std::vector<PinMenuItem>&);
    void runPinItem(size_t index);
    bool pinKey(guint key, GdkModifierType);
    void attachPinControls(GtkWidget*, bool folder);
    void acceptPinDrops(GtkWidget* list);
    static GType pinDragType();
    summit::desktop::Tab* draggedPinTab();
    std::optional<PinCommand> pinDropAt(GtkWidget* list, double x, double y, GtkWidget** marked, const char** mark);
    void markPinDrop(GtkWidget*, const char* mark);
    void scrollForDrag(GtkWidget* list, double x, double y);
    void keepPinsPlace(const std::string& focused);
    void showPinPanel(GtkWidget* anchor, const std::string& folder);
    void askText(const std::string& title, const std::string& about, const std::string& label, const std::string& value, bool icon,
        std::function<void(BrowserWindow&, const std::string&)> done);
    // Edit Pin… (#632): the pin's name and address.
    void editPin(uint64_t tab);
    // Tab names and icons, Tidy Tabs and Undo Tab Change (#712, #723, #724;
    // BrowserWindowTabs.cpp).
    void installTabActions();
    void fillTabChangeMenus();
    void askTabName(uint64_t tab);
    // A name edited in its row, in the place of its label (#1359). done: with
    // what was typed, when it was changed.
    void editName(GtkWidget* label, const std::string& value, const std::string& own, const char* says,
        std::function<void(BrowserWindow&, const std::string&)> done);
    bool renameFocused(); // F2
    void renamePin(GtkWidget* widget);
    void renamePinSoon(const std::string& id);
    void askTabIcon(uint64_t tab);
    void undoTabs(bool redo);
    GMenu* fMuteMenu = nullptr; // Mute Site or Unmute Site (#730)
    GMenu* fTabMoveMenu = nullptr; // Move Tab to Window ▸, to Profile ▸ (#733)
    void tabChangeUndone() override;
    AdwToast* fUndoToast = nullptr;
    // Tab cards and the tab switcher (#713, #714): BrowserWindowTabCards.cpp.
    void installTabCards();
    // The widget of a tab at a place of the strip or the sidebar, its tab.
    static GtkWidget* tabWidgetAt(GtkWidget* container, double x, double y);
    summit::desktop::Tab* tabOfWidget(GtkWidget*) const;
    // Files and links dropped on the window (#734, BrowserWindowDrops.cpp).
    void installDrops();
    void installPageDrops(GtkWidget* page); // #756
    static void readPageDrop(void* read, int kind);
    size_t dropIndexAt(GtkWidget* from, double x, double y, GtkWidget** widget, const char** mark);
    void markDrop(GtkWidget*, const char* mark);
    GtkWidget* fDropMarked = nullptr;
    void showTabCard(uint64_t tab, bool focus);
    void closeTabCard(bool keepHovered);
    void updateTabCard();
    void tabHovered(GtkWidget* container, double x, double y, GdkModifierType);
    void tabCardLeft();
    void tabCardRemoved(const summit::desktop::Tab&);
    void tabCardChanged(summit::desktop::Tab&) override;
    void tabSwitcherChanged() override;
    bool switcherKey(guint keyval);
    struct CardWidgets;
    std::shared_ptr<CardWidgets> fCards;
    int fSwitcherColumns = 1;
    uint64_t fSwitcherSaid = 0;
    GMenu* fTabUndoMenu = nullptr;
    // The link preview's bar (#645): its page's site.
    void updatePreviewBar();
    GtkWidget* fPageOverlay = nullptr;
    GtkWidget* fPreview = nullptr; // the preview's scrim and card, over the page
    GtkWidget* fPreviewSite = nullptr;
    GMenu* fCleanedMenu = nullptr; // the main menu's Recently Cleaned ▸ (#633)
    GMenu* fCopyAddressMenu = nullptr; // the tab menu's Copy Address(es) (#633)
    summit::TileRect tileAreaRect() const override;
    void applyTiling();
    // A tab dragged from the strip onto the page (as air/OS): the panel shows
    // the half of a tile it would take; a drop tiles it there once the tab
    // view has the dragged page back. Whether the drag is this window's tab.
    bool showTileDrop(GtkDropTarget*, double x, double y);
    summit::desktop::Tab* draggedToPage(const GValue*);
    void applyTileDrop();
    // Tabs dragged between windows, as on air/OS: a page another window's
    // tab bar gave this one, and a tab of another window dragged over this
    // one's page (nullptr for this window's own).
    void pageAttached(AdwTabPage*, int position);
    desktop::Tab* foreignDraggedTab(const GValue*) const;
    bool dropForeignTab(const GValue*);
    GtkWidget* tileArea() const { return fTileArea; }
    void updateToolbar();
    // The bookmarks bar (as air/OS's), on its row with extensions' bookmark-bar
    // actions: the Bookmarks Bar folder's bookmarks, folders as menus and
    // a » menu with those that do not fit.
    void updateBookmarksBar();
    // Drag and drop on the bookmarks bar (as air/OS's): where a drop at x
    // (the bar's coordinates) goes, and its mark.
    struct BarDrop {
        int64_t folder = 0;
        size_t index = 0;
        GtkWidget* target = nullptr;
        const char* mark = nullptr;
    };
    BarDrop barDropAt(double x) const;
    void markBarDrop(const BarDrop*);
    void showBookmarkMenu(GtkWidget* button, const summit::BookmarkNode&, double x, double y);
    void showNewBookmarkFolder(int64_t parent);
    GtkWidget* fBookmarksRow = nullptr;
    GtkWidget* fBookmarksScroll = nullptr;
    GtkWidget* fBookmarksBox = nullptr;
    std::multimap<std::string, GtkImage*> fBookmarkImages;
    GtkWidget* fBookmarksOverflow = nullptr;
    void updateCapture();
    void updateFeed();
    void updateOnion();
    // The translate button and the notice bar over the page (#334).
    void updateTranslation();
    void showTranslateMenu();
    void updateAddress(bool force = false);
    void selectAddressFrom(int start);
    guint fSelectAddressAgain = 0;
    std::string fSelectedAddress;
    int fSelectedAddressFrom = 0;
    // The address field's key button (#487): the saved accounts of the page's
    // login form, and their menu.
    void updatePasswords();
    void showPasswordMenu();
    void updateTabPage(summit::desktop::Tab&);
    std::string updateSuggestions(bool complete);
    bool removeSuggestionRow(GtkListBoxRow*);
    void suggestionGone(const std::string& said);
    bool showSuggestionMenu(GtkListBoxRow*);
    void hideSuggestions();
    bool addressHasFocus() const;
    bool escapeAddress();
    void activateAddress();
    // Live folders in the vertical tabs (#737, LiveFolders.cpp).
    GtkWidget* buildLiveFolders();
    void editLiveFolder(const std::string& id); // empty: a new one
    GtkWidget* fLiveFolders = nullptr;
    // Tabs of other devices and Send to Device (#725, DeviceTabs.cpp).
    void installDeviceActions();
    void appendSendToDevice(GMenu*, const std::string& url, const std::string& title);
    void showDeviceTabs();
    GMenu* fSendTabMenu = nullptr;
    GMenu* fSendPageMenu = nullptr;
    // What a narrow window's header bar has no room for: the page's feeds and
    // .onion address, and the VPN's menu.
    GMenu *fPageOffersMenu = nullptr, *fVpnMenu = nullptr;
    // Searching one site and a page's own engine (#721, SearchEngines.cpp).
    GtkWidget* buildSiteChip();
    void showSiteSearch();
    bool enterSiteSearch(const std::string& text);
    void leaveSiteSearch();
    // Tab and Backspace in the address field: true when that was theirs.
    bool siteSearchKey(guint key, GdkModifierType);
    void setAddressText(const std::string&);
    void addSearchEngine();
    GtkWidget* fSiteChip = nullptr;
    // The command palette (#631): a registry id's action ("win.reader"),
    // whether this window has it, its keys, and running it.
    std::string commandAction(std::string_view id) const;
    // Small windows, and what gestures and mouse buttons run (#716, #717,
    // BrowserWindowLinks.cpp).
    void installLinkActions();
    // BrowserWindowPageTools.cpp (#719, #720, #739).
    void installPageTools();
    void updatePageTools();
    void selectionSearch(const summit::selectionsearch::Selection*) override;
    void updateSmallWindow();
    GtkWidget* fMainWindowButton = nullptr;
    GtkWidget* fMainWindowSpaces = nullptr;
    GtkWidget* fKeepAboveButton = nullptr; // X11 only (#841)
    bool hasCommand(std::string_view id) const;
    std::string commandShortcut(std::string_view id) const;
    void runCommand(const std::string& id, const std::string& typed);
    bool plusKey(GdkEvent* event);
    void showFindBar(bool show);
    void useForFind(const std::string& text);
    // Find and Replace in the page's fields (#710, BrowserWindowReplace.cpp).
    GtkWidget* buildReplaceBar();
    void showReplaceBar(bool show);
    void find(bool forward, bool again);
    void findAgain(bool forward);
    GtkWidget* showMenu(GtkWidget* parent, GMenuModel*, double x, double y);
    void closed();
    // Extensions (BrowserWindowExtensions.cpp).
    void installExtensionActions();
    void fillExtensionsList();
    void closeExtensionOptions();
    void toast(const std::string&, int seconds = 4);
    // The Back or Forward button's list of pages (button: fBack or fForward).
    void showHistoryList(GtkWidget* button);
    // The shield (BrowserWindowShield.cpp, #483).
    GtkWidget* buildShieldButton();
    // The VPN button (#333) and its menu, made each time it opens.
    GtkWidget* buildVpnButton();
    GtkWidget* buildVpnMenu();
    GtkWidget* fVpn = nullptr; // GtkMenuButton
    GtkWidget* buildShieldPanel();
    void updateShield();
    // Downloads (BrowserWindowDownloads.cpp).
    GtkWidget* buildDownloadsButton();
    void fillDownloads();
    void showDownloads();
    // The list closes by itself just now and gives the focus back.
    bool downloadsClosing() const;

    // BrowserWindowLook.cpp: the paintbrush (#637) and its panel, the
    // toolbar's media button and the sidebar's cards (#646).
    void installLookActions();
    GtkWidget* buildTweaksButton();
    GtkWidget* buildTweaksPanel();
    void refreshTweaksPanel();
    GtkWidget* buildMediaButton();
    void showMediaControls();
    GtkWidget* fTweaks = nullptr; // GtkMenuButton
    uint64_t fTweaksTab = 0;
    GtkWidget* fMediaButton = nullptr; // GtkMenuButton
    GtkWidget* fMediaCards = nullptr; // GtkBox at the sidebar's foot
    // The extension's theme, which website colours (#643) are put into.
    desktop::ExtensionTheme fExtensionTheme;
    GtkCssProvider* fThemeProvider = nullptr;
    // Compact Mode and Focus Mode (BrowserWindowChrome.cpp).
    void installChrome();
    // Spaces (#685, BrowserWindowSpaces.cpp): the pages of the other spaces'
    // tabs wait in a view that is not shown (syncStrip); the marks at the
    // sidebar's foot, View › Spaces, a space's menu and the name dialog.
    void installSpaces();
    void installSpaceActions();
    AdwTabView* viewOfPage(AdwTabPage*) const;
    int stripPosition(const summit::desktop::Tab&) const;
    void syncStrip();
    void fillSpaceFoot();
    void showSpaceMenu(GtkWidget* mark, const std::string& id, bool list);
    void appendSpaceChoices(GMenu*);
    void fillSpaceMenu(GMenu*, const std::string& id);
    void fillSpacesMenu();
    void fillTabSpaceMenu(const summit::desktop::Tab&);
    void editSpace(const std::string& id, bool fresh, uint64_t moving = 0);
    void editSpaceTheme(const std::string& id); // SpaceThemes.cpp
    GtkWidget* fParkedView = nullptr; // AdwTabView
    GtkWidget* fSpaceFoot = nullptr;
    GtkWidget* fSpaceMarks = nullptr;
    // A drag over a mark (#1360), which shows its space after a while.
    void acceptSpaceDrops(GtkWidget* mark);
    void askSpace(); // Move Tab to Space, as a command
    void hoverSpace(const std::string& id);
    std::string fHoveredSpace, fSpaceShape;
    guint fSpaceHover = 0;
    GMenu* fSpacesMenu = nullptr; // the View menu's section with Spaces ▸
    bool fSyncingStrip = false;
    ChromeInUse chromeExtent() const;
    bool focusInChrome() const;
    void placeSidebar();
    void focusPage() override;
    void copyPicture(const std::string& png) override;
    void copyText(const std::string& text) override;
    void withChrome(std::function<void()>);
    void openExtensionPopup(const summit::desktop::Extensions::Popup&);
    bool chromeKey(guint keyval, GdkModifierType);
    // Whether the page with the focus gets this press before Summit's command
    // (common/PageKeys.h); the caller forwards it.
    bool offerKey(GtkWidget* focus, GdkEvent*, guint keyval, GdkModifierType);
    GtkWidget* fRevealStrip = nullptr; // Focus Mode's line at the top
    GtkWidget* fMenuButton = nullptr; // GtkMenuButton: the main menu
    bool focusInMenuButton() const;
    static void LeaveMenuButton(gpointer id); // the window's id
    bool fChromePressed = false; // a button pressed in the chrome is down
    // The bars go while the page is scrolled down (#732): the page has the
    // window's height meanwhile, and is moved with them.
    void slideBars();
    GtkWidget* fSlidePane = nullptr;
    bool fBarsSliding = false; // from when they start to go until they are back
    int fBarsHeight = 0;
    guint fBarsBack = 0;
    int fChromeWanted = 0; // withChrome's waits
    uint64_t fPopupSerial = 0; // the extension popup asked for last
    GtkWidget* fWindow = nullptr; // AdwApplicationWindow
    summit::desktop::Window* fModel = nullptr;
    GtkWidget* fToolbarView = nullptr;
    GtkWidget* fActionOverlay = nullptr;
    GtkWidget* fTabView = nullptr; // AdwTabView
    GtkWidget* fTileArea = nullptr; // SummitTileArea over it while tiles show
    GMenu* fPinMenu = nullptr;
    GMenu* fTileWithSection = nullptr; // the tab menu's Tile with ▸, while there are other tabs
    GMenu* fGroupMenu = nullptr; // the tab menu's Add Tab to Group ▸
    GMenu* fBookmarksMenu = nullptr; // the main menu's Bookmarks ▸, filled as it opens
    GMenu* fReadingMenu = nullptr; // in Bookmarks ▸, filled as it opens
    GMenu* fContainersMenu = nullptr; // the main menu's New Container Tab ▸ (#528)
    GMenu* fSidebarMenu = nullptr; // the main menu's Sidebar ▸ (#389), filled as it opens
    // The extension sidebar beside the pages (#389): the paned, the sidebar's
    // box (title row and page), its title and its page's widget.
    GtkWidget* fSidebarPaned = nullptr;
    GtkWidget* fSidebarBox = nullptr;
    GtkWidget* fSidebarTitle = nullptr;
    GtkWidget* fSidebarPage = nullptr;
    WebKitWebView* fSidebarView = nullptr;
    void fillMainMenus();
    // The menus' layout (BrowserWindowMenus.cpp).
    GtkWidget* buildMainMenu();
    GMenu* buildTabMenu();
    GtkWidget* buildZoomRow();
    void updateZoomRow();
    GtkWidget* fZoomButton = nullptr; // the zoom row's percentage
    AdwToast* fZoomToast = nullptr; // weak: the zoom message on screen
    void updateCrashNote(summit::desktop::Tab&);
    AdwToast* fCrashToast = nullptr; // weak: "This page stopped working", for the selected tab
    GMenu* fMergeSection = nullptr; // the tab menu's All Tabs › Merge All Windows
    GMenu* fGroupSection = nullptr; // the tab menu's group items, for a grouped tab
    GtkWidget* fTileDropPanel = nullptr; // "Drop to tile", over the page
    GtkWidget* fContainerChip = nullptr; // the selected tab's container (#528)
    uint64_t fTileDropTab = 0, fTileDropAnchor = 0; // a drop to apply
    summit::TileSide fTileDropSide = summit::TileSide::Right;
    void updateTabLayout();
    void revealSelectedTab();
    // A list of more than 200 rows: those in view have their widgets.
    void followTabListSoon();
    void followTabList();
    bool fTabListSoon = false, fRevealAgain = false;
    int fTabListTries = 0, fRevealTries = 0;
    std::string fRevealedSpace; // the sidebar scrolled to its tab
    std::vector<double> tabListHeights() const;
    void showTabListAround(guint row, const std::vector<double>& ends);
    GtkWidget* fTabBar = nullptr;
    // The top row (as Firefox's and Chrome's): the tab strip beside the
    // window's buttons, over the toolbar, which takes the buttons back while
    // there is no strip (vertical tabs, pop-ups, web apps).
    GtkWidget* fTitleBar = nullptr; // GtkWindowHandle: controls, tabs, controls
    GtkWidget* fToolbar = nullptr; // AdwHeaderBar: back, address, menu
    GtkWidget* fNewTabButton = nullptr; // first in fTabActions
    // The vertical-tab sidebar: a fixed header (the sidebar
    // toggle, New Tab and the extensions' tab-strip actions, List All Tabs),
    // then, scrolling together, the pinned tabs as a grid of icon tiles, the
    // bookmarks bar's items (when the bar is on) and the other tabs' list.
    GtkWidget* fTabSidebar = nullptr; // the paned's start child (shrinkable)
    GtkWidget* fTabColumn = nullptr; // header and sections
    GtkWidget* fTabHeader = nullptr;
    // The address field in that sidebar (#1036): two rows above the header
    // that take the toolbar's parts, whose other buttons go into the header.
    GtkWidget *fSideBar = nullptr, *fSideAddress = nullptr;
    GtkWidget *fNavigation = nullptr, *fAddressArea = nullptr, *fToolbarEnd = nullptr;
    bool fAddressAside = false;
    // A move while the field has the focus: its text and selection stay.
    bool fMovingAddress = false;
    int fMovedFrom = 0, fMovedTo = 0;
    void placeAddress();
    void refocusAddress();
    void limitTabPane();
    GtkWidget* fTabHeaderSpace = nullptr;
    GtkWidget* fAllTabsButton = nullptr; // GtkMenuButton: List All Tabs
    GtkWidget* fTabSections = nullptr; // GtkScrolledWindow
    GtkWidget* fPinnedGrid = nullptr; // GtkFlowBox
    GtkWidget* fSidebarBookmarks = nullptr; // GtkBox of bookmark rows
    GtkWidget* fSidebarDivider = nullptr;
    GtkWidget* fTabList = nullptr; // GtkListView: the tabs that are not pinned
    GtkSelectionModel* fTabSelection = nullptr; // over the unpinned pages
    GtkFilter* fPinnedFilter = nullptr;
    GtkFilter* fUnpinnedFilter = nullptr;
    GtkWidget* fTabPanes = nullptr;
    GtkWidget* fCollapseTabs = nullptr; // the header's sidebar toggle
    // The expanded sidebar's width (Profile::verticalTabsWidth, else 220),
    // and the inner edge's drag: dragged narrower than kCollapseTabWidth it
    // collapses, a collapsed one dragged wider expands.
    int fExpandedTabWidth = 220;
    bool fSettingTabWidth = false;
    bool fTabWidthDragged = false;
    bool fTabPanePressed = false; // a button held in the panes (the edge's drag)
    bool fSyncingTabSelection = false;
    void tabPanePositionChanged();
    void showSidebarMenu(double x, double y); // on an empty place
    GMenu* readerMenu(); // how Reader's articles look (#1366)
    void updateReaderActions();
    void tabPaneDragEnded();
    void syncTabSelection();
    GtkWidget* sidebarBookmark(const summit::BookmarkNode&, bool collapsed);
    // A bookmarks bar button's middle click (a new tab), menu and drag.
    void attachBookmarkControls(GtkWidget* button, int64_t id);
    void fillAllTabsMenu();
    GtkWidget* fBack = nullptr;
    GtkWidget* fForward = nullptr;
    GtkWidget* fReload = nullptr;
    GtkWidget* fAddress = nullptr; // GtkEntry
    GtkWidget* fBookmark = nullptr;
    GtkWidget* fReader = nullptr; // GtkToggleButton: Reader view
    GtkWidget* fCapture = nullptr; // GtkMenuButton: the camera, microphone or screen in use (#439)
    GtkWidget* fFeed = nullptr; // GtkButton: the page's feeds (#335)
    GtkWidget* fOnion = nullptr; // GtkButton: the site's .onion address (#556)
    GtkWidget* fOffTheRecord = nullptr; // GtkMenuButton: the tab's off-the-record visit (#345)
    GMenu* fOtrSection = nullptr; // the tab menu's Reload Off the Record / End Off-the-Record Visit
    GtkWidget* fTranslate = nullptr; // GtkToggleButton: translate the page (#334)
    GtkWidget* fNotice = nullptr; // GtkActionBar: the translation's line over the page
    GtkWidget* fNoticeLabel = nullptr;
    GtkWidget* fNoticeButtons = nullptr; // GtkBox
    std::vector<std::pair<std::string, std::string>> fNoticeShown; // its buttons: label, command
    // actionNotice's bar (Safe Mode, website rules): its buttons' actions.
    GtkWidget* fActionNotice = nullptr; // GtkActionBar
    GtkWidget* fActionNoticeLabel = nullptr;
    GtkWidget* fActionNoticeButtons = nullptr; // GtkBox
    std::vector<summit::desktop::WindowDelegate::NoticeAction> fNoticeActions;
    void closeActionNotice();
    // The New Tab button's secondary-click menu (#634).
    void showNewTabMenu(GtkWidget* anchor, double x, double y);
    // The tab menu's Reopen in ▸ and Always Open This Site in ▸ (#634, #635).
    GMenu* fContainerSection = nullptr;
    void fillTabContainerMenus(const summit::desktop::Tab&);
    // AutoFill's list under a field (#149): a popover over the tab's page,
    // which keeps the keyboard; the list's serial.
    GtkWidget* fAutoFill = nullptr;
    GtkWidget* fAutoFillRows = nullptr;
    uint64_t fAutoFillSerial = 0;
    bool autoFillKey(guint keyval);
    // Browser profiles (#157): the window's profile, and the main menu's
    // list of profiles.
    GtkWidget* fProfileLabel = nullptr;
    GMenu* fProfilesMenu = nullptr;
    GtkWidget* fRemoteControl = nullptr; // GtkImage over the address field (#488)
    // An MCP client in control of the selected tab (#648): Stop ends its
    // session; the tabs it controls (their dots).
    GtkWidget* fStopAgent = nullptr;
    std::string fAgentSession;
    std::map<uint64_t, std::string> fControlledTabs;
    GtkWidget* fBlockElement = nullptr; // AdwAlertDialog: Block Element's rule (#320)
    uint64_t fBlockSession = 0;
    GtkWidget* fAppTitle = nullptr; // AdwWindowTitle: a web app's window (#75)
    GtkWidget* fSuggestions = nullptr; // GtkPopover
    GtkWidget* fSuggestionList = nullptr; // GtkListBox
    GtkWidget* fStatus = nullptr; // link under the pointer
    GtkWidget* fFindBar = nullptr; // GtkSearchBar
    GtkWidget* fFindEntry = nullptr;
    std::string fFindQuietly; // set without looking for it yet
    summit::desktop::ReplaceSession fReplace;
    GtkWidget* fSelectionSearch = nullptr; // the button at selected text
    std::string fSelectionText;
    GtkWidget* fReplaceBar = nullptr;
    GtkWidget* fReplaceFind = nullptr;
    GtkWidget* fReplaceWith = nullptr;
    GtkWidget* fReplaceCase = nullptr;
    GtkWidget* fReplaceWords = nullptr;
    GtkWidget* fReplaceStatus = nullptr;
    GtkWidget* fFindCount = nullptr;
    GtkWidget* fBlockingBanner = nullptr; // AdwBanner: blockingNotice()
    summit::desktop::PermissionPrompt* fPrompt = nullptr;
    // The passkey prompt (AdwAlertDialog), its request and what it shows.
    GtkWidget* fPasskeyDialog = nullptr;
    GtkWidget* fPasskeyNote = nullptr;
    summit::desktop::PasskeyPromptFields fPasskeyFields;
    bool fRemovingTabPage = false;
    // A tab of this window was dropped on a page area (a tiling, or another
    // window's page): the tab bar's drag ends without a new window.
    bool fPageAreaDrop = false;
    // Another window's tab was dropped on this one's page: it goes at the end.
    bool fPageDropTarget = false;
    bool fEditingAddress = false;
    guint fSelectAddress = 0; // the address field's selection after it got the focus, to come
    bool fSettingAddress = false;
    bool fFullscreenPage = false;
    std::string fTypedAddress;
    int fLateSearchPlace = 0;
    GtkWidget* fTabActions = nullptr;
    GtkWidget* fBookmarkActions = nullptr;
    GtkWidget* fMenuActions = nullptr;
    GtkWidget* fActionMenuButton = nullptr;
    // The header bar in a narrow window (BrowserWindowChrome.cpp): buttons for
    // what the main menu has too give way, those with 1 before those with 2,
    // and the extensions' icons go into their menu.
    struct Slot { GtkWidget *box, *button; int gives; };
    std::vector<Slot> fSlots;
    int fNarrow = 0;
    GtkWidget* fRevealed = nullptr;
    GtkWidget* headerSlot(GtkWidget* button, int gives);
    void applySlots();
    void setNarrow(int narrow);
    // The vertical tabs' sidebar as icons only: set so, or for want of room.
    bool sidebarCollapsed() const;
    int narrow() const { return fAddressAside ? 2 : fNarrow; }
    void addBreakpoints();
    // Runs show once the button is there, to open its menu; hideRevealed when
    // that closed.
    void revealSlot(GtkWidget* button, std::function<void()> show);
    void hideRevealed(GtkWidget* button);
    GtkWidget* fActionButtons = nullptr; // GtkBox: the extensions' actions
    GtkWidget* fPopup = nullptr; // GtkPopover: an action's popup
    GtkWidget* fPopupFocus = nullptr; // weak: what had the keys before it
    GtkWidget* fMenuFocus = nullptr; // weak: what had the keys before the main menu
    bool fPopupLeft = false; // closed by a click beside it
    GtkWidget* fExtensionsDialog = nullptr; // AdwDialog
    GtkWidget* fExtensionsStack = nullptr;
    GtkWidget* fOptionsCard = nullptr;
    std::string fOptionsIdentifier, fOptionsURL;
    GtkWidget* fExtensionsPage = nullptr; // AdwPreferencesPage
    GtkWidget* fExtensionsGroup = nullptr; // AdwPreferencesGroup
    GtkWidget* fExtensionsBanner = nullptr; // AdwBanner: the last extension status
    GtkWidget* fShield = nullptr; // GtkMenuButton
    GtkWidget* fShieldIcon = nullptr;
    GtkWidget* fShieldCount = nullptr;
    GtkWidget* fDownloadsButton = nullptr; // GtkMenuButton
    GtkWidget* fDownloadsList = nullptr; // GtkListBox in its popover
    // The share menu's request while it is open (summit#145).
    std::shared_ptr<summit::desktop::ShareRequest> fShare;
};

// The extensions' items of a context menu, added to menu.
void AppendExtensionMenus(GMenu* menu, const std::vector<summit::desktop::Extensions::ExtensionMenu>&);

// A dot of a colour ("#rrggbb"): a container's or a tab group's mark.
GdkTexture* ContainerDot(const std::string& code, bool ring = false);
// The menu, middle click and drag of a widget that stands for a tab (its
// "page" data).
void AttachTabControls(GtkWidget*, AdwTabView*);
// A tab's menu, and any other, at a place of a widget.
void PopUpTabMenu(GtkWidget*, AdwTabView*, AdwTabPage*, double x, double y);
void PopUpMenu(GtkWidget*, GMenu*, double x, double y);
// A tab's icon, grey and faded, or with the mark of something unread.
GdkTexture* IconTexture(const summit::desktop::Icon&);
GdkTexture* TabIconTexture(const summit::desktop::Icon&, bool faded, bool unread);
summit::desktop::Icon DrawTabIcon(const std::string& text);
// The entry for an icon and the choices below it.
GtkWidget* IconChoice(GtkWidget* entry);
// The GTK action of a command of the registry (core/Commands.h), "" for
// none: "win.new-tab" for "new-tab".
std::string_view CommandAction(std::string_view id);
// Preferences › Shortcuts (#642, Shortcuts.cpp): the profile's keys on the
// application's accelerators (the defaults, main.cpp's, where the user
// changed nothing), and the page.
void ApplyShortcuts(GtkApplication*);
void AddShortcutsPage(AdwDialog*);
// The row of a command on that page (its button "summit-record" records keys),
// shown whatever was searched for there; null for none.
GtkWidget* ShortcutRow(GtkWidget* page, std::string_view command);
// Its group of the extensions' commands (#952, ExtensionKeys.cpp), and a key
// press as such a command's keys.
void AddExtensionKeys(AdwPreferencesPage*);
std::optional<summit::ExtensionShortcutKeys> ExtensionKeys(guint keyval, guint keycode, GdkModifierType state);
// "Ctrl+Shift+T" for a registry shortcut ("Mod+Shift+T").
std::string ShortcutLabel(std::string_view shortcut);
// First-run setup (#647, FirstRun.cpp) over parent.
// WindowDelegate::confirm's question, over the window parent.
void ConfirmOver(GtkWidget* parent, const std::string& title, const std::string& message, const std::string& accept,
    std::function<void(bool)> answer);
void ShowFirstRun(GtkWindow* parent, summit::desktop::Window* window, bool first);

// Shows a dialog whose field has the focus.
void PresentWithField(AdwDialog* dialog, GtkWidget* parent, GtkWidget* field);

} // namespace summit::gnome
