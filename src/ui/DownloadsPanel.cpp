#include "DownloadsPanel.h"
#include "core/Address.h"
#include "core/DownloadText.h"
#include <sys/stat.h>
#include <filesystem>
#include <Node.h>
#if SUMMIT_MODERN_WEBKIT
#include "Messages.h"
#include "compat/MobileKit.h"
#include "Chrome.h"
#include "FontSize.h"
#include <Alert.h>
#include <AppDefs.h>
#include <WebKit/WebKitView.h>
#include <Application.h>
#include <Bitmap.h>
#include <Button.h>
#include <Clipboard.h>
#include <Entry.h>
#include <LayoutBuilder.h>
#include <MenuItem.h>
#include <MimeType.h>
#include <NodeInfo.h>
#include <Path.h>
#include <Roster.h>
#include <Screen.h>
#include <InterfaceDefs.h>
#include <String.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <tuple>
#include <utility>

namespace summit {
namespace {
// Actions of a row (to the panel, "identifier").
constexpr uint32 kOpenDownload = 'dpop', kShowDownload = 'dpsh', kCancelDownload = 'dpcn', kRetryDownload = 'dprt',
    kDeferRemove = 'dsrm', kUndoRemove = 'dsun', kCommitRemove = 'dscm', kLeaveByItself = 'dslv',
    kRemoveDownload = 'dprm', kCopyDownloadLink = 'dpcp', kClearDownloads = 'dpcl', kPauseDownload = 'dpps',
    kResumeDownload = 'dprs', kDragEnded = 'dpde';
// Rows the panel shows; older downloads are in the Downloads folder.
constexpr size_t kShownRows = 8;

rgb_color Mix(rgb_color a, rgb_color b, float amount)
{
    auto channel = [&](uint8 x, uint8 y) { return static_cast<uint8>(x + (y - x) * amount); };
    return make_color(channel(a.red, b.red), channel(a.green, b.green), channel(a.blue, b.blue));
}
bool Dark(rgb_color color) { return int(color.red) + color.green + color.blue < 384; }
rgb_color Accent(rgb_color background)
{
    return Dark(background) ? rgb_color{96, 165, 250, 255} : rgb_color{26, 107, 214, 255};
}

struct Row {
    DownloadList::Entry entry;
    bool missing = false;
    std::shared_ptr<BBitmap> icon;
};

// The round buttons at a row's end, left to right.
enum class Glyph { Cancel, Pause, Resume, Retry, Folder };
struct RowButton {
    uint32 what;
    Glyph glyph;
};
// A paused download that would start over is restarted rather than resumed.
bool Restarts(const DownloadList::Entry& entry) { return entry.received && !entry.CanResume(); }
std::vector<RowButton> ButtonsOf(const Row& row)
{
    const auto& entry = row.entry;
    switch (entry.state) {
    case DownloadStatus::State::Active: return {{kPauseDownload, Glyph::Pause}, {kCancelDownload, Glyph::Cancel}};
    case DownloadStatus::State::Paused:
        return {{kResumeDownload, Restarts(entry) ? Glyph::Retry : Glyph::Resume}, {kCancelDownload, Glyph::Cancel}};
    case DownloadStatus::State::Succeeded:
        return {row.missing ? RowButton{kRetryDownload, Glyph::Retry} : RowButton{kShowDownload, Glyph::Folder}};
    default:
        // A failed download continues in its partial file (Retry resumes).
        return {{entry.partial ? kResumeDownload : kRetryDownload, Glyph::Retry}};
    }
}

// The file's icon: its type's (guessed from its name while it downloads),
// or Tracker's for the file, or a plain document.
std::shared_ptr<BBitmap> FileIcon(const DownloadList::Entry& entry, int pixels)
{
    auto icon = std::make_shared<BBitmap>(BRect(0, 0, pixels - 1, pixels - 1), B_RGBA32);
    if (icon->InitCheck() != B_OK) return nullptr;
    const auto size = static_cast<icon_size>(pixels);
    BMimeType type;
    if (!entry.filename.empty() && BMimeType::GuessMimeType(entry.filename.c_str(), &type) == B_OK
        && type.Type() && std::strcmp(type.Type(), B_FILE_MIME_TYPE) != 0) {
        if (type.GetIcon(icon.get(), size) == B_OK) return icon;
        BMimeType supertype;
        if (type.GetSupertype(&supertype) == B_OK && supertype.GetIcon(icon.get(), size) == B_OK) return icon;
    }
    entry_ref ref;
    if (entry.state == DownloadStatus::State::Succeeded && !entry.path.empty()
        && get_ref_for_path(entry.path.c_str(), &ref) == B_OK && BNodeInfo::GetTrackerIcon(&ref, icon.get(), size) == B_OK)
        return icon;
    if (BMimeType(B_FILE_MIME_TYPE).GetIcon(icon.get(), size) == B_OK) return icon;
    return nullptr;
}
}

class DownloadsView final : public BView, private ItemSource {
public:
    explicit DownloadsView(bool mobile) : BView("downloads-list", B_WILL_DRAW | B_FRAME_EVENTS | (mobile ? 0 : B_NAVIGABLE)), fMobile(mobile),
        fAccess(*this, *this, ItemAccess::List::List, "Downloads")
    {
        SetViewUIColor(B_DOCUMENT_BACKGROUND_COLOR);
    }
    void SetRows(std::vector<Row> rows)
    {
        fRows = std::move(rows);
        fHover = -1;
        fHoverButton = -1;
        Invalidate();
        fAccess.Changed();
    }
    const std::vector<Row>& Rows() const { return fRows; }
    float RowHeight() const { return std::ceil(56 * FontScale()); }
    float ContentHeight() const { return fRows.empty() ? std::ceil(64 * FontScale()) : RowHeight() * fRows.size(); }
    BSize MinSize() override { return BSize(std::ceil(360 * FontScale()), ContentHeight()); }
    BSize MaxSize() override { return BSize(B_SIZE_UNLIMITED, ContentHeight()); }
    BSize PreferredSize() override { return MinSize(); }

