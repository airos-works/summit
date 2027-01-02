#pragma once
#include "core/TabStrip.h"
#include "ItemAccess.h"
#include "SpaceThemes.h"
#include <Button.h>
#include <GroupView.h>
#include <Message.h>
#include <Messenger.h>
#include <PopUpMenu.h>
#include <View.h>
#include <atomic>
#include <cmath>
#include <string>
#include <vector>
#include <memory>
#include <optional>
#include <functional>

class BBitmap;
class BMenu;
class BMenuItem;
class BMessageRunner;

namespace summit {
class Bookmarks;
struct BookmarkNode;
struct PageRecord;
enum class Icon { Back, Forward, Reload, Stop, Plus, Bookmark, BookmarkFilled, Downloads, Home, More, Go, Lock, LockWarning, Reader, ReaderActive, Translate, TranslateActive, Feed, Onion,
    // The address field's capture icons (#439): Camera and Microphone use the
    // permission prompts' icons (resources 221, 222).
    Screen, Camera, Microphone,
    // An off-the-record visit (#345): a mask, drawn (no vector resource).
    OffTheRecord,
    // Drawn too: a music note (the media control of a tab row, #646) and a
    // paintbrush (Page Tweaks, #637).
    Media, Tweaks,
    // A small window kept above the others (#841), off and on.
    Pin, PinFilled };
static_assert(int(Icon::Pin) == 25, "resources/Summit.rdef: 201 and on");
// The look of the browser's own controls, for every window: true draws them
// like other Haiku applications (BControlLook buttons and tabs), false keeps
// the flat, Safari-like look.
void SetInterfaceStyle(bool haiku);
bool HaikuInterfaceStyle();
// Sent to the window by a secondary click on a tab: "id" (int64), "where" (screen point).
constexpr uint32 kTabMenu = 'tbmn';
// Sent to the window by the tab strip's List All Tabs button: "where" (screen
// point for the menu's top left corner).
constexpr uint32 kTabListMenu = 'tblm';
// Sent to the window by a tab group's label: a primary click toggles the
// group's collapsed state ("group", int64), a secondary click asks for its
// menu ("group", "where").
constexpr uint32 kToggleTabGroup = 'tgtg';
constexpr uint32 kTabGroupMenu = 'tgmn';
// A folder of pinned tabs ("folder", #736): its menu at "where", and the
// panel with its tabs.
constexpr uint32 kPinFolderMenu = 'pfmn';
constexpr uint32 kShowGroupPanel = 'gpsh';
constexpr uint32 kTogglePinFolder = 'pftg';
// Spaces (#629), sent to the window by the sidebar's foot and its menus:
// select "space" (string); the next or previous one ("direction", int32,
// -1 or 1: also a sideways swipe over the sidebar); a space's menu
// ("space", "where"); New Space ("where" optional); an edit of a space
// ("space", "action": rename, icon, color, container, earlier, later,
// delete; "name", "icon", "color", "container"); a tab moved to a space
// ("id", "space"; "new": to a new one).
constexpr uint32 kSelectSpace = 'spsl';
constexpr uint32 kSwitchSpace = 'spnx';
// Command-Option-arrows: Control-Command-arrows switch air/OS's workspaces.
constexpr char kNextSpaceKey = B_RIGHT_ARROW, kPreviousSpaceKey = B_LEFT_ARROW;
constexpr uint32 kSwitchSpaceModifiers = B_OPTION_KEY;
constexpr uint32 kSpaceMenu = 'spmn';
constexpr uint32 kNewSpace = 'spnw';
constexpr uint32 kSpaceAction = 'spce';
constexpr uint32 kMoveTabToSpace = 'sptm';
// Private windows draw their bars in purple, so they cannot be mistaken for
// ordinary ones. The window registers itself; its views look it up.
void SetPrivateWindow(const BWindow* window, bool privateBrowsing);
bool IsPrivateWindow(const BWindow* window);
// Tor windows (#330) are private windows in colours of their own.
void SetTorWindow(const BWindow* window, bool tor);
bool IsTorWindow(const BWindow* window);
// The colours the browser's own bars and buttons use in a view's window.
struct ChromeColors {
    rgb_color panel, text, control, controlText;
    bool privateBrowsing;
    // The Safari-like look's own light shades don't go with these: private
    // windows, a dark appearance or a dark theme.
    bool Dark() const { return privateBrowsing || panel.IsDark(); }
};
rgb_color ThemeColorFor(const BView*, const char* key, rgb_color fallback);
ChromeColors ChromeColorsFor(const BView* view);
ChromeColors ChromeColorsFor(bool privateBrowsing, bool tor = false);
// The toolbar's icons at the plain font's size: 20 points at 12, in steps of
// four, which are whole pixels at every scale of the screen.
float ToolIconSize();
class TabStripView;
// What is over the tabs of a sidebar (#1036), with the sidebar's edge. A
// space's theme runs over both (#1035): this draws it under its children,
// which then have a transparent view colour.
class SidebarTop final : public BGroupView {
public:
    explicit SidebarTop(const char* name, TabStripView* strip) : BGroupView(name, B_VERTICAL, 0), fStrip(strip) { SetFlags(Flags() | B_WILL_DRAW | B_FULL_UPDATE_ON_RESIZE | B_DRAW_ON_CHILDREN); }
    void Draw(BRect update) override;
    TabStripView* Strip() const { return fStrip; }
private:
    TabStripView* fStrip;
};
// The strip whose theme is behind a view in the row over it, and the theme's
// colour there; null on a plain ground.
const TabStripView* ThemeBehind(const BView*, rgb_color* color = nullptr);
class ToolButton : public BButton {
public:
    ToolButton(const char* name, const char* tooltip, Icon icon, uint32 message);
    ~ToolButton() override;
    void Draw(BRect update) override;
    void MouseMoved(BPoint where, uint32 transit, const BMessage* drag) override;
    BSize MinSize() override;
    BSize MaxSize() override;
    BSize PreferredSize() override;
    void SetIcon(Icon icon) { if (fIcon != icon) { fIcon = icon; Invalidate(); } }
    // Drawn in red: something live (the capture icons, #439).
    void SetAlert(bool alert) { if (fAlert != alert) { fAlert = alert; Invalidate(); } }
    // Without a frame, on a field of this colour (the mobile view's address field).
    struct Field {
        rgb_color back, ink;
        bool operator==(const Field&) const = default;
    };
    void SetField(std::optional<Field> field) { if (fField != field) { fField = field; Invalidate(); } }
    // A secondary click, or the primary button held for half a second, sends
    // message (with "where", the screen point under the button's left edge
    // where its menu goes, and "button", the button's screen frame) to the
    // window instead of clicking: the Back and Forward buttons' history menus.
    void SetMenuMessage(const BMessage& message) { fMenuMessage = message; }
    // A middle click or Command and a click send the button's message with
    // "new_tab", and with "front" while Shift is down (#1370).
    void SetOpensTab() { fOpensTab = true; }
    status_t Invoke(BMessage* message = nullptr) override;
    void MouseDown(BPoint where) override;
    void MouseUp(BPoint where) override;
    void MessageReceived(BMessage* message) override;
    // None after a press until the pointer has left: it would cover the menu that opened.
    bool GetToolTipAt(BPoint where, BToolTip** tip) override { return !fPressed && BButton::GetToolTipAt(where, tip); }
private:
    void ShowMenu();
    void UpdateIconBitmap(rgb_color ink);
    BMessage fMenuMessage;
    std::unique_ptr<BMessageRunner> fHoldTimer;
    std::unique_ptr<BBitmap> fBitmap;
    rgb_color fBitmapInk { 0, 0, 0, 0 };
    std::optional<Field> fField;
    int fBitmapSize = 0;
    Icon fBitmapIcon = Icon::More;
    Icon fIcon;
    bool fHover = false;
    bool fPressed = false;
    bool fAlert = false;
    bool fOpensTab = false;
    // The middle button was pressed on it.
    bool fMiddle = false;
};
// The page's zoom, shown in the toolbar while it is not 100%; clicking it
// resets the zoom, as in Firefox.
class ZoomButton : public BButton {
public:
    ZoomButton();
    void SetZoom(double zoom);
    void Draw(BRect update) override;
    void MouseMoved(BPoint where, uint32 transit, const BMessage* drag) override;
    BSize MinSize() override;
    BSize MaxSize() override;
    BSize PreferredSize() override;
private:
    bool fHover = false;
};
// "Private" with a mask, at the end of a private window's toolbar; "Tor"
// with an onion in a Tor window's.
class PrivateBadge : public BView {
public:
    explicit PrivateBadge(bool tor = false);
    void Draw(BRect update) override;
    BSize MinSize() override;
    BSize MaxSize() override;
    BSize PreferredSize() override;
private:
    bool fTor;
};
#if SUMMIT_MODERN_WEBKIT
class ExtensionActionButton : public BButton {
public:
    // pageAction: the extension's page action (#373), named
    // "page-action-<identifier>" rather than "extension-action-<identifier>".
    explicit ExtensionActionButton(const char* identifier, bool pageAction = false);
    ~ExtensionActionButton() override;
    void SetAction(const BMessage&, uint64 snapshot);
    // Adds the click's "modifiers" and "button" (0 primary, 1 middle) for
    // OnClickData.
    status_t Invoke(BMessage* message = nullptr) override;
    const std::string& Identifier() const { return fIdentifier; }
    void Draw(BRect update) override;
    void MouseMoved(BPoint where, uint32 transit, const BMessage* drag) override;
    void MouseDown(BPoint where) override;
    // None after a press, as ToolButton's.
    bool GetToolTipAt(BPoint where, BToolTip** tip) override { return !fPressed && BButton::GetToolTipAt(where, tip); }
    BSize MinSize() override;
    BSize MaxSize() override;
    BSize PreferredSize() override;
private:
    void Preload();
    bool fPressed = false;
    std::string fIdentifier;
    bool fPageAction = false;
    int32 fClickButtons = 0;
    int32 fClickModifiers = -1;
    BMessage fPreload;
    std::unique_ptr<BBitmap> fBitmap;
    std::string fBadge;
    rgb_color fBadgeBackground { 217, 0, 0, 255 };
    rgb_color fBadgeTextColor { 255, 255, 255, 255 };
};
#endif
// A pop-up menu its window can dismiss. An open menu holds its window's close
// lock, so a window that closes (or quits with Summit) must end its menus
// first: set the flag and the menu closes within 50 ms.
class CancellableMenu final : public BPopUpMenu {
public:
    CancellableMenu(const char* name, std::shared_ptr<std::atomic<bool>> cancelled);
    ~CancellableMenu() override;
    // Sent to target when the menu opens (with "menu", a messenger to it) and
    // when it goes (closed, chosen or not).
    void SetNotices(const BMessenger& target, const BMessage& opened, const BMessage& closed)
        { fNoticeTarget = target; fOpenedNotice = opened; fClosedNotice = closed; }
    // Runs, in the menu's own thread, for a kMenuRefresh message sent to it.
    void SetRefreshHook(std::function<void(BMenu*, const BMessage&)> hook) { fRefreshHook = std::move(hook); }
    static constexpr uint32 kMenuRefresh = 'cmrf';
    // Closes the menu as Escape does (an MCP press_key escape).
    static constexpr uint32 kMenuCancel = 'cmcn';
    void AttachedToWindow() override;
    void DetachedFromWindow() override;
    void MessageReceived(BMessage* message) override;
private:
    std::shared_ptr<std::atomic<bool>> fCancelled;
    std::unique_ptr<BMessageRunner> fTimer;
    BMessenger fNoticeTarget;
    BMessage fOpenedNotice, fClosedNotice;
    std::function<void(BMenu*, const BMessage&)> fRefreshHook;
};
// capturing: the page uses the camera, microphone or a screen (a red dot).
// dialog: a background tab's page waits with a dialog (an amber dot, #432).
// pinned: a small tab with only the icon, at the start of the strip.
// audio: the page plays sound (a speaker, which mutes it) or is muted.
// url: the page's address, for dropping the tab on the bookmarks bar.
enum class TabAudio { None, Playing, Muted };
struct StripTab {
    int64 id; std::string title; bool loading; std::shared_ptr<const BBitmap> icon; bool capturing = false;
    bool pinned = false; TabAudio audio = TabAudio::None; std::string url; bool dialog = false;
    // A tab of a container (Containers.h): a line of its colour under it,
    // dashed for a temporary container (#634).
    bool container = false; rgb_color containerColor = {0, 0, 0, 255}; std::string containerName;
    bool containerTemporary = false;
    // The tab group it is in (TabGroupLabel::id), 0 for none.
    int64 group = 0;
    // A pinned tab's folder (PinFolderLabel::id, #736), 0 for none.
    int64 pinFolder = 0;
    // The profile's pins (#1030): a favorite, or a pin of the space, which in
    // the sidebar is a row (PinRowLabel).
    bool favorite = false, pinRow = false;
    // At another page than its pin's: a "/" after its icon, and a click on the
    // icon of a row goes back (#1357).
    bool leftPin = false;
    // Off the record: it cannot become one of them.
    bool visit = false;
    // The tiling it is a tile of (#336), 0 for none, and whether that tiling
    // is the one on screen.
    int64 tiling = 0;
    bool tileShown = false;
    // Split View: its cell in its tiling's entry of a vertical strip
    // (core StripCells): across in fractions of the entry's width, down in
    // rows out of cellRows.
    float cellLeft = 0, cellRight = 1;
    int cellTop = 0, cellBottom = 1, cellRows = 1;
    bool highlighted = false;
    // Unloaded (#632): drawn faded (the icon is already a faded copy). A
    // pinned tab's unread count from its title (summit::ParseUnreadTitle):
    // a badge on its icon; summit::kUnreadDot a dot, 0 none.
    bool unloaded = false;
    int unread = 0;
    // An MCP client drives the tab or opened it as its own (#648): an
    // orange dot on the icon's upper left.
    bool agent = false;
    bool operator==(const StripTab& other) const
    {
        return id == other.id && visit == other.visit && title == other.title && loading == other.loading && icon == other.icon && agent == other.agent
            && unloaded == other.unloaded && unread == other.unread
            && tiling == other.tiling && tileShown == other.tileShown && highlighted == other.highlighted
            && cellLeft == other.cellLeft && cellRight == other.cellRight && cellTop == other.cellTop
            && cellBottom == other.cellBottom && cellRows == other.cellRows
            && capturing == other.capturing && dialog == other.dialog && pinned == other.pinned && audio == other.audio && url == other.url
            && container == other.container && containerName == other.containerName && group == other.group && pinFolder == other.pinFolder
            && favorite == other.favorite && pinRow == other.pinRow && leftPin == other.leftPin
            && containerColor.red == other.containerColor.red && containerColor.green == other.containerColor.green
            && containerColor.blue == other.containerColor.blue && containerColor.alpha == other.containerColor.alpha;
    }
};
// A tab group as the strip shows it: a label of its colour before its tabs
// (with its title, or only a dot), a line of its colour under them; a
// collapsed group shows only its label (and its selected tab).
struct TabGroupLabel {
    int64 id = 0;
    std::string title;
    rgb_color color = {95, 99, 104, 255};
    bool collapsed = false;
    // The group it is in (#736), and its own title: the vertical tabs show
    // it inside that one, the tabs across the top "Outer / Inner" (title).
    int64 parent = 0;
    std::string name;
    bool operator==(const TabGroupLabel& other) const
    {
        return id == other.id && title == other.title && parent == other.parent && name == other.name && collapsed == other.collapsed && color.red == other.color.red
            && color.green == other.color.green && color.blue == other.color.blue && color.alpha == other.color.alpha;
    }
};
// A folder of pinned tabs (#736): one tile in the vertical tabs.
struct PinFolderLabel {
    int64 id = 0;
    std::string title;
    // For screen readers and the status line; empty: from the title.
    std::string says;
    bool operator==(const PinFolderLabel&) const = default;
};
// The rows of the space's pins in the sidebar (#1030, core PinRows): a pin
// (StripTab::id), or a folder, which opens and closes.
struct PinRowLabel {
    int64 id = 0;
    int depth = 0;
    bool folder = false, closed = false;
    // Something in a closed folder is unread.
    bool unread = false;
    std::string title, says;
    // Its own icon, null for a folder's.
    std::shared_ptr<const BBitmap> icon;
    bool operator==(const PinRowLabel&) const = default;
};
struct BookmarkButton;
// Draws a site icon, or a neutral globe when there is none (faded: lighter).
void DrawSiteIcon(BView* view, const BBitmap* icon, BPoint leftTop, bool faded = false, const rgb_color* ink = nullptr);
// A copy of an icon desaturated at half opacity, for unloaded tabs (#632).
std::shared_ptr<const BBitmap> MakeFadedIcon(const BBitmap& icon);
// A tab's own icon (#712): an emoji, or one or two letters on a tile. Kept
// for the next use; any thread. Null when it could not be drawn.
std::shared_ptr<const BBitmap> MarkIcon(const std::string& mark);
// A pinned tab's unread count (#632) on the top right of its 16-point icon:
// a rounded badge with the number ("99+"), or a dot (summit::kUnreadDot).
void DrawUnreadBadge(BView* view, BPoint iconLeftTop, int count);
// Tabs of a window. A tab can be dragged along the strip to reorder it
// (kMoveTab) or out of it (kTabDragOut, to another window or a new one).
// Pinned tabs come first; the window keeps them there.
// Tabs shrink to a minimum width as more are opened; beyond that the
// unpinned ones scroll, as in Firefox: the strip keeps its own offset, which
// the wheel and the arrows at both ends change, and which follows the
// selected tab. A tab opened out of sight lights the arrow on its side. The
// List All Tabs button (kTabListMenu) at the end lists every tab.
// Tabs of a group are adjacent, after its label; dragging a tab between two
// tabs of a group puts it in the group (kMoveTab "group"), dragging it past
// the group's end takes it out.
// Split View: a tiling's tabs, next to each other, are one entry: joined
// tabs in a row, or in a column a small map of the tiling (StripTab's
// cell). A tab dragged over the middle of another and dropped there goes
// into a tiling with it (kTileCommand "join"); past the far part of a tab
// it takes that tab's place as before, a tiling's entry moving as a whole;
// a tile dragged away from its entry leaves its tiling.
// In a column (vertical tabs) the strip is the window's tab sidebar, as in
// Arc: a header with the sidebar's toggle, New Tab and List All Tabs, then
// the pinned tabs as a grid of icon tiles, the bookmarks bar's bookmarks,
// a divider and the other tabs, all of it but the header scrolling. Its
// edge can be dragged: past the minimum width the sidebar collapses to a
// column of icons (kCollapseVerticalTabs "collapsed"), dragged out again it
// expands; the width is told when the edge is let go (kVerticalTabsWidth).
// A space (#629) at the tab sidebar's foot: its mark (icon or initial) in
// its colour (alpha 0: none), the window's own lit.
struct SpaceLabel {
    std::string id, name, mark;
    rgb_color color = {0, 0, 0, 0};
    bool active = false;
    std::optional<SpaceTheme> theme {};
    bool operator==(const SpaceLabel& other) const
    {
        return theme == other.theme && id == other.id && name == other.name && mark == other.mark && active == other.active
            && color.red == other.color.red && color.green == other.color.green && color.blue == other.color.blue
            && color.alpha == other.color.alpha;
    }
};
// A card at the tab sidebar's foot (#646): what a tab that is not selected
// plays (title, artist, its artwork or site icon, play/pause, previous and
// next where the page has a Media Session, mute, Picture in Picture for a
// video, a progress line) or the call it is on (microphone and camera
// pause). Buttons send kMediaCardCommand ("tab", "command": "toggle",
// "previous", "next", "mute", "pip", "close", "microphone", "camera";
// "show" for the rest of the card) to the window.
constexpr uint32 kMediaCardCommand = 'mdcc';
// The tab row's music note and View > Media Controls.
constexpr uint32 kMediaMenu = 'mdcm';
struct MediaCardLabel {
    int64 tab = 0;
    bool call = false;
    std::string title, artist;
    // The page's artwork, else its site icon.
    std::shared_ptr<const BBitmap> artwork, icon;
    bool playing = false, muted = false, session = false, video = false;
    // 0-1, negative: none (unknown, or a live stream).
    float position = -1;
    bool camera = false, cameraMuted = false, microphone = false, microphoneMuted = false;
    bool operator==(const MediaCardLabel& other) const
    {
        return tab == other.tab && call == other.call && title == other.title && artist == other.artist
            && artwork == other.artwork && icon == other.icon && playing == other.playing && muted == other.muted && session == other.session
            && video == other.video && position == other.position && camera == other.camera
            && cameraMuted == other.cameraMuted && microphone == other.microphone && microphoneMuted == other.microphoneMuted;
    }
};
// What a drop on the window holds (#734): pages to open, and extension packages.
struct DroppedItems {
    std::vector<std::string> urls;
    std::vector<entry_ref> packages;
};
DroppedItems ReadDroppedItems(const BMessage&);
// Tells the source of a drag that its data was taken.
void AcceptPageDrop(BMessage&);

// The menu key, which comes as a modifier or as a key without a character, and
// Shift+F10.
class MenuKey {
public:
    // To a view's MessageReceived and KeyDown: whether its menu was asked for.
    bool Pressed(const BMessage& message);
private:
    bool fDown = false;
};
// The outline of the item with the keyboard.
void DrawItemFocus(BView* view, BRect rect);

class TabStripView : public BView, private ItemSource {
public:
    TabStripView();
    ~TabStripView() override;
    void SetVertical(bool, bool collapsed = false);
    // The expanded sidebar's width in points at 100 % (0: the default).
    void SetSidebarWidth(int points);
    // On the right of the window: its edge is the left one (#1378).
    void SetRight(bool right);
    bool Right() const { return fRight; }
    // The sidebar is no narrower than this, in pixels (0: than its own least).
    void SetMinimumWidth(float width);
    // The bookmarks bar's folder for the sidebar (null: no bookmarks there).
    void SetSidebarBookmarks(std::shared_ptr<const BookmarkButton> bar);
    // The window's current menu-cancel flag, for the bookmark folders' menus.
    void SetMenusCancelled(const std::shared_ptr<std::atomic<bool>>* flag) { fMenusCancelled = flag; }
    BHandler* ResolveSpecifier(BMessage*, int32, BMessage*, int32, const char*) override;
    status_t GetSupportedSuites(BMessage*) override;
    void SetThemeFrame(const char* package, const char* resource);
    void SetTabs(std::vector<StripTab> tabs, int64 selected, std::vector<TabGroupLabel> groups = {});
    // Before SetTabs, which draws them.
    void SetPinFolders(std::vector<PinFolderLabel> folders);
    void SetPinRows(std::vector<PinRowLabel> rows);
    // The label of a group or the tile of a folder, invalid out of sight.
    BRect GroupFrame(int64 group, int64 folder) const;
    // A tab's place in the strip (its cell in a tiling's entry), invalid
    // when it is not in sight. For testing drags (MCP strip_drag).
    BRect TabFrame(int64 id) const;
    // The row of a folder of pins, brought into sight with the focus on it.
    // False when the strip shows no rows.
    bool ShowPinFolder(int64 folder);
    bool Vertical() const { return fVertical; }
    // The window shows a card for the tab under the pointer (#713).
    void SetHoverCards(bool on) { fHoverCards = on; }
    // Its edge is being dragged: it keeps the state the drag gave it.
    bool Resizing() const { return fResizing; }
    // A tab is being dragged (Compact Mode keeps the chrome shown, #630).
    bool Dragging() const { return (fDragTab || fDragFolder) && fDragging; }
    // Spaces (#629): the marks at the sidebar's foot, which also takes the
    // active one's colour; empty: no foot (one space, private windows).
    void SetSpaces(std::vector<SpaceLabel> spaces);
    // The row over the tabs, which the active space's theme takes in too.
    void SetTop(BView* top) { fTop = top; }
    // Whether a theme is shown now, its text's colour, its colour at a point
    // of this view, and drawing it on the row.
    bool ThemeShown() { return PrepareTheme(); }
    // Another one with each change of what is shown.
    uint32 ThemeSerial() const { return fThemeSerial; }
    rgb_color ThemeText() const { return fPaint.text; }
    rgb_color ThemeAt(BPoint) const;
    void DrawThemeOnTop();
    // Media and call cards (#646) above the foot of the expanded sidebar;
    // empty: none.
    void SetMediaCards(std::vector<MediaCardLabel> cards);
    // Whether they are shown (the sidebar is expanded and tall enough).
    bool MediaCardsShown() const { return CardsRect().IsValid(); }
    void Draw(BRect update) override;
    void MouseDown(BPoint where) override;
    void MouseUp(BPoint where) override;
    void MouseMoved(BPoint where, uint32 transit, const BMessage* drag) override;
    void MessageReceived(BMessage* message) override;
    void FrameResized(float width, float height) override;
    // With the keyboard (#1049): the arrows go through what the strip shows,
    // Return shows a tab, Space shows it and stays, Delete closes it, the
    // menu key and Shift+F10 have its menu, Escape goes back to the page.
    void MakeFocus(bool focus = true) override;
    void KeyDown(const char* bytes, int32 count) override;
    void WindowActivated(bool active) override;
    void AttachedToWindow() override;
    void DetachedFromWindow() override;
    BSize MinSize() override;
    BSize MaxSize() override;
    BSize PreferredSize() override;
private:
    bool fVertical = false;
    bool fCollapsed = false;
    std::string fTitleTip;
    std::string TabName(size_t) const;
    float CompactWidth() const { return std::ceil(78 * Scale()); }
    // The expanded sidebar: its width, its narrowest and widest, and the
    // width under which a dragged edge collapses it.
    float SidebarWidth() const;
    float MinimumSidebarWidth() const { return std::max(std::ceil(150 * Scale()), fMinimumWidth); }
    float fMinimumWidth = 0;
    float MaximumSidebarWidth() const { return std::ceil(480 * Scale()); }
    float CollapseWidth() const { return std::ceil(120 * Scale()); }
    int fSidebarPoints = 0;
    bool fRight = false;
    std::shared_ptr<const BookmarkButton> fBookmarks;
    const std::shared_ptr<std::atomic<bool>>* fMenusCancelled = nullptr;
    // The sidebar's bookmarks (none without a bookmarks folder).
    const std::vector<BookmarkButton>& SidebarBookmarks() const;
    // The draggable edge, and a drag of it: the pointer's screen x and the
    // width when it was pressed.
    BRect EdgeRect() const;
    bool fResizing = false, fHoverEdge = false;
    float fResizeFromX = 0, fResizeFromWidth = 0;
    void ResizeTo(BPoint where, bool done);
    bool fHoverToggle = false;
    int32 fHoverBookmark = -1, fPressedBookmark = -1;
    uint32 fPressedButtons = 0;
    // Positions and widths in Layout are distances along the strip. Rectangles
    // are always in view coordinates. In a column pinned tabs scroll too.
    size_t FixedTabs() const { return fVertical ? 0 : PinnedCount(); }
    float Start(BRect rect) const { return fVertical ? rect.top : rect.left; }
    float End(BRect rect) const { return fVertical ? rect.bottom : rect.right; }
    float Span(BRect rect) const { return End(rect) - Start(rect) + 1; }
    struct Layout {
        BRect area;          // the unpinned tabs are drawn (clipped) here
        float width = 0;     // of an unpinned tab
        bool overflow = false;
        BRect scrollLeft, scrollRight, newTab, list;
        // The sidebar (vertical): its toggle in the header; where its
        // bookmarks start along the scrolled part and how tall each is;
        // the divider before the tabs (negative: none).
        BRect toggle;
        float bookmarksAt = 0, bookmarkHeight = 0, dividerAt = -1;
        // The line between the bookmarks and the space's pins (none:
        // negative), and where each of fPinRows starts.
        float pinsDividerAt = -1;
        std::vector<float> pinRowTop;
        // Where each unpinned tab (by index; pinned ones 0) and each group's
        // label start, from the start of the scrolled part, and how wide
        // they are (0: a tab of a collapsed group, not drawn).
        std::vector<float> tabLeft, tabWidth;
        // Across the strip, in a column: a tiling's cell (fractions of the
        // tab's width; 0 and 1 for a whole one).
        std::vector<float> crossLeft, crossRight;
        struct Chip { int64 group; float left, width; int depth; };
        std::vector<Chip> chips;
        // The tiles of the folders of pinned tabs, in a column.
        struct Folder { int64 id; float top, height, left, right; std::vector<size_t> pins; };
        std::vector<Folder> folders;
        float contentWidth = 0;
    };
    Layout ComputeLayout() const;
    void DrawHaiku(BRect update);
    void DrawSafari(BRect update);
    // The speaker of a tab that plays sound or is muted.
    void DrawAudio(BRect rect, TabAudio audio, rgb_color color);
    // The scroll arrows and the List All Tabs chevron.
    void DrawButtons(const Layout& layout, rgb_color ink, rgb_color dim, rgb_color attention);
    BRect TabRect(size_t index) const;
    BRect TabRect(const Layout&, size_t index) const;
    // A group's label, and the group whose label is under a point (0: none).
    BRect ChipRect(const Layout&, const Layout::Chip&) const;
    int64 ChipAt(BPoint where) const;
    // The rows of the tabs with their groups (core TabGroups.h), made when
    // the tabs change: the labels before each tab, whether it shows and how
    // many groups it is in.
    struct NestedTab { std::vector<std::pair<int64, int>> labels; bool shown = true; int depth = 0; };
    std::vector<NestedTab> fNested;
    void NestTabs();
    bool GroupInside(int64 group, int64 around) const;
    int64 CommonGroup(int64 a, int64 b) const;
    float Indent(int depth) const { return fVertical && !fCollapsed ? depth * std::ceil(12 * Scale()) : 0; }
    std::vector<PinFolderLabel> fPinFolders;
    bool fFoldersChanged = false;
    BRect FolderRect(const Layout&, const Layout::Folder&) const;
    int64 FolderAt(BPoint where) const;
    // The space's pins: their rows, and each row's tab in fTabs (-1: a folder).
    std::vector<PinRowLabel> fPinRows;
    std::vector<int32> fPinRowTab;
    bool IsPinRow(size_t index) const { return fVertical && fTabs[index].pinRow; }
    BRect PinRowRect(const Layout&, size_t row) const;
    int32 PinRowOf(int64 id) const;
    // The folder's row that a row is in, or -1.
    int32 PinRowAround(int32 row) const;
    void DrawPinRows(const Layout&, rgb_color base, rgb_color text);
    // With the profile's pins, where a dragged tab, pin or folder would go:
    // it goes there when it is dropped (core PinDropAt).
    struct PinTarget {
        enum class Kind { None, Favorites, Space, Tabs } kind = Kind::None;
        int64 parent = 0, before = 0; // folder and pin (StripTab::id), 0: none
        int32 index = 0;              // among the tabs
        bool into = false;            // mark is a folder's tile or row, else a line
        BRect mark;
        bool operator==(const PinTarget&) const = default;
    };
    bool fPinsOn = false;
    PinTarget fPinTarget;
    int64 fDragFolder = 0;
    // The mark of a space that the drag is over (#1360), or -1. After a
    // moment that space is shown, and the drag goes on there: fDragAway is
    // what is dragged when it is not in that space.
    int32 fDropSpace = -1;
    bool fDragShowed = false;
    std::optional<StripTab> fDragAway;
    std::unique_ptr<BMessageRunner> fSpaceRunner;
    const StripTab* Dragged() const;
    void SetDropSpace(int32 space);
    bool DropInSpace(BPoint where);
    PinTarget PinTargetAt(BPoint where) const;
    void DrawPinTarget();
    // True: the drag is over the pins, or a pin's, and is dealt with.
    bool DragPin(BPoint where);
    void DrawFolders(const Layout&, rgb_color base, rgb_color text);
    const TabGroupLabel* Group(int64 id) const;
    float ChipWidth(const TabGroupLabel&) const;
    // The labels and the lines under the groups' tabs.
    void DrawGroups(const Layout&, rgb_color base, bool haiku);
    // A line along the top of tiled tabs, joining a tiling's neighbours.
    void DrawTilings(const Layout&, rgb_color base);
    // Drawn as (part of) the front tab: selected, or in a row an entry with
    // the selected tab (Split View).
    bool Raised(size_t index) const;
    // The first and last tab of the entry a tab is in (Split View): its
    // tiling's tabs next to it in the same group; itself when not tiled.
    std::pair<size_t, size_t> EntryOf(size_t index) const;
    // The union of an entry's tabs in sight.
    BRect EntryRect(const Layout&, size_t first, size_t last) const;
    // The tab a dragged one would be dropped onto, marked.
    void DrawDropTarget(const Layout&);
    BRect CloseRect(size_t index) const;
    BRect AudioRect(size_t index) const;
    // A sidebar bookmark's row, and the bookmark under a point (-1: none).
    BRect BookmarkRect(const Layout&, size_t index) const;
    int32 BookmarkAt(BPoint where) const;
    void ShowBookmarkFolder(size_t index);
    void DrawSidebar(const Layout&, rgb_color base, rgb_color text);
    BRect NewTabRect() const;
    float Height() const;
    // Haiku look: sizes follow the plain font (12 points is 1).
    float Scale() const;
    size_t PinnedCount() const;
    float PinnedWidth() const;
    // Narrow tabs other than the selected one have no close box (a middle
    // click or the tab's menu still closes them), as in Chrome.
    bool CloseShown(size_t index) const, ClosesPin(size_t index) const;
    // Every tab drawn: the pinned ones, then the unpinned ones in sight.
    std::vector<size_t> VisibleTabs() const;
    // The tab under a point (the part of it in sight), or -1.
    int32 TabAt(BPoint where) const;
    int32 IndexOf(int64 id) const;
    float MaxScroll() const;
    void ScrollTo(float offset);
    void ScrollBy(float delta) { ScrollTo(fScroll + delta); }
    // The offset that shows a tab whole, moving as little as possible.
    float OffsetShowing(size_t index, float from) const;
    bool FullyVisible(size_t index, float offset) const;
    // One step of the arrows (a tab), or of a drag held past an end.
    void StepScroll(int direction);
    void StartRepeat(int direction, bigtime_t interval);
    void StopRepeat();
    // Moves the dragged tab to the place under the pointer.
    void DragTo(BPoint where);
    // Forgets attention marks of tabs that are gone or now in sight.
    void UpdateAttention();
    void DrawThemeFrame();
    std::unique_ptr<BBitmap> fThemeFrame;
    std::vector<StripTab> fTabs;
    int64 fSelected = 0;
    int64 fHoverClose = 0;
    int64 fHoverTab = 0, fHoverGroup = 0, fHoverFolder = 0;
    // The folder a pinned tab is dragged over.
    int64 fDropFolder = 0;
    // What the keyboard goes through: every item in sight or scrolled out of
    // it, in reading order.
    enum class StopKind { Toggle, NewTab, List, Tab, Folder, Group, Bookmark, Card, Space, NewSpace };
    struct Stop {
        StopKind kind;
        // The tab, folder, group or bookmark; a card's tab.
        int64 id = 0;
        // Its place in fTabs, the bookmarks, fCards or fSpaces.
        size_t index = 0;
        // A card's button; a space's ID.
        std::string text;
        BRect rect;
        bool scrolled = false;
        std::string Key() const { return std::to_string(int(kind)) + ":" + std::to_string(id) + ":" + text; }
    };
    std::vector<Stop> Stops() const;
    // The one that has the keyboard, or -1. When it is gone, the one in its
    // place.
    int32 FocusedStop(const std::vector<Stop>&) const;
    void FocusStop(const std::vector<Stop>&, int32 index);
    // Return or a press; stay: the keyboard stays in the strip.
    void ActivateStop(const Stop&, bool stay);
    void ShowStopMenu(const Stop&);
    std::string StopName(const Stop&) const;
    // A name edited in its row (#1359): a tab's, a pin's or a folder's.
    class NameEditor;
    NameEditor* fEditor = nullptr;
    // Where the row shows its name; invalid where there is no room for one.
    BRect NameRect(const Stop&) const;
    // Where a click on a pin's icon counts, in its row.
    BRect PinIconRect(int32 index) const;
    // In a dialog where there is no room in the row.
    void Rename(const Stop&, bool keys);
    void PlaceEditor();
    void CloseEditor();
    void NameTyped(const BMessage&);
    std::string CardCommandName(const MediaCardLabel&, const std::string& command) const;
    void DrawFocus();
    void SayFocus(const Stop&);
    std::string fFocusKey;
    std::string fFocusName;
    int32 fFocusIndex = 0;
    MenuKey fMenuKey;
    std::vector<AccessItem> AccessItems() override;
    bool AccessAct(const std::string& key, AccessAction action) override;
    ItemAccess fAccess;
    // Pages dragged over the strip (#734): the tab they would go before (as
    // an index; the number of tabs: at the end), or -1.
    int32 fPageDrop = -1;
    int32 PageDropPlace(BPoint where) const;
    void SetPageDrop(int32 place);
    void DrawPageDrop(const Layout&);
    // The tab a drag rests on is shown after a moment.
    int64 fRestTab = 0;
    std::unique_ptr<BMessageRunner> fRestRunner;
    bool fHoverCards = false;
    bool fHoverNewTab = false, fHoverList = false;
    int fHoverArrow = 0;
    // A press on a tab that may become a drag.
    int64 fDragTab = 0;
    BPoint fDragStart, fDragPoint;
    bool fDragging = false, fDragOutside = false;
    // Numbers the drags: one drag's moves are one change (#724).
    int32 fDragSerial = 0;
    // The window was told of the drag over its page area (kTabDragHover).
    bool fHoverSent = false;
    // The tab the dragged one is over the middle of (Split View), or 0.
    int64 fDropOn = 0;
    std::vector<TabGroupLabel> fGroups;
    // How far the unpinned tabs are scrolled, in pixels.
    float fScroll = 0;
    // While fHeldWidth holds: the arrows stay, and the tabs may stay scrolled
    // this far, with empty room after the last one.
    HeldTabWidth fHeldWidth;
    bool fHeldOverflow = false;
    float fHeldScroll = 0;
    // An arrow held down, or a drag held past an end: -1 left, 1 right.
    int fRepeatDirection = 0;
    bigtime_t fRepeatStarted = 0;
    std::unique_ptr<BMessageRunner> fRepeat;
    // Tabs opened out of sight, until they are seen.
    std::vector<int64> fAttention;
    bool fHadTabs = false;
    // Spaces (#629): the foot (invalid without spaces or across the top),
    // a space's mark in it (index == count: the New Space button, expanded
    // only), the one under the pointer (-1 none) and a sideways swipe over
    // the sidebar being added up.
    std::vector<SpaceLabel> fSpaces;
    BRect FootRect() const;
    BRect SpaceRect(size_t index) const;
    int32 SpaceAt(BPoint where) const;
    void DrawSpaces(rgb_color base, rgb_color text);
    rgb_color SidebarTint(rgb_color base) const;
    // The active space's theme (#1035), kept until it or the colours change.
    SidebarColors fPaintColors {};
    SidebarPaint fPaint;
    BView* fTop = nullptr;
    uint32 fThemeSerial = 0;
    // The colours without a theme.
    SidebarColors PlainColors() const;
    bool PrepareTheme();
    // The whole sidebar's, with the row over the tabs.
    BRect ThemeArea() const;
    bool Themed() const { return fVertical && fPaint.Shown(); }
    // The background behind the middle of a rectangle, `base` without a theme.
    rgb_color Behind(BRect, rgb_color base) const;
    // Fills with `amount` of a colour over what is behind.
    void FillRow(BRect, float radius, rgb_color color, float amount, rgb_color base);
    // A title: `alpha` of its colour, over a theme `themed` of it.
    void DrawTitle(const char* title, BPoint at, rgb_color color, rgb_color row, double alpha, double themed);
    // Media cards (#646): their place (above the foot), each card's, its
    // buttons (command, rectangle) and the one under the pointer.
    std::vector<MediaCardLabel> fCards;
    BRect CardsRect() const;
    BRect CardRect(size_t index) const;
    float CardHeight(const MediaCardLabel&) const;
    std::vector<std::pair<std::string, BRect>> CardButtons(size_t index) const;
    void DrawMediaCards(rgb_color base, rgb_color text);
    // The card and command under a point (-1 none; "show" off the buttons).
    std::pair<int32, std::string> CardAt(BPoint where) const;
    std::string fHoverCardButton;
    int32 fHoverCard = -1;
    int32 fHoverSpace = -1;
    float fSwipe = 0;
    bigtime_t fSwipeAt = 0, fSwitchedAt = 0;
};
// A bookmark or a folder as the bookmarks bar and the Bookmarks menu show it:
// a copy of the profile's, which menus read from their own threads.
struct BookmarkButton {
    int64 id = 0;
    std::string url, title;
    // Keep the displayed icon even if it leaves the window's cache.
    std::shared_ptr<const BBitmap> icon;
    bool folder = false;
    std::vector<BookmarkButton> children;
    bool separator = false;
    // Query results are evaluated only when their menu opens, against an
    // immutable copy of the current profile. No derived nodes are saved.
    std::function<BookmarkButton()> queryContents;
    std::string emptyMessage;
    // Generated library links have no saved ID. Their saved parent and stable
    // section let activation resolve the current query with its source scope.
    int64 queryParent = 0;
    unsigned querySection = 0;
};
BookmarkButton BookmarkButtons(const Bookmarks&, const std::vector<PageRecord>&, const BookmarkNode&);
// A page in a menu (history, bookmarks): its site icon (a copy is kept;
// null leaves the icon's place empty, so labels line up) before the label.
BMenuItem* NewPageMenuItem(const char* label, BMessage* message, const BBitmap* icon);
// An item with a dot of color before its label (a container's).
BMenuItem* NewColorMenuItem(const char* label, BMessage* message, rgb_color color);
BMenuItem* NewPageMenuItem(const char* label, BMessage* message, std::shared_ptr<const BBitmap> icon);
// Adds a folder's contents to a menu: bookmarks, folders as submenus that
// are filled when they open, and Open All in Tabs. Their messages go to target.
void AddBookmarkItems(BMenu* menu, std::shared_ptr<const BookmarkButton> root, const BookmarkButton& folder,
    const BMessenger& target, size_t limit = 300);
// A folder as an item with its submenu (filled when it opens).
BMenuItem* NewBookmarkFolderItem(std::shared_ptr<const BookmarkButton> root, const BookmarkButton& folder,
    const BMessenger& target);
// Safari-style favourites under the toolbar. Clicking opens a bookmark in the
// current tab; a middle click or Command-click opens it in a new tab; a
// folder opens as a menu; the secondary button offers the rest. Buttons can
// be dragged to another place or into a folder, and pages (tabs, links from
// other applications, Tracker's bookmark files) dropped on the bar are
// bookmarked there. Messages go to the window.
class BookmarksBar : public BView, private ItemSource {
public:
    BookmarksBar();
    // The bar's folder: its children are the buttons.
    void SetBookmarks(std::shared_ptr<const BookmarkButton> bar);
    std::shared_ptr<const BookmarkButton> Bookmarks() const { return fBar; }
    // The window's current menu-cancel flag (it is replaced when a close is cancelled).
    void SetMenusCancelled(const std::shared_ptr<std::atomic<bool>>* flag) { fMenusCancelled = flag; }
    void Draw(BRect update) override;
    void MouseDown(BPoint where) override;
    void MouseUp(BPoint where) override;
    void MouseMoved(BPoint where, uint32 transit, const BMessage* drag) override;
    void MessageReceived(BMessage* message) override;
    void FrameResized(float width, float height) override;
    // With the keyboard (#1049): Left and Right, Return opens, Down opens a
    // folder, the menu key and Shift+F10 have the menu, Escape goes back to
    // the page.
    void MakeFocus(bool focus = true) override;
    void KeyDown(const char* bytes, int32 count) override;
    void WindowActivated(bool active) override;
    void AttachedToWindow() override;
    void DetachedFromWindow() override;
    // The menu of the button at index (-1: the bar), at a point of the
    // screen: extend adds the extensions' "bookmark" items (#374); closed is
    // sent when it goes.
    void ShowContextMenu(int32 index, BPoint where, const std::function<void(BMenu*)>& extend = { },
        const BMessage* closed = nullptr);
    static constexpr uint32 kBookmarkBarMenu = 'bbxm';
private:
    const std::vector<BookmarkButton>& Items() const;
    void LayoutItems();
    int32 ItemAt(BPoint where) const;
    void ShowOverflow();
    void ShowFolder(int32 index);
    void Open(int32 index, bool newTab);
    // Where a drop at where goes: before the button at the index (the
    // number of buttons: after the last), or into the folder there.
    int32 DropIndex(BPoint where, bool& into) const;
    void SetDropTarget(int32 index, bool into);
    std::shared_ptr<const BookmarkButton> fBar;
    std::vector<BRect> fRects;
    size_t fVisible = 0;
    BRect fOverflow;
    int32 fHover = -1, fPressed = -1;
    uint32 fPressedButtons = 0;
    BPoint fPressPoint;
    int32 fDropIndex = -1;
    bool fDropInto = false;
    // The button dragged last, for Tracker's request to make its file.
    std::string fDraggedURL, fDraggedTitle;
    const std::shared_ptr<std::atomic<bool>>* fMenusCancelled = nullptr;
    BPopUpMenu* NewMenu(const char* name);
    // Asks the window for a button's menu, or shows it, at a point of the screen.
    void AskForMenu(int32 index, BPoint where);
    // The button with the keyboard (kOverflowItem: »), as an index.
    int32 fFocus = 0;
    MenuKey fMenuKey;
    std::vector<int32> FocusOrder() const;
    BRect ItemRect(int32 index) const;
    void FocusItem(int32 index);
    void MenuForFocus();
    void Activate(int32 index);
    std::vector<AccessItem> AccessItems() override;
    bool AccessAct(const std::string& key, AccessAction action) override;
    ItemAccess fAccess;
};
class ProgressLine : public BView {
public:
    ProgressLine();
    void SetProgress(float progress);
    void Draw(BRect update) override;
private:
    float fProgress = 0;
};
}
