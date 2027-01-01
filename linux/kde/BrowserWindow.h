// Summit for KDE: a browser window (Qt 6 widgets), the interface of one
// summit::desktop::Window of the shared browser (linux/common/Browser.h).
#pragma once

#include "common/Browser.h"
#include "common/ReplaceSession.h"

#include <QComboBox>
#include <QDeadlineTimer>
#include <QHash>
#include <QMainWindow>
#include <QPointer>

class QUrl;
class QVariantAnimation;
class QAction;
class QCheckBox;
class QDialog;
class QFrame;
class QFormLayout;
class QGroupBox;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QTabBar;
class QMenu;
class QScrollArea;
class QVBoxLayout;
class QMessageBox;
class QPlainTextEdit;
class QMimeData;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QSplitter;
class QFormLayout;

class QToolBar;
class QTimer;
class QToolButton;

namespace summit::kde {

// The names of the desktop's font families as CSS takes them, sorted, each once.
std::vector<std::string> FontFamilies();

class ThemeTabBar;
class GroupButton;
class SettingsPages;

// The profile's settings (main.cpp), and their privacy, site permission,
// network and update parts (Preferences.cpp).
// page: a Preferences page by an air/OS section id (desktop::preferencesPage, #631), or
// "setting:<id>", one setting of core/SettingsIndex (#740).
void showPreferences(QWidget* parent, const std::string& page = {});
// Search in Preferences (#727, PreferencesSearch.cpp): the field above the
// pages (SettingsPages.h), which it puts into the layout.
// Gives the list of the settings found, for the order of Tab.
QWidget* addPreferencesSearch(QDialog*, QVBoxLayout*, SettingsPages*);
// One of core/SettingsIndex's settings, in view and marked (#740).
void showSetting(SettingsPages*, const std::string& id);
// Preferences › General (#721, #722, SearchEngines.cpp): the engine menus and
// "Return goes to an open tab first" in the form; the user's own engines.
QGroupBox* addSearchEngineRows(QWidget* dialog, QFormLayout* browsing);
// air/OS's vault::RunWhenAllowed (#421): a finger first where fprintd knows
// one ("Touch the fingerprint reader to WHAT."), then done(allowed).
void RunWhenAllowed(QWidget* anchor, const std::string& what, std::function<void(bool allowed)> done);
QWidget* protectionPreferences(QWidget* parent);
// Its switches for notices and widgets, and Filter lists (#939, FilterLists.cpp).
void addFilterListRows(QFormLayout*);
// Forgetting sites, those that are kept and those with data (#952, SiteDataPreferences.cpp).
void addSiteDataRows(QFormLayout*);
// Translation's rules and language packs (LanguagePreferences.cpp).
void addTranslationRows(QFormLayout*);
QWidget* sitePermissionsPage(QWidget* parent);
// Starting (#728), the questions before closing (#729), the defaults for
// every site (#730) and Memory Saver (#735): StartPreferences.cpp.
void addStartRows(QFormLayout*, QWidget* parent);
// The wheel scrolls pages and dialogs with controls, and changes none it goes
// over that was not clicked or tabbed to (#695, #1325). For all of Summit, also
// for controls that a page makes later.
void keepControlsFromWheel();
QGroupBox* closingGroup(QWidget* parent);
QGroupBox* downloadsGroup(QWidget* parent); // (#954)
// Links and Mouse (#715, #717; LinkPreferences.cpp, MousePreferences.cpp).
QGroupBox* linksGroup(QWidget* parent);
QGroupBox* mouseGroup(QWidget* parent);
QGroupBox* siteDefaultsGroup(QWidget* parent);
void addMemorySaverRow(QFormLayout*, QWidget* parent);
// Which dictionary "Check spelling while typing" uses (#952, PagePreferences.cpp); it works while its box is ticked.
void addSpellingLanguageRow(QFormLayout*, QCheckBox* spelling);
// The page's tools (#719, #720, #739; PagePreferences.cpp).
void addPageToolRows(QWidget* parent, QFormLayout*);
void addLookRows(QWidget* parent, QFormLayout*);
QWidget* syncPage(QWidget* parent);
QWidget* networkPage(QWidget* parent);
// Preferences › Containers (#634, #635, ContainerPreferences.cpp).
QWidget* containersPage(QWidget* parent);
QCheckBox* updateCheckBox(QWidget* parent);
QCheckBox* crashReportBox(QWidget* parent); // (#956)
QCheckBox* developerModeBox(QWidget* parent);
QCheckBox* automationBox(QWidget* parent);
// Preferences › General › Web Apps: the installed apps, each removable (#75).
QGroupBox* webAppsGroup(QWidget* parent);
// Preferences › General › Translation: the language pages go to, and whether
// they are offered (#334).
QGroupBox* translationGroup(QWidget* parent);
// Since Last Visit (docs/since-last-visit.md).
QGroupBox* sinceLastVisitGroup(QWidget* parent);
QGroupBox* watchedPagesGroup(QWidget* parent);
// Preferences › General › Energy (#626, #640): Energy Saver's mode, unloading
// unused tabs, sites kept awake and busy-tab warnings (Preferences.cpp).
QGroupBox* energyGroup(QWidget* parent);
// Tools › Task Manager (#640, TaskManagerWindow.cpp): Summit's processes
// with their CPU and memory, as air/OS's; one for all windows.
void showTaskManager(QWidget* parent);
// WindowDelegate::confirm's question, over the window parent.
void confirmOver(QWidget* parent, const std::string& title, const std::string& message, const std::string& accept,
    std::function<void(bool)> answer);
// Preferences › General › Debugging Tools: the built-in MCP server (Mcp.h).
QGroupBox* mcpGroup(QWidget* parent);
// Preferences › Privacy › AutoFill: addresses and form history (#149).
QGroupBox* passwordsGroup(QWidget* parent);
QGroupBox* autoFillGroup(QWidget* parent);
// Preferences › Privacy › Tor (#556).
QGroupBox* torGroup(QWidget* parent);
// The requests Summit makes by itself (#417), as air/OS's Privacy lists them.
QGroupBox* ownConnectionsGroup(QWidget* parent);
// Preferences › General › Profiles: open or delete one (#157).
QGroupBox* profilesGroup(QWidget* parent);
void showClearDataDialog(QWidget* parent);
// Preferences › Shortcuts (#642, Shortcuts.cpp), and the conversions
// between the registry's keys ("Mod+Shift+T") and Qt's.
QWidget* shortcutsPage(QWidget* parent);
// Whether that page has a row for the command, and going to it.
bool hasShortcutRow(std::string_view id);
void showShortcutRow(QWidget* pages, std::string_view id);
// The keys of extensions' commands (#952, ExtensionKeys.cpp), and a key press
// as such a command's keys.
void openExtensionKeys(QWidget* parent);
std::optional<summit::ExtensionShortcutKeys> ExtensionKeys(const QKeyEvent&);
QKeySequence ShortcutSequence(std::string_view shortcut);
std::string SequenceShortcut(const QKeySequence&);
// First-run setup (#647, FirstRun.cpp) over parent.
void showFirstRun(QWidget* parent, summit::desktop::Window* window, bool first);

// The palette's faded text on a plain background, no more faded than can be
// read.
QColor FadedText(const QPalette&, const QColor& background);
// The vertical tabs' sidebar: tinted with the space's colour (#685), or with
// its theme (#1035, SpaceThemes.cpp).
class TabSidebar final : public QWidget {
public:
    using QWidget::QWidget;
    void setTint(const QColor&);
    void setTheme(const std::optional<summit::SpaceTheme>&);
    // The colour of a faded text, a sleeping tab's title: as the palette's
    // disabled text, but readable (#1252). And when it is another one.
    QColor fadedText() const;
    std::function<void()> fadedChanged;
    // A theme shows: what is grey by itself is in the text's colour then.
    bool themed() const { return !m_paint.stops.empty(); }

protected:
    void paintEvent(QPaintEvent*) override;
    bool event(QEvent*) override;

private:
    void refresh();
    QColor background() const; // without a theme
    QColor m_tint;
    std::optional<summit::SpaceTheme> m_theme;
    summit::ThemePaint m_paint;
    QColor m_faded;
};

class BrowserWindow final : public QMainWindow, public summit::desktop::WindowDelegate {
    Q_OBJECT
public:
    // Import from Another Browser (#726, ImportWindow.cpp).
    void showImport();
    // tor: a private window with Tor (#556).
    explicit BrowserWindow(bool isPrivate, bool tor = false);
    // The window shows a web app (#75, after Browser::makeWebApp): no tabs,
    // no address field.
    void becomeWebApp();
    ~BrowserWindow() override;
    summit::desktop::Window* windowIfOpen() const { return m_model; }
    summit::desktop::Window& window() const { return *m_model; }