    void Draw(BRect update) override
    {
        const float s = FontScale();
        const rgb_color background = ui_color(B_DOCUMENT_BACKGROUND_COLOR);
        const rgb_color text = ui_color(B_DOCUMENT_TEXT_COLOR);
        const rgb_color dim = Mix(background, text, 0.62f);
        const rgb_color accent = Accent(background);
        SetHighColor(background);
        FillRect(update);
        if (fRows.empty()) {
            SetHighColor(dim);
            const char* empty = "No downloads";
            font_height height;
            GetFontHeight(&height);
            DrawString(empty, BPoint(std::floor((Bounds().Width() - StringWidth(empty)) / 2),
                std::floor((Bounds().Height() + height.ascent - height.descent) / 2)));
            return;
        }
        BFont plain(be_plain_font), small(be_plain_font);
        small.SetSize(be_plain_font->Size() * 0.88f);
        font_height plainHeight, smallHeight;
        plain.GetHeight(&plainHeight);
        small.GetHeight(&smallHeight);
        const float rowHeight = RowHeight(), padding = std::round(10 * s), iconSize = std::round(32 * s);
        for (size_t i = 0; i < fRows.size(); ++i) {
            const auto& row = fRows[i];
            const auto& entry = row.entry;
            BRect frame(0, i * rowHeight, Bounds().right, (i + 1) * rowHeight - 1);
            if (fSwiping && entry.identifier == fSwiping) {
                SetHighColor(Mix(background, text, std::min(0.25f, std::fabs(fSwipe) / Bounds().Width())));
                FillRect(frame);
            }
            if (!frame.Intersects(update)) continue;
            const bool active = entry.state == DownloadStatus::State::Active;
            const bool paused = entry.state == DownloadStatus::State::Paused;
            if (int32(i) == fHover && fHoverButton < 0 && entry.state == DownloadStatus::State::Succeeded && !row.missing) {
                SetHighColor(Mix(background, text, 0.07f));
                FillRect(frame);
            }
            if (i) {
                SetHighColor(Mix(background, text, 0.12f));
                StrokeLine(BPoint(padding, frame.top), BPoint(frame.right - padding, frame.top));
            }
            const BRect iconFrame(padding, frame.top + std::floor((rowHeight - iconSize) / 2),
                padding + iconSize - 1, frame.top + std::floor((rowHeight - iconSize) / 2) + iconSize - 1);
            if (row.icon) {
                SetDrawingMode(B_OP_ALPHA);
                SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
                // Dimmed while the file is not (or no longer) there to open.
                if (active || row.missing || entry.state != DownloadStatus::State::Succeeded) {
                    SetHighColor(0, 0, 0, 120);
                    SetBlendingMode(B_CONSTANT_ALPHA, B_ALPHA_OVERLAY);
                }
                DrawBitmap(row.icon.get(), row.icon->Bounds(), iconFrame, B_FILTER_BITMAP_BILINEAR);
                SetDrawingMode(B_OP_COPY);
            }
            const auto buttons = ButtonsOf(row);
            const float textLeft = iconFrame.right + padding;
            const float textRight = ButtonFrame(i, 0, buttons.size()).left - std::round(6 * s);
            // The name, then what is happening, then (while active) a bar.
            const float nameBaseline = frame.top + std::round(8 * s) + std::ceil(plainHeight.ascent);
            SetFont(&plain);
            SetHighColor(row.missing || entry.state == DownloadStatus::State::Cancelled ? dim : text);
            BString name(entry.filename.empty() ? "Download" : entry.filename.c_str());
            TruncateString(&name, B_TRUNCATE_MIDDLE, std::max(0.0f, textRight - textLeft));
            DrawString(name.String(), BPoint(textLeft, nameBaseline));
            SetFont(&small);
            auto status = entry.Status();
            status.missing = row.missing;
            SetHighColor(entry.state == DownloadStatus::State::Failed ? rgb_color{Dark(background) ? uint8(255) : uint8(190),
                Dark(background) ? uint8(120) : uint8(40), Dark(background) ? uint8(110) : uint8(30), 255} : dim);
            BString line(DownloadStatusText(status).c_str());
            TruncateString(&line, B_TRUNCATE_END, std::max(0.0f, textRight - textLeft));
            const float statusBaseline = nameBaseline + std::ceil(plainHeight.descent) + std::round(3 * s) + std::ceil(smallHeight.ascent);
            DrawString(line.String(), BPoint(textLeft, statusBaseline));
            SetFont(be_plain_font);
            // A paused download's bar stays where it stopped, greyed.
            if (active || (paused && entry.received && entry.expected > 0)) {
                const float top = statusBaseline + std::ceil(smallHeight.descent) + std::round(4 * s);
                const BRect track(textLeft, top, textRight, top + std::round(4 * s) - 1);
                SetHighColor(Mix(background, text, 0.14f));
                FillRoundRect(track, 2 * s, 2 * s);
                const double fraction = DownloadFraction(entry.received, entry.expected);
                SetHighColor(active ? accent : Mix(background, text, 0.45f));
                if (fraction >= 0) {
                    BRect done = track;
                    done.right = track.left + std::max(4 * s, float(track.Width() * fraction));
                    FillRoundRect(done, 2 * s, 2 * s);
                } else {
                    // Size unknown: a segment that moves as data arrives.
                    const float width = track.Width() * 0.3f;
                    const float position = float((system_time() / 16000) % 100) / 100;
                    BRect moving(track.left + (track.Width() - width) * position, track.top, 0, track.bottom);
                    moving.right = moving.left + width;
                    FillRoundRect(moving, 2 * s, 2 * s);
                }
            }
            for (size_t b = 0; b < buttons.size(); ++b) DrawButton(i, b, ButtonFrame(i, b, buttons.size()), buttons[b].glyph, text, background);
        }
        if (fKeyed && IsFocus() && Window()->IsActive()) {
            const auto [row, button] = Focused();
            DrawItemFocus(this, button >= 0 ? ButtonFrame(row, button, ButtonsOf(fRows[row]).size())
                : BRect(1, row * rowHeight + 1, Bounds().right - 1, (row + 1) * rowHeight - 1));
        }
    }

    void MouseMoved(BPoint where, uint32 transit, const BMessage* drag) override
    {
        // (On a phone a finger's move scrolls or swipes the row away.)
        if (!fMobile && fPressed >= 0 && !fDragging && (fPressedMouse & B_PRIMARY_MOUSE_BUTTON) && fPressedButton < 0
            && std::fabs(where.x - fPressPoint.x) + std::fabs(where.y - fPressPoint.y) > 5 * FontScale()) {
            StartDrag();
            return;
        }
        // What is dragged over the list can't be dropped on it.
        if (drag) return;
        int32 row = transit == B_EXITED_VIEW || transit == B_OUTSIDE_VIEW ? -1 : RowAt(where);
        const int32 button = row >= 0 ? ButtonAt(row, where) : -1;
        if (row == fHover && button == fHoverButton) return;
        fHover = row;
        fHoverButton = button;
        Invalidate();
    }
    void MouseDown(BPoint where) override
    {
        const int32 row = RowAt(where);
        uint32 buttons = 0;
        if (Window()->CurrentMessage()) Window()->CurrentMessage()->FindInt32("buttons", reinterpret_cast<int32*>(&buttons));
        if (row < 0) return;
        if (buttons & B_SECONDARY_MOUSE_BUTTON) { ShowMenu(row, where); return; }
        fPressed = row;
        fPressedButton = ButtonAt(row, where);
        fPressedMouse = buttons;
        fPressedEntry = fRows[row].entry.identifier;
        fPressPoint = where;
        SetMouseEventMask(B_POINTER_EVENTS, B_LOCK_WINDOW_FOCUS);
    }
    void MouseUp(BPoint where) override
    {
        const int32 row = RowAt(where), pressed = std::exchange(fPressed, -1);
        if (std::exchange(fDragging, false)) {
            Window()->PostMessage(kDragEnded);
            return;
        }
        if (row < 0 || row != pressed || ButtonAt(row, where) != fPressedButton) return;
        if (fPressedButton >= 0 || Opens(row)) Press(row, fPressedButton);
    }
    void MessageReceived(BMessage* message) override
    {
        if (IsFocus() && fMenuKey.Pressed(*message)) { MenuForFocus(); return; }
        if (!fMobile || message->what != B_MOUSE_WHEEL_CHANGED)
            return BView::MessageReceived(message);
        const int32 phase = message->GetInt32("be:wheel_phase", 0);
        const bool glide = message->GetBool("be:wheel_momentum", false);
        if (phase == BMobileKit::Detail::kWheelPhaseBegan) {
            fSwipe = 0;
            fSwiping = 0;
            BPoint start;
            if (message->FindPoint("mobile:origin", &start) == B_OK) {
                int32 index = RowAt(ConvertFromScreen(start));
                if (index >= 0 && fRows[index].entry.state == DownloadStatus::State::Succeeded)
                    fSwiping = fRows[index].entry.identifier;
            }
        }
        if (!fSwiping) return BView::MessageReceived(message);
        if (!glide) fSwipe += message->GetFloat("be:wheel_pixel_delta_x", 0);
        if (glide || phase == BMobileKit::Detail::kWheelPhaseEnded) {
            if (std::fabs(fSwipe) > Bounds().Width() * 0.4f) {
                BMessage dismiss(kDeferRemove);
                dismiss.AddUInt64("identifier", fSwiping);
                Window()->PostMessage(&dismiss);
            }
            fSwiping = 0;
        }
        Invalidate();
    }

    // With the keyboard (#1049): Up and Down go through the downloads, Left
    // and Right to a download's buttons; Return opens it or presses the
    // button, Delete takes it off the list, the menu key and Shift+F10 have
    // its menu.
    void KeyDown(const char* bytes, int32 count) override
    {
        const auto* current = Window()->CurrentMessage();
        if (current && fMenuKey.Pressed(*current)) { MenuForFocus(); return; }
        if (count != 1 || fRows.empty() || (current && (current->GetInt32("modifiers", 0) & (B_COMMAND_KEY | B_CONTROL_KEY)))) {
            BView::KeyDown(bytes, count);
            return;
        }
        const auto [row, button] = Focused();
        const int32 last = int32(fRows.size()) - 1, buttons = int32(ButtonsOf(fRows[row]).size());
        // The first key shows where the keyboard is.
        const bool shown = std::exchange(fKeyed, true);
        switch (bytes[0]) {
        case B_UP_ARROW: Focus(shown ? std::max<int32>(row - 1, 0) : row, -1); return;
        case B_DOWN_ARROW: Focus(shown ? std::min(row + 1, last) : row, -1); return;
        case B_HOME: case B_PAGE_UP: Focus(0, -1); return;
        case B_END: case B_PAGE_DOWN: Focus(last, -1); return;
        case B_LEFT_ARROW: Focus(row, std::max<int32>(button - 1, -1)); return;
        case B_RIGHT_ARROW: Focus(row, std::min(button + 1, buttons - 1)); return;
        case B_ENTER: case B_SPACE: Press(row, button); return;
        case B_DELETE:
            if (const auto state = fRows[row].entry.state; state != DownloadStatus::State::Active && state != DownloadStatus::State::Paused)
                Send(kRemoveDownload, row);
            return;
        default: BView::KeyDown(bytes, count);
        }
    }
    void MakeFocus(bool focus = true) override
    {
        BView::MakeFocus(focus);
        // Reached with Tab: seen at once.
        if (const auto* message = focus && Window() ? Window()->CurrentMessage() : nullptr; message && message->what == B_KEY_DOWN) fKeyed = true;
        Invalidate();
    }
    void WindowActivated(bool active) override
    {
        BView::WindowActivated(active);
        Invalidate();
    }
    void AttachedToWindow() override
    {
        BView::AttachedToWindow();
        fAccess.Attached();
    }
    void DetachedFromWindow() override
    {
        fAccess.Detached();
        BView::DetachedFromWindow();
    }