    void restoreTabs(const summit::WindowSession&);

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
    void presentWindow() override;
    void setLocked(bool locked) override;
    bool showShareMenu(std::shared_ptr<summit::desktop::ShareRequest>) override;
    // Responsive Design Mode (#155): the tab's bar and page size.
    void responsiveChanged(summit::desktop::Tab&) override;
    void setWindowState(const std::string&) override;
    // Qt's own, which the delegate's would hide.
    using QMainWindow::setWindowState;
    void setWindowSize(double width, double height) override;
    void setFrame(const summit::desktop::WindowFrame&) override;
    void setKeepAbove(bool) override;
    // Transient for front (null: for none). Before it is shown: Qt tells the
    // window manager then.
    static void stayOver(QWidget* window, BrowserWindow* front);
    void bookmarksChanged() override { updateToolbar(); updateBookmarksBar(); }
    void closedTabsKept() override
    {
        if (m_reopenTab)
            m_reopenTab->setEnabled(true);
    }
    void siteIconChanged(const std::string&, const summit::desktop::Icon&) override;
    void printTab(summit::desktop::Tab&, uint64_t frame, double width, double height) override;
    // The shield panel's View Certificate (BrowserWindowShield.cpp).
    void showCertificate(summit::desktop::Tab&);
    // Edit Bookmark… / Edit Folder… (as air/OS's BookmarkEditor).
    // added: Add to Folder… made the bookmark, and Cancel takes it away.
    void editBookmark(int64_t id, bool added = false);
    void addToFolder();
    // Translate Text… / Translate Selection (#334): text, when given, is translated at once.
    void showTranslateText(const QString& text = { });
    void tabGroupsChanged() override;
    // Name Group… (as air/OS's): asks for the group's title.
    void nameGroup(int64_t id);
    // Groups in groups, folders of pinned tabs and their panel (#736,
    // BrowserWindowGroups.cpp).
    void installGroups(QTabBar*);
    void nameFolder(int64_t id);
    void fillGroupMenu(QMenu*, int64_t id);
    void addTabGroupMenus(QMenu&, const summit::desktop::Tab&);
    int tabHeaders(int index) const; // the height of the headers above a row
    int tabIndent(int index) const;
    int groupHeaderHeight() const;
    bool tabRowShown(uint64_t tab) const;
    bool sidebarHas(const summit::desktop::Tab&) const;
    QRect tabRow(int index) const;
    void updateSidebarRows();
    void updateSidebarRowsSoon();
    void placeGroupHeaders();
    GroupButton* groupHeader(int64_t id);
    bool inFolderTile(const summit::desktop::Tab&) const;
    void updateFolderTiles();
    void updateFolderTile(int64_t id);
    void updateFolderTileOf(const summit::desktop::Tab&);
    void updatePinFolders();
    QToolButton* folderTileAt(const summit::desktop::Tab&) const;
    bool hasFolderTiles() const;
    void groupHovered(bool over, GroupButton* anchor = nullptr);
    void showGroupPanel(GroupButton* anchor, bool focus);
    // A panel that lists tabs, or pins (#1030), beside the sidebar.
    struct PanelLine {
        uint64_t tab = 0;
        std::string pin;
        QString text, url;
        QIcon icon;
        bool shown = false;
    };
    void showPanel(QToolButton* anchor, const QString& title, const std::vector<PanelLine>&, bool focus);
    void closeGroupPanel();
    struct GroupWidgets;
    GroupWidgets* m_groups = nullptr;
    std::map<uint64_t, summit::desktop::Window::SidebarRow> m_sidebarRows; // empty: no groups
    std::string m_pinFolders; // the folders as the grid shows them
    bool m_updatingRows = false;
    void aidsChanged() override
    {
        for (const auto& [action, aid] : m_aidActions)
            action->setChecked(summit::desktop::Browser::shared().aid(static_cast<summit::desktop::Browser::Aid>(aid)));
    }
    void downloadsChanged() override;
    void downloadStarted() override;
    void tabPinnedChanged(summit::desktop::Tab& tab) override;
    void windowChromeChanged() override;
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
    // Edit Pin… (#632): the pin's name and address.
    void editPin(uint64_t tab);
    // Tab names and icons, Tidy Tabs and Undo Tab Change (#712, #723, #724;
    // BrowserWindowTabs.cpp).
    void addTabEditMenu(QMenu*);
    void addTabNameMenu(QMenu&, uint64_t tab);
    void addTabUndoMenu(QMenu&);
    void askTabName(uint64_t tab);
    void askTabIcon(uint64_t tab);
    std::optional<std::string> askIcon(const QString& title, const std::string& now, const QString& none, const QString& useOwn);
    void tidyTabs();
    void undoTabs(bool redo);
    bool draggingTab() const override;
    void tabChangeUndone() override;
    // Tab cards and the tab switcher (#713, #714): BrowserWindowTabCards.cpp.
    void installTabCards(QTabBar*);
    // Files and links dropped on the window (#734, BrowserWindowDrops.cpp).
    void installDrops(QTabBar*);
    size_t dropIndexAt(QPoint point, QRect* mark);
    void markDrop(const QRect& place);
    bool openableDrag(QDropEvent*, QPoint point);
    bool openDrop(QDropEvent*, QPoint point);
    // Whether it is a file from the downloads list, which the person chose. Any
    // other drag out of Summit may be a page's.
    static bool dragsDownload(const QDropEvent*);
    bool dragOverPage(QDropEvent*, QPoint point);
    void dragLeaveEvent(QDragLeaveEvent*) override;
    QWidget* m_dropMark = nullptr;
    QTabBar* m_dropStrip = nullptr; // m_tabBar
    void watchTabTile(QWidget* tile, uint64_t tab);
    void showTabCard(uint64_t tab, bool focus);
    void closeTabCard(bool keepHovered);
    void updateTabCard();
    void tabCardRemoved(const summit::desktop::Tab&);
    void tabCardChanged(summit::desktop::Tab&) override;
    void tabSwitcherChanged() override;
    bool switcherKey(int key);
    struct CardWidgets;
    CardWidgets* m_cards = nullptr;
    void addTabMoveMenu(QMenu&, uint64_t id);
    void mergeWindows();
    QAction* m_mergeWindows = nullptr;
    void addMuteSite(QMenu&, uint64_t id); // Mute Site or Unmute Site (#730)
    void toggleMuteSite(uint64_t id);
    QAction* m_muteSite = nullptr;
    QAction* m_undoTabs = nullptr;
    QAction* m_redoTabs = nullptr;
    // The link preview (#645): its card over the pages, and its bar.
    void layoutPreview();
    void updatePreviewBar();
    QWidget* m_preview = nullptr;
    QLabel* m_previewSite = nullptr;
    QWidget* m_previewPage = nullptr;
    void dismissNotice(const std::string&) override;
    void showBlockElement(const summit::desktop::ElementPicker::Request&) override;
    void closeBlockElement(uint64_t session) override;
    void remoteControlChanged() override;
    // MCP clients (#648, BrowserWindowAgent.cpp): approval, and who is in
    // control of the tabs (the toolbar's badge with Stop, the tabs' colour).
    std::function<void()> askMcpClient(const std::string& client, const std::string& address,
        std::function<void(summit::mcp::Approval)> answer) override;
    // First-run setup (#647, FirstRun.cpp).
    void showFirstRun(bool first) override;
    // Preferences › Shortcuts (#642): the profile's keys on the actions.
    void shortcutsChanged() override;
    // Whether a command of the registry has an action here (Preferences ›
    // Shortcuts lists those).
    // Whether the page gets this press first; the caller lets it through.
    bool offerKey(const QKeyEvent&);
    void runShiftedEqual(const std::string& command) { runCommandById(command); } // see ExtensionShortcutFilter
    bool hasShortcutCommand(std::string_view id) const { return shortcutAction(id); }
    // Website colours, Page Tweaks, media and call cards (BrowserWindowLook.cpp).
    void websiteColorChanged() override;
    void pageTweaksChanged() override;
    void mediaCardsChanged() override;
    void chromeChanged() override;
    ChromeInUse chromeInUse() override;
    void spacesChanged() override;
    void liveFoldersChanged() override;
    void profilesChanged() override;
    void showTorSettings() override;
    void showClearData() override;
    // Tab tiling (#336): the tile area shows the selected tab's tiling.
    void tilingChanged() override;
    summit::TileRect tileAreaRect() const override;
    void applyTiling();
    void tileWithMessage(const std::string& error);
    void showAutoFill(const summit::desktop::AutoFillList&) override;
    void showPasskeyPrompt(const summit::desktop::PasskeyPromptFields&) override;
    void passkeyNoteChanged(uint64_t identifier, const std::string& note) override;
    void closePasskeyPrompt(uint64_t identifier) override;
    void confirmUser(const std::string& what, std::function<void(bool)> done) override;
    int passkeyPromptAccount(uint64_t identifier) override;
    void vpnChanged(const summit::desktop::VpnState&) override;
    void hideAutoFill() override;
    void offerToSaveAddress(const summit::desktop::AddressSaveOffer&) override;
    void chooseFile(const std::string& title, bool save, const std::string& suggestedName,
        std::function<void(const std::string&)> answer, bool unrecorded = false) override;

protected:
    void closeEvent(QCloseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void showEvent(QShowEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void moveEvent(QMoveEvent*) override;
    // The normal size and place (#916): kept once a drag of the person's ends.
    void frameStep(int& steps);
    void frameSettled();
    QTimer* m_frameTimer = nullptr;
    int m_sizeSteps = 0, m_moveSteps = 0;
    void roundTorSize();
    bool m_torSized = false;
    void reportCoverage();
    bool m_wasExposed = false;
    void changeEvent(QEvent*) override;
    bool eventFilter(QObject*, QEvent*) override;
    // A tab dragged from the strip onto the page (as air/OS): this window's
    // tab named by the drag, and the page's drag events (true when handled).
    summit::desktop::Tab* draggedTab(const QMimeData*) const;
    bool tileDropEvent(QEvent*);
    // Tabs dragged between windows (as air/OS): a tab of any window of this
    // kind named by the drag, and its drop anywhere on this window (on the
    // strip: where it was dropped; elsewhere: at the end).
    summit::desktop::Tab* anyDraggedTab(const QMimeData*) const;
    void dragEnterEvent(QDragEnterEvent*) override;
    void dragMoveEvent(QDragMoveEvent*) override;
    void dropEvent(QDropEvent*) override;
    // Drag and drop on the bookmarks bar (as air/OS's): a button dragged
    // from it (pressed at m_barPress), and drops on it, marked by m_barMark.
    bool barDragEvent(QObject*, QEvent*);
    bool barDropEvent(QEvent*);
    struct BarDrop {
        int64_t folder = 0;
        size_t index = 0;
        QRect mark;
    };
    BarDrop barDropAt(QPoint) const;
    QPoint m_barPress;
    QWidget* m_barMark = nullptr;

private:
    void buildActions();
    void buildMenus();
    summit::desktop::Tab* selectedTab() const;
    summit::desktop::Tab* tabAt(int index) const;
    int indexOf(const summit::desktop::Tab&) const;
    QWidget* container(const summit::desktop::Tab&) const;
    class WebViewWidget* pageWidget(const summit::desktop::Tab&) const;
    void updateToolbar();
    // The bookmarks bar (as air/OS's): a toolbar under the navigation one with
    // the Bookmarks Bar folder's bookmarks, folders as menus; Qt's » has
    // those that do not fit.
    void updateBookmarksBar();
    QToolBar* m_bookmarksBar = nullptr;
    std::multimap<std::string, QAction*> m_bookmarkIcons;
    QAction* m_bookmarksBarToggle = nullptr;
    QAction* m_showMenuBar = nullptr;
    QAction* m_verticalTabs = nullptr;
    QAction* m_collapseTabs = nullptr;
    QToolButton* m_collapseButton = nullptr; // the sidebar header's toggle
    // The vertical tabs' sidebar: a fixed header (the toggle;
    // New Tab, the extensions' tab-strip actions and List All Tabs at its
    // end), then, scrolling together, the pinned tabs as a grid of icon
    // tiles, the bookmarks bar's items (when the bar is on), a divider and
    // the other tabs (m_tabBar, its pinned tabs hidden). Its inner edge
    // (m_tabEdge) sizes, collapses and expands it.
    class TabSidebar* m_tabSidebar = nullptr;
    QWidget* m_tabHeader = nullptr;
    // The address field in that sidebar (#1036, placeAddress): above its
    // header the toolbar, with what has its place in the menus taken out, and
    // the main menu's button; under them the shield, the chips and the field.
    QWidget *m_sideBar = nullptr, *m_sideAddress = nullptr;
    QToolButton* m_menuButton = nullptr;
    QAction *m_menuAction = nullptr, *m_shieldAction = nullptr;
    QList<QAction*> m_toolbarActions; // all of the toolbar's, in their order
    bool m_addressAside = false, m_movingAddress = false;
    void placeAddress();
    QAction* m_insecure = nullptr; // the field's open padlock there
    void updateInsecure();
    int tabSidebarWidth() const;
    int tabScrollBarWidth() const; // what the sidebar's takes, 0 without one
    void tabScrollBarChanged();
    QScrollArea* m_tabScroll = nullptr;
    QVBoxLayout* m_tabSections = nullptr;
    QWidget* m_pinnedGrid = nullptr;
    QListWidget* m_sidebarBookmarks = nullptr;
    QFrame* m_sidebarDivider = nullptr;
    QWidget* m_tabEdge = nullptr;
    QToolButton* m_newTabButton = nullptr;
    QToolButton* m_allTabsButton = nullptr; // List All Tabs
    std::multimap<std::string, QListWidgetItem*> m_sidebarBookmarkIcons;
    std::map<uint64_t, QToolButton*> m_pinnedTiles; // by tab id
    QPoint m_tilePress; // a tile's press, for its drag
    int m_expandedTabWidth = 220;
    bool m_tabWidthDragged = false;
    void updatePinnedTiles(); // the grid, made again
    // The profile's pins (#1030, BrowserWindowPins.cpp): favorites in the grid,
    // the space's in a tree above the tabs. Null without them.
    struct PinWidgets;
    struct PinWidgetsDeleter {
        void operator()(PinWidgets*) const;
    };
    std::unique_ptr<PinWidgets, PinWidgetsDeleter> m_pins;
    bool m_keepFocus = false; // the keyboard goes through the sidebar's rows
    QTabBar* tabStrip() const;
    void installPins(QWidget* sections);
    bool pinsShown() const;
    bool isPinTree(const QObject* viewport) const;
    QWidget* pinTreeView() const;
    uint64_t loadedPinAt(QPoint) const; // for its card
    QRect pinRowRect(const summit::desktop::Tab&) const;
    void pinsChanged() override;
    void updatePinsSoon();
    void updatePin(const summit::desktop::Tab&);
    void pinIconChanged(const std::string& url);
    const summit::desktop::Window::PinRow* pinRowOf(const std::string& id) const;
    void fillPin(const summit::desktop::Window::PinRow&);
    void makeFavoriteTiles();
    std::vector<QToolButton*> favoriteTiles() const;
    void revealPin(const std::string& id);
    bool stepTabRow(bool down, bool fromPins);
    void openPin(const std::string& id);
    void closePin(const std::string& id);
    void showPinMenu(const std::string& id, const QPoint& global);
    void fillPinMenu(QMenu*, const std::vector<summit::desktop::Window::PinMenuItem>&);
    void runPinItem(const summit::desktop::Window::PinMenuItem&);
    void showPinPanel(QToolButton* anchor, const std::string& folder);
    bool pinTileEvent(QObject*, QEvent*);
    bool pinDropEvent(QObject*, QEvent*);
    static std::string draggedPin(const QMimeData*);
    void showPinFolder(const std::string& id) override;
    QMenu* m_mainWindowSpaces = nullptr;
    QActionGroup* m_sidebarSides = nullptr;
    void askSpace(); // Move Tab to Space, as a command
    void renamePin(const std::string& id);
    // A name edited in its row (#1359): a field at place() in a widget. done:
    // with what was typed, when it was changed.
    void editName(QWidget* in, std::function<QRect()> place, const std::string& value, const std::string& own, const QString& says,
        std::function<void(const std::string&)> done);
    void endName(bool keep);
    void placeNameSoon();
    struct NameEdit;
    struct NameEditDeleter { void operator()(NameEdit*) const; };
    std::unique_ptr<NameEdit, NameEditDeleter> m_name;
    summit::desktop::Tab* draggedPinTab(const QMimeData*);
    std::optional<summit::desktop::Window::PinCommand> pinDropAt(QWidget* over, QPoint point, const std::string& pin, const summit::desktop::Tab*, bool show);
    void markPinDrop(const QRect& line, const std::string& into);
    void updatePinnedTile(summit::desktop::Tab&);
    QIcon standInIcon(const QSize&, bool faded) const;
    void layoutPinnedTiles();
    bool pinnedTileEvent(QObject*, QEvent*);
    void fillSidebarBookmarks();
    void sidebarBookmarkActivated(QListWidgetItem*, bool newTab);
    void fillAllTabsMenu(QMenu*);
    void revealSelectedTab();
    void setTabSidebarWidth(int width);
public:
    // The sidebar edge's drag (SidebarEdge): the width under the pointer, and its end.
    void tabEdgeDragged(int width);
    void tabEdgeReleased();
private:
    // The menu of a tab (its row, or its tile) at a point on the screen.
    void showTabMenu(summit::desktop::Tab*, const QPoint& global);
    // The tab menu's Reopen in ▸ and Always Open This Site in ▸ (#634, #635).
    void addTabContainerMenus(QMenu&, summit::desktop::Tab&);
    // The New Tab button's secondary-click menu (#634).
    void showNewTabMenu(const QPoint& global);
    // A bookmarks bar item's menu (a separator's, a folder's, a bookmark's or
    // the bar's own for id 0) at a point on the screen.
    void showBookmarkMenu(int64_t id, const QPoint& global);
    void updateCapture();
    void updateFeed();
    void updateOnion();
    // The translate button and the line over the page (#334).
    void updateTranslation();
    void showTranslateMenu();
    void updateAddress(bool force = false);
    // The address field's key button (#487): the saved accounts of the page's
    // login form, and their menu.
    void updatePasswords();
    void showPasswordMenu();
    void updateTabLayout(bool reveal = true);
    void updateTabLayoutSoon();
    void addCloseButton(int index, uint64_t tab);
    std::string m_revealedSpace; // the sidebar scrolled to its tab
    QDeadlineTimer m_revealing; // the rows may still get their places
    void updateTab(summit::desktop::Tab&);
    std::string updateSuggestions(const QString& text, bool complete);
    void fillReaderMenu(QMenu*); // how its articles look (#1366)
    void removeSuggestionRow(const QListWidgetItem&);
    void showSuggestionMenu(const QListWidgetItem&, const QPoint& place);
    void acceptSuggestion();
    void hideSuggestions();
    void placeSuggestions();
    // Live folders in the vertical tabs (#737, LiveFolders.cpp).
    QWidget* buildLiveFolders(QWidget* parent);
    void editLiveFolder(const std::string& id); // empty: a new one
    QWidget* m_liveFolders = nullptr;
    bool m_fillingLiveFolders = false;
    // Tabs of other devices and Send to Device (#725, DeviceTabs.cpp).
    void showDeviceTabs();
    void addSendToDevice(QMenu&, const std::string& url, const std::string& title);
    // Searching one site and a page's own engine (#721, SearchEngines.cpp).
    void showSiteSearch();
    bool enterSiteSearch(const std::string& text);
    void leaveSiteSearch();
    // Tab and Backspace in the address field: true when that was theirs.
    bool siteSearchKey(QKeyEvent*);
    void addSearchEngine();
    QLabel* m_siteChip = nullptr;
    QAction* m_siteChipAction = nullptr;
    void activateAddress();
    // The command palette (#631): the action that runs a registry id (a
    // menu's, found by its text), and running it.
    // Copy Link with Highlight (#644): the selection's link, to the clipboard.
    void copyLinkWithHighlight();
    QAction* commandAction(std::string_view id) const;
    QHash<QString, QAction*> menuActions() const;
    // Small windows, and what gestures and mouse buttons run (#716, #717,
    // BrowserWindowLinks.cpp).
    void installLinkCommands();
    void updateSmallWindow();
    void runCommandById(const std::string& id);
    std::map<std::string, QAction*, std::less<>> m_commands; // those no menu has
    const QHash<QString, QAction*>* m_menuActions = nullptr; // menuActions(), while many commands are looked up
    QAction* m_mainWindow = nullptr;
    QAction* m_keepAbove = nullptr; // X11 only (#841)
    QAction* m_smallWindow = nullptr;
    void runCommand(const std::string& id, const std::string& typed);
    void find(bool forward, bool again);
    void findAgain(bool forward);
    bool m_findQuietly = false; // Use Selection for Find, with the bar closed
    // Force Paste (#638): the clipboard's text into the page's field as typing.
    void forcePaste();
    void showFindBar(bool show);
    void useForFind(const std::string& text);
    // Find and Replace in the page's fields (#710, BrowserWindowReplace.cpp).
    QWidget* buildReplaceBar(QWidget* parent);
    // BrowserWindowPageTools.cpp (#719, #720, #739).
    void installPageTools(QMenu* view, QMenu* site);
    void addCaptures(QMenu* file);
    void selectionSearch(const summit::selectionsearch::Selection*) override;
    void showReplaceBar(bool show);
    void openInNewWindow(const QString& url);
    // Extensions (BrowserWindowExtensions.cpp).
    void fillExtensionsList();
    void closeExtensionOptions();
    void showNotice(const QString&);
    void showStatus(const QString& text, int milliseconds); // over the page's lower corner
    // A notice with an Undo link (Window::undoClose).
    void showUndoNotice(const QString&, std::function<void()> undo = {}); // by default undoClose
    std::function<void()> m_noticeUndo;
    // The shield (BrowserWindowShield.cpp, #483).
    void buildShieldButton();
    // The VPN button (#333); its menu is made each time it opens.
    void fillVpnMenu();
    QToolButton* m_vpnButton = nullptr;
    QAction* m_vpnAction = nullptr;
    void updateShield();
    void showShieldPanel();
    // Downloads (BrowserWindowDownloads.cpp).
    void showDownloads(bool byItself = false); // byItself: a download started
    void fillDownloads();
    void openDownload(uint64_t id);
    void dragDownload(uint64_t id);
    // BrowserWindowLook.cpp: the paintbrush (#637) and its panel, the
    // toolbar's media button and the sidebar's cards (#646).
    void buildTweaksButton();
    void showTweaksPanel();
    void refreshTweaksPanel();
    void buildMediaButton();
    void showMediaControls();
    QWidget* newMediaCard(const summit::desktop::MediaCard&);
    void updateMediaCard(QWidget*, const summit::desktop::MediaCard&);
    QToolButton* m_tweaksButton = nullptr;
    uint64_t m_tweaksTab = 0;
    QPointer<QFrame> m_tweaksPanel;
    QPointer<QListWidget> m_tweaksHidden;
    QPointer<QPushButton> m_tweaksEdit;
    QToolButton* m_mediaButton = nullptr;
    QAction* m_mediaAction = nullptr;
    QWidget* m_mediaCards = nullptr; // at the sidebar's foot
    // The extension's theme, which website colours (#643) are put into.
    desktop::ExtensionTheme m_extensionTheme;
    // The toolbar's and the selected tab's one-colour icons in the text colour
    // of a coloured toolbar (#695); invalid: the desktop's own.
    void tintIcons();
    QColor m_toolbarInk, m_tabInk;
    // Spaces (#685, BrowserWindowSpaces.cpp): the marks at the sidebar's
    // foot, View › Spaces, a space's menu and the name dialog.
    void installSpaces();
    bool spaceSwipeEvent(QObject*, QEvent*);
    void showStripTabs();
    void fillSpaceFoot();
    void addSpaceChoices(QMenu*);
    void showSpaceList(const QPoint& where);
    void fillSpaceMenu(QMenu*, const std::string& id);
    void fillSpacesMenu();
    void spacesMenuOpens();
    void addTabSpaceMenu(QMenu&, const summit::desktop::Tab&);
    void editSpace(const std::string& id, bool fresh, uint64_t moving = 0);
    void editSpaceTheme(const std::string& id); // SpaceThemes.cpp
    QWidget* m_spaceFoot = nullptr;
    QWidget* m_spaceMarks = nullptr;
    std::string m_spaceShape; // what the marks were last made for
    QMenu* m_spacesMenu = nullptr;
    QAction* m_nextSpace = nullptr;
    QAction* m_previousSpace = nullptr;
    // Compact Mode and Focus Mode (#686, BrowserWindowChrome.cpp).
    void installChrome();
    void chromePointerEvent(QEvent*);
    ChromeInUse chromeExtent() const;
    bool focusInChrome() const;
    bool bookmarksBarWanted() const;
    bool menuBarWanted() const;
    void showChromeParts();
    void focusPage() override;
    void copyPicture(const std::string& png) override;
    void copyText(const std::string& text) override;
    void withChrome(std::function<void()>);
    void openExtensionPopup(const summit::desktop::Extensions::Popup&);
    QAction* m_compactMode = nullptr;
    QAction* m_focusMode = nullptr;
    QWidget* m_revealStrip = nullptr; // Focus Mode's line at the top
    QPointer<QObject> m_chromeWindow; // whose events chromePointerEvent sees
    bool m_chromePressed = false; // a button pressed in the chrome is down
    // The bars go while the page is scrolled down (#732).
    void slideBars();
    QVariantAnimation* m_barsSlide = nullptr;
    QLabel* m_barsPicture = nullptr; // of the bars, while they slide
    bool m_barsAim = false; // where they go: away
    bool m_barsAway = false; // hidden, or still a picture
    int m_barsHeight = 0;
    int m_chromeWanted = 0; // withChrome's waits
    uint64_t m_popupSerial = 0; // the extension popup asked for last

    summit::desktop::Window* m_model = nullptr;
    QToolBar* m_toolbar = nullptr;
    ThemeTabBar* m_tabBar = nullptr;
    QStackedWidget* m_stack = nullptr;
    // The extension sidebar left of the pages (#389): the splitter, the
    // sidebar (title row and page), its title, its page's widget and view.
    QHBoxLayout* m_pageRow = nullptr;
    QSplitter* m_sidebarSplitter = nullptr;
    QWidget* m_sidebar = nullptr;
    bool m_fullscreenPage = false;
    QLabel* m_sidebarTitle = nullptr;
    QWidget* m_sidebarPage = nullptr;
    WebKitWebView* m_sidebarView = nullptr;
    class TileArea* m_tiles = nullptr; // a page of m_stack while tiles show
    QLineEdit* m_address = nullptr;
    QAction* m_addressAction = nullptr; // the address field's place in the toolbar
    QWidget* m_tabRow = nullptr; // the tabs, New Tab and the tab actions
    QWidget* m_tabRowEnd = nullptr; // room after the tabs (ThemeTabBar::setEnd)
    QAction* m_newTabAction = nullptr; // File › New Tab
    QMenu* m_containersMenu = nullptr; // File › New Container Tab (#528)
    QAction* m_installApp = nullptr; // File › Install as App… (#75)
    QAction* m_openInBrowser = nullptr; // File › Open in Summit (a web app's window)
    QProgressBar* m_progress = nullptr;
    QListWidget* m_suggestions = nullptr;
    QLabel* m_status = nullptr;
    QTimer* m_messageTimer = nullptr; // runs while m_message shows
    QString m_message;
    void updateStatus();
    QLabel* m_tileDrop = nullptr; // "Drop to tile", over the page
    QLabel* m_containerChip = nullptr; // the selected tab's container (#528)
    QAction* m_containerChipAction = nullptr;
    QWidget* m_findBar = nullptr;
    QLineEdit* m_findEntry = nullptr;
    summit::desktop::ReplaceSession m_replace;
    class SelectionSearchButton* m_selectionSearch = nullptr;
    QWidget* m_replaceBar = nullptr;
    QLineEdit* m_replaceFind = nullptr;
    QLineEdit* m_replaceWith = nullptr;
    QLabel* m_findCount = nullptr;
    QAction* m_back = nullptr;
    std::vector<std::pair<QAction*, int>> m_aidActions;
    QAction* m_forward = nullptr;
    QAction* m_reload = nullptr;
    QAction* m_reloadKeys = nullptr; // its keys, which never stop (#812)
    QAction* m_bookmark = nullptr;
    QAction* m_reader = nullptr; // Reader view
    QAction* m_viewSource = nullptr;
    QAction* m_reopenTab = nullptr; // File › Reopen Closed Tab
    QAction* m_addReadingList = nullptr; // Bookmarks › Add to Reading List
    QAction* m_hardened = nullptr; // View › Hardened Mode for This Site (#456)
    QAction* m_passwords = nullptr; // the address field's key (#487)
    bool m_updatingTabs = false;
    bool m_tabLayoutDue = false; // after a saved window is open again
    qulonglong m_pressedTab = 0; // under the pointer when a drag may have begun
    bool m_editingAddress = false;
    bool m_pageFocused = false; // the first page was given the keyboard
    bool m_settingAddress = false;
    QString m_typed;
    int m_lateSearchPlace = 0;
    summit::desktop::PermissionPrompt* m_prompt = nullptr;
    QPointer<QMessageBox> m_promptBox;
    // The passkey prompt, its request and what it shows.
    QPointer<class QDialog> m_passkeyDialog;
    QPointer<QLabel> m_passkeyNote;
    QPointer<QComboBox> m_passkeyAccounts;
    summit::desktop::PasskeyPromptFields m_passkeyFields;
    QWidget* m_tabActions = nullptr;
    QWidget* m_bookmarkActions = nullptr;
    QToolButton* m_actionMenuButton = nullptr;
    QAction* m_actionMenu = nullptr;
    QWidget* m_actionBar = nullptr; // the extensions' actions
    QLabel* m_notice = nullptr; // messages about extensions, over the page
    QLabel* m_blockingNotice = nullptr; // blockingNotice()
    QFrame* m_blockingBar = nullptr;
    QPushButton* m_blockingClose = nullptr;
    QTimer* m_noticeTimer = nullptr;
    QPointer<QWidget> m_popup; // an action's popup
    QWidget* m_popupClosing = nullptr; // the popup this window closes (not the person)
    QPointer<class QDialog> m_extensionsDialog;
    QPointer<QWidget> m_optionsCard;
    std::string m_optionsIdentifier, m_optionsURL;
    QListWidget* m_extensionsList = nullptr;
    QToolButton* m_shield = nullptr; // the shield (#483)
    QPointer<QLabel> m_shieldSummary; // the open panel's count line
    QPointer<QLabel> m_shieldReadersHeading;
    QPointer<QPlainTextEdit> m_shieldReaders;
    std::string m_shieldPanelSite;
    QToolButton* m_downloadsButton = nullptr;
    // The camera, microphone or screen the page uses (#439), with a menu to pause or stop each.
    QToolButton* m_captureButton = nullptr;
    QAction* m_captureAction = nullptr;
    // The page's feeds (#335): one opens its preview, more a menu of them.
    QToolButton* m_feedButton = nullptr;
    // A site's .onion address (Onion-Location, #556): opens it with Tor.
    QAction* m_onion = nullptr;
    QToolButton* m_otrButton = nullptr; // an off-the-record tab's mark (#345)
    QAction* m_otrAction = nullptr;
    QAction* m_feedAction = nullptr;
    // Translation (#334): its button, and its line over the page.
    // The MCP server listens (#488): every window says so.
    // Browser profiles (#157): the window's profile, once there are several.
    QLabel* m_profileLabel = nullptr;
    QAction* m_profileLabelAction = nullptr;
    QLabel* m_remoteControl = nullptr;
    // AutoFill's list under a field (#149): over the tab's page, which keeps
    // the keyboard (its Up, Down, Enter and Escape are the list's).
    QListWidget* m_autoFill = nullptr;
    QWidget* m_autoFillHost = nullptr;
    uint64_t m_autoFillSerial = 0;
    QAction* m_remoteControlAction = nullptr;
    // Stop for an MCP client in control of the selected tab (#648); the
    // tabs a client controls.
    QAction* m_stopAgent = nullptr;
    std::string m_agentSession;
    std::map<uint64_t, std::string> m_controlledTabs;
    // The keys main menus gave the registry's commands (#642), before the
    // profile's, and the action of a command.
    std::map<std::string, QList<QKeySequence>> m_defaultShortcuts;
    QAction* shortcutAction(std::string_view id) const;
    void applyShortcuts();
    // Keys that a page may use before Summit's command does (common/PageKeys.h):
    // the command whose choice in Preferences counts, on the action's property.
    void pageMayUse(std::string_view command, QAction*);
    std::vector<QAction*> m_pageKeyActions;
    QToolButton* m_translateButton = nullptr;
    QAction* m_translateAction = nullptr;
    QFrame* m_translationBar = nullptr;
    QLabel* m_translationText = nullptr;
    QHBoxLayout* m_translationButtons = nullptr;
    std::vector<std::pair<std::string, std::string>> m_translationShown; // its buttons: label, command
    // actionNotice's bar (Safe Mode, website rules), until a button or Close.
    QFrame* m_actionNotice = nullptr;
    QLabel* m_actionNoticeText = nullptr;
    QHBoxLayout* m_actionNoticeButtons = nullptr;
    std::function<void()> m_actionNoticeClosed;
    QAction* m_downloadsAction = nullptr; // the button's place in the toolbar
    QPointer<QWidget> m_downloadsPanel;
    // Block Element's rule (#320).
    QPointer<QDialog> m_blockElement;
    uint64_t m_blockSession = 0;
    QPointer<QListWidget> m_downloadsList;
    std::string m_downloadsShape; // the rows' downloads and states, as made
};

// The extensions' items of a context menu, added to menu.
void addExtensionMenus(QMenu* menu, const std::vector<summit::desktop::Extensions::ExtensionMenu>&);

// A tab's icon; one in a single colour; a chosen icon (an emoji or letters).
QIcon TabIcon(const summit::desktop::Icon&, bool faded, bool unread);
QIcon InkedIcon(const QIcon&, const QSize&, double ratio, const QColor& ink, double opacity);
summit::desktop::Icon DrawTabIcon(const std::string&);

// A chosen or dropped file's path as it is on the disk, also when its name is not UTF-8 (#803).
std::string LocalPath(const QUrl&);

} // namespace summit::kde