    // While a file is dragged out of the list its panel stays open.
    bool Dragging() const { return fDragging; }

    void SetMenusCancelled(std::shared_ptr<std::atomic<bool>> cancelled) { fMenusCancelled = std::move(cancelled); }

private:
    void Send(uint32 what, int32 row)
    {
        BMessage message(what);
        message.AddUInt64("identifier", fRows[row].entry.identifier);
        Window()->PostMessage(&message);
    }
    bool Opens(int32 row) const { return fRows[row].entry.state == DownloadStatus::State::Succeeded && !fRows[row].missing; }
    // One of the row's buttons, or the row (-1): the file opens, or what its
    // first button does for one that can't.
    void Press(int32 row, int32 button)
    {
        if (button < 0 && Opens(row)) Send(kOpenDownload, row);
        else Send(ButtonsOf(fRows[row])[std::max<int32>(button, 0)].what, row);
    }
    // The row and button (-1: the row) with the keyboard. The row stays with
    // its download when the list changes; {-1, -1} in an empty list.
    std::pair<int32, int32> Focused() const
    {
        if (fRows.empty()) return {-1, -1};
        int32 row = std::clamp(fFocusRow, 0, int32(fRows.size()) - 1);
        for (size_t i = 0; i < fRows.size(); ++i) if (fRows[i].entry.identifier == fFocusEntry) row = int32(i);
        return {row, std::min(fFocusButton, int32(ButtonsOf(fRows[row]).size()) - 1)};
    }
    void Focus(int32 row, int32 button)
    {
        fFocusRow = row;
        fFocusButton = button;
        fFocusEntry = fRows[row].entry.identifier;
        Invalidate();
        fAccess.Focused(Key(row, button));
    }
    void MenuForFocus()
    {
        const auto [row, button] = Focused();
        if (row >= 0) ShowMenu(row, BPoint(std::round(52 * FontScale()), (row + 1) * RowHeight() - std::round(10 * FontScale())));
    }
    std::string Key(int32 row, int32 button) const { return std::to_string(fRows[row].entry.identifier) + ":" + std::to_string(button); }
    static const char* ButtonName(const RowButton& button)
    {
        switch (button.glyph) {
        case Glyph::Cancel: return "Cancel";
        case Glyph::Pause: return "Pause";
        case Glyph::Resume: return "Resume";
        case Glyph::Retry: return button.what == kResumeDownload ? "Restart" : "Retry";
        case Glyph::Folder: return "Show in folder";
        }
        return "";
    }
    std::vector<AccessItem> AccessItems() override
    {
        std::vector<AccessItem> items;
        const auto [focusRow, focusButton] = Focused();
        for (int32 row = 0; row < int32(fRows.size()); ++row) {
            const auto& entry = fRows[row].entry;
            const std::string name = entry.filename.empty() ? "Download" : entry.filename;
            const auto buttons = ButtonsOf(fRows[row]);
            for (int32 button = -1; button < int32(buttons.size()); ++button) {
                AccessItem item;
                item.key = Key(row, button);
                item.focused = IsFocus() && row == focusRow && button == focusButton;
                if (button < 0) {
                    auto status = entry.Status();
                    status.missing = fRows[row].missing;
                    item.role = AccessRole::ListItem;
                    item.name = name;
                    item.description = DownloadStatusText(status);
                    item.menu = true;
                    item.frame = BRect(0, row * RowHeight(), Bounds().right, (row + 1) * RowHeight() - 1);
                } else {
                    item.name = std::string(ButtonName(buttons[button])) + ": " + name;
                    item.frame = ButtonFrame(row, button, buttons.size());
                }
                item.frame = ConvertToScreen(item.frame);
                items.push_back(std::move(item));
            }
        }
        return items;
    }
    bool AccessAct(const std::string& key, AccessAction action) override
    {
        for (int32 row = 0; row < int32(fRows.size()); ++row)
            for (int32 button = -1; button < int32(ButtonsOf(fRows[row]).size()); ++button) {
                if (Key(row, button) != key || !Window()) continue;
                if (action == AccessAction::Press) Press(row, button);
                else {
                    MakeFocus();
                    fKeyed = true;
                    Focus(row, button);
                    if (action == AccessAction::ShowMenu) MenuForFocus();
                }
                return true;
            }
        return false;
    }

    // The pressed row's file, for Tracker, another program or a page. Only a
    // finished download whose file is still there has one to give.
    void StartDrag()
    {
        // The list may have changed since the press (a new download on top).
        const auto row = std::find_if(fRows.begin(), fRows.end(), [this](const Row& row) { return row.entry.identifier == fPressedEntry; });
        if (row == fRows.end()) return;
        const auto& entry = row->entry;
        entry_ref ref;
        if (entry.state != DownloadStatus::State::Succeeded || entry.path.empty()
            || !BEntry(entry.path.c_str()).Exists() || get_ref_for_path(entry.path.c_str(), &ref) != B_OK) return;
        BMessage message(B_SIMPLE_DATA);
        message.AddRef("refs", &ref);
        // Tracker copies the file and offers nothing else: the list keeps its own.
        message.AddInt32("be:actions", B_COPY_TARGET);
        fDragging = true;
        fHover = fHoverButton = -1;
        Invalidate();
        const int size = int(std::round(32 * FontScale()));
        if (const auto icon = FileIcon(entry, size)) {
            // DragMessage deletes the bitmap it is given.
            DragMessage(&message, new BBitmap(*icon), B_OP_ALPHA, BPoint(size / 2, size / 2));
        } else {
            const float top = (row - fRows.begin()) * RowHeight();
            DragMessage(&message, BRect(0, top, Bounds().right, top + RowHeight() - 1));
        }
    }
    int32 RowAt(BPoint where) const
    {
        const int32 row = int32(where.y / RowHeight());
        return where.y >= 0 && row < int32(fRows.size()) ? row : -1;
    }
    // Button index of count in a row, from the left; the last is at the end.
    BRect ButtonFrame(size_t row, size_t index, size_t count) const
    {
        const float size = std::round(30 * FontScale()), padding = std::round(10 * FontScale()), gap = std::round(2 * FontScale());
        const float top = row * RowHeight() + std::floor((RowHeight() - size) / 2);
        const float right = Bounds().right - padding - (count - 1 - index) * (size + gap);
        return BRect(right - size + 1, top, right, top + size - 1);
    }
    int32 ButtonAt(int32 row, BPoint where) const
    {
        const size_t count = ButtonsOf(fRows[row]).size();
        for (size_t index = 0; index < count; ++index)
            if (ButtonFrame(row, index, count).Contains(where)) return int32(index);
        return -1;
    }
    // Pause (two bars) and cancel (×) while active, resume (a triangle) or
    // restart when paused, show in folder once done, retry after a failure.
    void DrawButton(size_t row, size_t index, BRect frame, Glyph glyph, rgb_color text, rgb_color background)
    {
        const float s = FontScale();
        if (int32(row) == fHover && fHoverButton == int32(index)) {
            SetHighColor(Mix(background, text, 0.12f));
            FillEllipse(frame);
        }
        SetHighColor(Mix(background, text, 0.8f));
        SetPenSize(std::max(1.0f, 1.5f * s));
        SetDrawingMode(B_OP_ALPHA);
        const BPoint c(frame.left + frame.Width() / 2, frame.top + frame.Height() / 2);
        const float r = 5 * s;
        if (glyph == Glyph::Cancel) {
            StrokeLine(c + BPoint(-r, -r), c + BPoint(r, r));
            StrokeLine(c + BPoint(r, -r), c + BPoint(-r, r));
        } else if (glyph == Glyph::Pause) {
            StrokeLine(c + BPoint(-2.5f * s, -r), c + BPoint(-2.5f * s, r));
            StrokeLine(c + BPoint(2.5f * s, -r), c + BPoint(2.5f * s, r));
        } else if (glyph == Glyph::Resume) {
            StrokeTriangle(c + BPoint(-0.6f * r, -r), c + BPoint(r, 0), c + BPoint(-0.6f * r, r));
        } else if (glyph == Glyph::Folder) {
            // A folder.
            BPoint folder[] = { c + BPoint(-r - 1, -r + 1), c + BPoint(-2 * s, -r + 1), c + BPoint(0, -r + 3 * s),
                c + BPoint(r + 1, -r + 3 * s), c + BPoint(r + 1, r), c + BPoint(-r - 1, r) };
            StrokePolygon(folder, 6);
        } else {
            // The upper end of the arc meets the middle of the solid arrowhead.
            StrokeArc(c, r, r, 45, 270);
            FillTriangle(c + BPoint(6 * s, -7 * s), c + BPoint(6 * s, -s), c + BPoint(0, -s));
        }
        SetPenSize(1);
        SetDrawingMode(B_OP_COPY);
    }
    void ShowMenu(int32 row, BPoint where)
    {
        const auto& entry = fRows[row].entry;
        auto* menu = new CancellableMenu("download", fMenusCancelled);
        auto item = [&](const char* label, uint32 what, bool enabled = true) {
            auto* message = new BMessage(what);
            message->AddUInt64("identifier", entry.identifier);
            auto* menuItem = new BMenuItem(label, message);
            menuItem->SetEnabled(enabled);
            menu->AddItem(menuItem);
        };
        const bool done = entry.state == DownloadStatus::State::Succeeded && !fRows[row].missing;
        const bool active = entry.state == DownloadStatus::State::Active;
        const bool paused = entry.state == DownloadStatus::State::Paused;
        item("Open", kOpenDownload, done);
        item("Show in folder", kShowDownload, done);
        menu->AddSeparatorItem();
        if (active) item("Pause", kPauseDownload);
        else if (paused) item(Restarts(entry) ? "Restart" : "Resume", kResumeDownload);
        else item("Retry", entry.partial ? kResumeDownload : kRetryDownload, entry.state != DownloadStatus::State::Succeeded || fRows[row].missing);
        if (active || paused) item("Cancel", kCancelDownload);
        item("Copy download link", kCopyDownloadLink, !entry.url.empty());
        item("Remove from list", kRemoveDownload, !active && !paused);
        menu->AddSeparatorItem();
        menu->AddItem(new BMenuItem("Clear list", new BMessage(kClearDownloads)));
        menu->SetTargetForItems(Window());
        menu->Go(ConvertToScreen(where), true, false, true);
    }

    bool fMobile;
    uint64 fSwiping = 0;
    float fSwipe = 0;
    std::vector<Row> fRows;
    std::shared_ptr<std::atomic<bool>> fMenusCancelled;
    int32 fHover = -1, fPressed = -1;
    // The button under the pointer or pressed in that row; -1 for the row itself.
    int32 fHoverButton = -1, fPressedButton = -1;
    uint32 fPressedMouse = 0;
    uint64 fPressedEntry = 0;
    BPoint fPressPoint;
    bool fDragging = false;
    // The keyboard's place, and whether it is shown: not before a key is used.
    int32 fFocusRow = 0, fFocusButton = -1;
    uint64 fFocusEntry = 0;
    bool fKeyed = false;
    MenuKey fMenuKey;
    ItemAccess fAccess;
};

DownloadsButton::DownloadsButton() : ToolButton("downloads", "Downloads", Icon::Downloads, kToggleDownloadsPanel) { }

void DownloadsButton::SetSummary(const DownloadList::Summary& summary)
{
    const bool same = summary.active == fSummary.active && summary.unseen == fSummary.unseen
        && summary.unseenFailure == fSummary.unseenFailure && std::fabs(summary.progress - fSummary.progress) < 0.002f;
    fSummary = summary;
    // An unknown size moves the bar with every update.
    if (same && !(summary.active && summary.progress < 0)) return;
    std::string tip = "Downloads";
    if (summary.active) {
        tip += " — " + std::to_string(summary.active) + (summary.active == 1 ? " file" : " files") + " downloading";
        if (summary.progress >= 0) tip += ", " + std::to_string(int(summary.progress * 100)) + "%";
    }
    SetToolTip(tip.c_str());
    Invalidate();
}

void DownloadsButton::Draw(BRect update)
{
    ToolButton::Draw(update);
    const auto colors = ChromeColorsFor(this);
    const rgb_color background = HaikuInterfaceStyle() ? colors.control : colors.panel;
    const rgb_color accent = Accent(background);
    SetDrawingMode(B_OP_ALPHA);
    const BRect bounds = Bounds();
    const float offset = Value() ? 1 : 0;
    // The icon is centred; the bar goes in the gap under it.
    const float size = ToolIconSize(), s = size / 20;
    const float left = std::floor((bounds.Width() + 1 - size) / 2) + 1 + offset;
    const float top = std::floor((bounds.Height() + 1 - size) / 2) + size + offset;
    if (fSummary.active) {
        const BRect track(left, top, left + size - 3, top + 1.6f * s);
        SetHighColor(Mix(background, colors.controlText, 0.25f));
        FillRect(track);
        SetHighColor(accent);
        if (fSummary.progress >= 0) {
            BRect done = track;
            done.right = track.left + std::max(1.0f, track.Width() * fSummary.progress);
            FillRect(done);
        } else {
            const float position = float((system_time() / 16000) % 100) / 100;
            BRect moving(track.left + (track.Width() - 6 * s) * position, track.top, 0, track.bottom);
            moving.right = moving.left + 6 * s;
            FillRect(moving);
        }
    } else if (fSummary.unseen) {
        SetHighColor(ui_color(fSummary.unseenFailure ? B_FAILURE_COLOR : B_SUCCESS_COLOR));
        FillEllipse(BPoint(bounds.right - 6.5f * s + offset, bounds.top + 6.5f * s + offset), 3 * s, 3 * s);
    }
    SetDrawingMode(B_OP_COPY);
}

DownloadsPanel::DownloadsPanel(BWindow* owner, bool privateBrowsing, BRect anchor,
    std::shared_ptr<std::atomic<bool>> menusCancelled, float width, bool byItself)
    : BWindow(BRect(0, 0, 100, 100), "Downloads", B_BORDERED_WINDOW_LOOK, B_FLOATING_SUBSET_WINDOW_FEEL,
        B_NOT_MOVABLE | B_NOT_CLOSABLE | B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_NOT_RESIZABLE
            | B_WILL_ACCEPT_FIRST_CLICK | B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE
            | (byItself ? B_AVOID_FOCUS : 0))
    , fOwner(owner), fPrivate(privateBrowsing), fTor(IsTorWindow(owner)), fAnchor(anchor), fWidth(width), fMenusCancelled(std::move(menusCancelled)), fByItself(byItself)
{
    fList = new DownloadsView(fWidth > 0);
    fList->SetMenusCancelled(fMenusCancelled);
    auto button = [this](const char* name, const char* title, uint32 command) -> BControl* {
        if (fWidth > 0) return new BMobileKit::MetalButton(name, title, new BMessage(command));
        return new BButton(name, title, new BMessage(command));
    };
    fClear = button("downloads-clear", "Clear list", kClearDownloads);
    auto* folder = button("downloads-folder", fWidth > 0 ? "Show folder" : "Show Downloads folder", kShowDownloads);
    BLayoutBuilder::Group<>(this, B_VERTICAL, 0)
        .Add(fList)
        .AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING)
            .SetInsets(B_USE_SMALL_SPACING)
            .Add(fClear).AddGlue().Add(folder)
        .End();
    if (fWidth > 0) {
        fUndo = new BMobileKit::InlineBanner("Removed from list. File kept.",
            BMobileKit::B_TONE_INFO, new BMobileKit::MetalButton("undo", "Undo", new BMessage(kUndoRemove)));
        GetLayout()->AddView(fUndo);
        fUndo->Hide();
    }
    if (fWidth <= 0) fList->MakeFocus();
    AddToSubset(owner);
    if (fByItself) {
        BMessage leave(kLeaveByItself);
        fLeave = std::make_unique<BMessageRunner>(BMessenger(this), &leave, 5000000, 1);
    }
    DownloadList::Default().AddListener(BMessenger(this));
    Refresh();
}

DownloadsPanel::~DownloadsPanel()
{
    DownloadList::Default().RemoveListener(BMessenger(this));
}

void DownloadsPanel::Place()
{
    BSize size = GetLayout()->PreferredSize();
    const BRect screen = BScreen(this).Frame();
    if (fWidth > 0) size.width = std::min(fWidth, screen.Width() - 8);
    ResizeTo(size.width, size.height);
    float left = std::round(fWidth > 0 ? fAnchor.left : fAnchor.right - size.width);
    left = std::clamp(left, screen.left + 4, std::max(screen.left + 4, screen.right - size.width - 4));
    float top = std::round(fAnchor.bottom + 3);
    if (top + size.height > screen.bottom - 4) top = std::max(screen.top + 4, std::round(fAnchor.top - size.height - 3));
    MoveTo(left, top);
}

void DownloadsPanel::Refresh()
{
    auto entries = DownloadList::Default().Entries(fPrivate, fTor);
    if (fPending)
        std::erase_if(entries, [&](const auto& entry) { return entry.identifier == fPending; });
    if (entries.size() > kShownRows) entries.resize(kShownRows);
    // Icons are kept while a row stays, and made again when it finishes or
    // its file name arrives (after the download started).
    std::map<uint64, std::tuple<DownloadStatus::State, std::string, std::shared_ptr<BBitmap>>> icons;
    for (const auto& row : fList->Rows()) icons[row.entry.identifier] = {row.entry.state, row.entry.filename, row.icon};
    float displayScale = BWebKitDisplayScale();
    const int pixels = std::max(16, int(std::round(32 * FontScale() * std::max(1.0f, displayScale))));
    std::vector<Row> rows;
    bool finished = false;
    for (auto& entry : entries) {
        Row row;
        row.entry = entry;
        if (entry.state == DownloadStatus::State::Succeeded) {
            BEntry file(entry.path.c_str());
            row.missing = entry.path.empty() || !file.Exists();
        }
        if (entry.state != DownloadStatus::State::Active && entry.state != DownloadStatus::State::Paused) finished = true;
        auto known = icons.find(entry.identifier);
        if (known != icons.end() && std::get<0>(known->second) == entry.state && std::get<1>(known->second) == entry.filename
            && std::get<2>(known->second))
            row.icon = std::get<2>(known->second);
        else row.icon = FileIcon(entry, pixels);
        rows.push_back(std::move(row));
    }
    const float before = fList->ContentHeight();
    const size_t countBefore = fList->Rows().size();
    fList->SetRows(std::move(rows));
    fClear->SetEnabled(finished);
    if (fList->ContentHeight() != before || fList->Rows().size() != countBefore || IsHidden()) {
        fList->InvalidateLayout();
        Place();
    }
    // What is shown is no longer news.
    if (!IsHidden()) DownloadList::Default().MarkSeen(fPrivate, fTor);
}

void DownloadsPanel::Act(uint32 what, uint64 identifier)
{
    const auto entry = DownloadList::Default().Find(identifier);
    if (!entry) return;
    switch (what) {
    case kOpenDownload: {
        // A program, package, script or HTML file (#436): confirmed first,
        // naming where it came from (its SUMMIT:origin attribute) and
        // whether it can run (its executable bit).
        {
            BNode node(entry->path.c_str());
            BString origin;
            node.ReadAttrString("SUMMIT:origin", &origin);
            struct stat info {};
            const bool executable = node.GetStat(&info) == B_OK && S_ISREG(info.st_mode) && (info.st_mode & 0111);
            const std::string name = std::filesystem::path(entry->path).filename().string();
            if (!fTor && (RiskyToOpen(name) || executable)) {
                const std::string from = origin.Length() ? "It was downloaded from " + DisplayText(origin.String(), 120) + ".\n\n"
                    : std::string();
                auto* alert = new BAlert("Open download", ("\u201c" + DisplayText(name, 80) + "\u201d can run programs or "
                    "change your system when it is opened (a program, package, script or web page).\n\n" + from
                    + "Open it only if you trust where it came from.").c_str(),
                    "Cancel", "Open", nullptr, B_WIDTH_AS_USUAL, B_WARNING_ALERT);
                alert->SetShortcut(0, B_ESCAPE);
                if (alert->Go() != 1) return;
            }
        }
        if (fTor) {
            auto* alert = new BAlert("Open download",
                "Another application opens this file outside Tor. If the file loads anything from the internet (a "
                "document's images or fonts, a playlist, a media stream), it does so without Tor, which shows sites "
                "your real address.\n\nOpen it anyway?",
                "Cancel", "Open", nullptr, B_WIDTH_AS_USUAL, B_WARNING_ALERT);
            alert->SetShortcut(0, B_ESCAPE);
            if (alert->Go() != 1) return;
        }
        entry_ref ref;
        if (get_ref_for_path(entry->path.c_str(), &ref) == B_OK && be_roster->Launch(&ref) != B_OK) {
            // No application for its type: show it in Tracker instead.
            Act(kShowDownload, identifier);
            return;
        }
        PostMessage(B_QUIT_REQUESTED);
        break;
    }
    case kShowDownload: {
        BEntry file(entry->path.c_str());
        node_ref node;
        BEntry parent;
        entry_ref parentRef;
        if (!file.Exists() || file.GetNodeRef(&node) != B_OK || file.GetParent(&parent) != B_OK
            || parent.GetRef(&parentRef) != B_OK) break;
        // Tracker opens the folder and selects the file in it.
        BMessenger tracker("application/x-vnd.Be-TRAK");
        BMessage message(B_REFS_RECEIVED);
        message.AddRef("refs", &parentRef);
        message.AddData("nodeRefToSelect", B_RAW_TYPE, &node, sizeof(node_ref));
        tracker.SendMessage(&message);
        PostMessage(B_QUIT_REQUESTED);
        break;
    }
    case kCancelDownload: case kPauseDownload: {
        BMessage request(what == kCancelDownload ? kDownloadCancel : kDownloadPause);
        request.AddUInt64("identifier", identifier);
        be_app->PostMessage(&request);
        break;
    }
    case kResumeDownload: {
        // The application knows the download's engine context.
        BMessage resume(kDownloadResume);
        resume.AddUInt64("identifier", identifier);
        resume.AddMessenger("window", fOwner);
        be_app->PostMessage(&resume);
        break;
    }
    case kRetryDownload: {
        if (entry->CanContinue()) {
            Act(kResumeDownload, identifier);
            break;
        }
        // The address first asked for: a redirect's may have expired.
        const std::string& url = entry->requestURL.empty() ? entry->url : entry->requestURL;
        if (url.empty()) break;
        BMessage retry(kDownloadRetry);
        retry.AddString("url", url.c_str());
        // The window takes the old entry off the list.
        retry.AddUInt64("identifier", identifier);
        fOwner.SendMessage(&retry);
        break;
    }
    case kRemoveDownload:
        DownloadList::Default().Remove(identifier);
        break;
    case kCopyDownloadLink:
        if (const std::string& link = entry->requestURL.empty() ? entry->url : entry->requestURL; be_clipboard->Lock()) {
            be_clipboard->Clear();
            if (BMessage* clip = be_clipboard->Data())
                clip->AddData("text/plain", B_MIME_TYPE, link.data(), link.size());
            be_clipboard->Commit();
            be_clipboard->Unlock();
        }
        break;
    }
}

void DownloadsPanel::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kDownloadsChanged: Refresh(); break;
    case kLeaveByItself: {
        if (!fByItself) break;
        BPoint pointer;
        uint32 buttons = 0;
        get_mouse(&pointer, &buttons);
        if (!Frame().Contains(pointer) && !fList->Dragging()) {
            PostMessage(B_QUIT_REQUESTED);
            break;
        }
        BMessage leave(kLeaveByItself);
        fLeave = std::make_unique<BMessageRunner>(BMessenger(this), &leave, 1000000, 1);
        break;
    }
    case kDragEnded:
        // The focus went elsewhere during the drag (focus follows mouse).
        if (fWasActive && !IsActive()) WindowActivated(false);
        break;
    case kDownloadsPanelStay:
        fByItself = false;
        fLeave.reset();
        SetFlags(Flags() & ~B_AVOID_FOCUS);
        Activate();
        break;
    case kDeferRemove: {
        if (!fUndo || fPending || message->IsSourceRemote()) break;
        const auto entry = DownloadList::Default().Find(message->GetUInt64("identifier", 0));
        if (!entry || entry->privateBrowsing != fPrivate || entry->tor != fTor || entry->state != DownloadStatus::State::Succeeded) break;
        BMessage commit(kCommitRemove);
        commit.AddInt64("generation", ++fGeneration);
        if (BMessageRunner::StartSending(BMessenger(this), &commit, 6000000, 1) != B_OK) break;
        fPending = entry->identifier;
        fUndo->Show();
        Refresh();
        Place();
        break;
    }
    case kUndoRemove:
    case kCommitRemove: {
        if (!fPending || message->IsSourceRemote()) break;
        if (message->what == kCommitRemove) {
            if (message->GetInt64("generation", -1) != fGeneration) break;
            // Only finished entries. Removing a partial entry would discard its file.
            const auto entry = DownloadList::Default().Find(fPending);
            if (entry && entry->state == DownloadStatus::State::Succeeded)
                DownloadList::Default().Remove(fPending);
        }
        fPending = 0;
        fUndo->Hide();
        Refresh();
        Place();
        break;
    }
    case kClearDownloads: DownloadList::Default().ClearFinished(fPrivate, fTor); break;
    case kShowDownloads:
        fOwner.SendMessage(kShowDownloads);
        PostMessage(B_QUIT_REQUESTED);
        break;
    case kOpenDownload: case kShowDownload: case kCancelDownload: case kRetryDownload:
    case kRemoveDownload: case kCopyDownloadLink: case kPauseDownload: case kResumeDownload:
        Act(message->what, message->GetUInt64("identifier", 0));
        break;
    default: BWindow::MessageReceived(message);
    }
}

void DownloadsPanel::WindowActivated(bool active)
{
    BWindow::WindowActivated(active);
    if (active) {
        fWasActive = true;
        DownloadList::Default().MarkSeen(fPrivate, fTor);
    } else if (fWasActive && !fDeactivated && !fList->Dragging()) {
        // Like a menu: a click anywhere else closes it.
        fDeactivated = true;
        PostMessage(B_QUIT_REQUESTED);
    }
}

bool DownloadsPanel::QuitRequested()
{
    fMenusCancelled->store(true);
    BMessage closed(kDownloadsPanelClosed);
    closed.AddMessenger("panel", BMessenger(this));
    closed.AddBool("deactivated", fDeactivated);
    // The window may be waiting for this one to quit.
    fOwner.SendMessage(&closed, static_cast<BHandler*>(nullptr), 0);
    return true;
}
}
#endif
