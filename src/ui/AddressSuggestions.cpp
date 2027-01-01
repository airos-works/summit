#include "AddressSuggestions.h"
#include "FontSize.h"
#include "core/AddressField.h"
#include "Messages.h"
#include <Bitmap.h>
#include <Screen.h>
#include <View.h>
#include <Window.h>
#include <String.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace summit {
namespace {

rgb_color Mix(rgb_color a, rgb_color b, float amount)
{
    auto channel = [&](uint8 x, uint8 y) { return static_cast<uint8>(x + (y - x) * amount); };
    return make_color(channel(a.red, b.red), channel(a.green, b.green), channel(a.blue, b.blue));
}

class ListView final : public BView {
public:
    explicit ListView(BMessenger owner)
        : BView("suggestions", B_WILL_DRAW | B_FRAME_EVENTS), fOwner(owner)
    {
        SetViewColor(B_TRANSPARENT_COLOR);
    }

    void SetRows(std::vector<SuggestionRow> rows, int32 selected)
    {
        fRows = std::move(rows);
        fSelected = selected;
        fHovered = -1;
        Invalidate();
    }
    int32 Hovered() const { return fHovered; }
    void SetHovered(int32 hovered)
    {
        fHovered = hovered;
        Invalidate();
    }
    void SetSelected(int32 selected)
    {
        if (selected == fSelected) return;
        fSelected = selected;
        Invalidate();
    }
    float RowHeight()
    {
        font_height height;
        GetFontHeight(&height);
        return std::max(16.0f * IconScale(), std::ceil(height.ascent + height.descent)) + std::ceil(be_plain_font->Size() * 0.7f);
    }
    float IconScale() const { return std::max(1.0f, be_plain_font->Size() / 12.0f); }

    void Draw(BRect) override
    {
        const rgb_color background = ui_color(B_DOCUMENT_BACKGROUND_COLOR);
        const rgb_color text = ui_color(B_DOCUMENT_TEXT_COLOR);
        const rgb_color selectedBackground = ui_color(B_LIST_SELECTED_BACKGROUND_COLOR);
        const rgb_color selectedText = ui_color(B_LIST_SELECTED_ITEM_TEXT_COLOR);
        const rgb_color link = ui_color(B_LINK_TEXT_COLOR);
        const float rowHeight = RowHeight();
        const float padding = std::ceil(be_plain_font->Size() * 0.6f);
        const float iconSize = std::round(16 * IconScale());
        font_height height;
        GetFontHeight(&height);
        SetHighColor(background);
        FillRect(Bounds());
        SetDrawingMode(B_OP_ALPHA);
        for (int32 i = 0; i < static_cast<int32>(fRows.size()); ++i) {
            const auto& row = fRows[i];
            BRect frame(Bounds().left, i * rowHeight, Bounds().right, (i + 1) * rowHeight - 1);
            const bool selected = i == fSelected;
            if (selected || i == fHovered) {
                SetHighColor(selected ? selectedBackground : Mix(background, selectedBackground, 0.35f));
                FillRect(frame);
            }
            const float iconLeft = frame.left + padding;
            const float iconTop = frame.top + std::floor((rowHeight - iconSize) / 2);
            BRect iconFrame(iconLeft, iconTop, iconLeft + iconSize - 1, iconTop + iconSize - 1);
            if (row.icon) {
                SetDrawingMode(B_OP_ALPHA);
                DrawBitmap(row.icon.get(), row.icon->Bounds(), iconFrame, B_FILTER_BITMAP_BILINEAR);
            } else {
                DrawGlyph(row.kind, iconFrame, selected ? selectedText : Mix(background, text, 0.55f));
            }
            const float baseline = frame.top + std::floor((rowHeight + height.ascent - height.descent) / 2);
            float x = iconFrame.right + padding;
            float right = frame.right - padding;
            // A command's keys, at the end as in a menu (#631).
            if (!row.shortcut.empty()) {
                const float width = StringWidth(row.shortcut.c_str());
                SetHighColor(selected ? Mix(selectedText, selectedBackground, 0.25f) : Mix(background, text, 0.55f));
                DrawString(row.shortcut.c_str(), BPoint(right - width, baseline));
                right -= width + padding * 2;
            }
            std::string title = row.title.empty() ? row.detail : row.title;
            if (!row.runs.empty()) {
                // An extension's styled description: matches bold, dim text
                // dimmer, addresses in the link colour.
                const float limit = x + std::max(0.0f, (right - x) * 0.65f);
                BFont plain;
                GetFont(&plain);
                for (const auto& run : row.runs) {
                    if (x >= limit) break;
                    BFont font(plain);
                    if (run.style & SuggestionRow::Run::Match) font.SetFace(B_BOLD_FACE);
                    SetFont(&font, B_FONT_FACE);
                    BString piece(run.text.c_str());
                    TruncateString(&piece, B_TRUNCATE_END, limit - x);
                    SetHighColor(selected ? selectedText
                        : run.style & SuggestionRow::Run::URL ? link
                        : run.style & SuggestionRow::Run::Dim ? Mix(background, text, 0.55f) : text);
                    DrawString(piece.String(), BPoint(x, baseline));
                    x += StringWidth(piece.String());
                }
                SetFont(&plain, B_FONT_FACE);
            } else {
                BString shown(title.c_str());
                TruncateString(&shown, B_TRUNCATE_END, std::max(0.0f, (right - x) * (row.title.empty() ? 1 : 0.65f)));
                SetHighColor(selected ? selectedText : text);
                DrawString(shown.String(), BPoint(x, baseline));
                x += StringWidth(shown.String());
            }
            if (!row.title.empty() && !row.detail.empty() && x < right) {
                BString detail = (std::string(" — ") + row.detail).c_str();
                TruncateString(&detail, B_TRUNCATE_END, right - x);
                SetHighColor(selected ? Mix(selectedText, selectedBackground, 0.25f)
                    : row.kind == SuggestionRow::Kind::Search || row.kind == SuggestionRow::Kind::Command
                        || row.kind == SuggestionRow::Kind::Space || row.kind == SuggestionRow::Kind::PinFolder
                        || row.kind == SuggestionRow::Kind::Calculator ? Mix(background, text, 0.55f) : link);
                DrawString(detail.String(), BPoint(x, baseline));
            }
        }
        SetHighColor(Mix(background, text, 0.3f));
        StrokeRect(Bounds());
    }

    void MouseMoved(BPoint where, uint32 transit, const BMessage*) override
    {
        const int32 row = transit == B_EXITED_VIEW || transit == B_OUTSIDE_VIEW ? -1 : RowAt(where);
        if (row == fHovered) return;
        fHovered = row;
        Invalidate();
    }
    void MouseDown(BPoint where) override
    {
        const int32 row = RowAt(where);
        if (row < 0) return;
        if (Window()->CurrentMessage()->GetInt32("buttons", 0) == B_SECONDARY_MOUSE_BUTTON) {
            if (!fRows[row].avoidable) return;
            BMessage menu(kSuggestionMenu);
            menu.AddString("url", fRows[row].url.c_str());
            menu.AddBool("removable", fRows[row].removable);
            menu.AddPoint("where", ConvertToScreen(where));
            fOwner.SendMessage(&menu);
            return;
        }
        BMessage chosen(kSuggestionChosen);
        chosen.AddInt32("index", row);
        chosen.AddInt64("tabID", fRows[row].tabID);
        chosen.AddString("engineID", fRows[row].engineID.c_str());
        chosen.AddString("command", fRows[row].command.c_str());
        chosen.AddString("fill", fRows[row].fill.c_str());
        chosen.AddString("url", fRows[row].url.c_str());
        fOwner.SendMessage(&chosen);
    }

private:
    int32 RowAt(BPoint where)
    {
        const int32 row = static_cast<int32>(where.y / RowHeight());
        return where.y >= 0 && row < static_cast<int32>(fRows.size()) ? row : -1;
    }
    // A clock for history, a star for bookmarks, a magnifier for a search,
    // a prompt for a command, an equals sign for the calculator, a ring with a
    // dot for a space, a folder for a folder of pinned tabs.
    void DrawGlyph(SuggestionRow::Kind kind, BRect frame, rgb_color color)
    {
        SetHighColor(color);
        SetPenSize(std::max(1.0f, IconScale()));
        const BPoint center(frame.left + frame.Width() / 2, frame.top + frame.Height() / 2);
        const float radius = frame.Width() / 2 - 1;
        switch (kind) {
        case SuggestionRow::Kind::Search:
            StrokeEllipse(BPoint(center.x - radius * 0.2f, center.y - radius * 0.2f), radius * 0.6f, radius * 0.6f);
            StrokeLine(BPoint(center.x + radius * 0.25f, center.y + radius * 0.25f), BPoint(center.x + radius, center.y + radius));
            break;
        case SuggestionRow::Kind::Bookmark: {
            BPoint points[10];
            for (int i = 0; i < 10; ++i) {
                const float angle = -M_PI / 2 + i * M_PI / 5;
                const float r = i % 2 ? radius * 0.45f : radius;
                points[i] = BPoint(center.x + r * std::cos(angle), center.y + r * std::sin(angle));
            }
            StrokePolygon(points, 10);
            break;
        }
        case SuggestionRow::Kind::Extension:
            // A puzzle-like square with a plus: an extension's suggestion.
            StrokeRoundRect(frame.InsetByCopy(1, 1), 2, 2);
            StrokeLine(BPoint(center.x - radius * 0.45f, center.y), BPoint(center.x + radius * 0.45f, center.y));
            StrokeLine(BPoint(center.x, center.y - radius * 0.45f), BPoint(center.x, center.y + radius * 0.45f));
            break;
        case SuggestionRow::Kind::Command:
            StrokeRoundRect(frame.InsetByCopy(1, 1), 2, 2);
            StrokeLine(BPoint(center.x - radius * 0.5f, center.y - radius * 0.4f), BPoint(center.x - radius * 0.1f, center.y));
            StrokeLine(BPoint(center.x - radius * 0.1f, center.y), BPoint(center.x - radius * 0.5f, center.y + radius * 0.4f));
            StrokeLine(BPoint(center.x + radius * 0.05f, center.y + radius * 0.4f), BPoint(center.x + radius * 0.5f, center.y + radius * 0.4f));
            break;
        case SuggestionRow::Kind::Calculator:
            StrokeLine(BPoint(center.x - radius * 0.6f, center.y - radius * 0.3f), BPoint(center.x + radius * 0.6f, center.y - radius * 0.3f));
            StrokeLine(BPoint(center.x - radius * 0.6f, center.y + radius * 0.3f), BPoint(center.x + radius * 0.6f, center.y + radius * 0.3f));
            break;
        case SuggestionRow::Kind::Site:
            // A globe: a site that was not visited yet.
            StrokeEllipse(center, radius * 0.85f, radius * 0.85f);
            StrokeEllipse(center, radius * 0.38f, radius * 0.85f);
            StrokeLine(BPoint(center.x - radius * 0.85f, center.y), BPoint(center.x + radius * 0.85f, center.y));
            break;
        case SuggestionRow::Kind::Space:
            // As in the sidebar's row of spaces.
            StrokeEllipse(center, radius * 0.85f, radius * 0.85f);
            FillEllipse(center, radius * 0.35f, radius * 0.35f);
            break;
        case SuggestionRow::Kind::PinFolder: {
            const BRect body(center.x - radius * 0.9f, center.y - radius * 0.45f, center.x + radius * 0.9f, center.y + radius * 0.75f);
            StrokeRoundRect(body, 1.5f, 1.5f);
            StrokeLine(body.LeftTop(), BPoint(body.left + radius * 0.2f, body.top - radius * 0.3f));
            StrokeLine(BPoint(body.left + radius * 0.2f, body.top - radius * 0.3f), BPoint(center.x - radius * 0.1f, body.top - radius * 0.3f));
            StrokeLine(BPoint(center.x - radius * 0.1f, body.top - radius * 0.3f), BPoint(center.x + radius * 0.1f, body.top));
            break;
        }
        case SuggestionRow::Kind::Visit:
        case SuggestionRow::Kind::History:
            StrokeEllipse(center, radius * 0.85f, radius * 0.85f);
            StrokeLine(center, BPoint(center.x, center.y - radius * 0.55f));
            StrokeLine(center, BPoint(center.x + radius * 0.4f, center.y));
            break;
        }
        SetPenSize(1);
    }

    BMessenger fOwner;
    std::vector<SuggestionRow> fRows;
    int32 fSelected = -1;
    int32 fHovered = -1;
};
}

class AddressSuggestions::ListWindow final : public BWindow {
public:
    explicit ListWindow(BWindow* owner)
        : BWindow(BRect(0, 0, 100, 100), "Suggestions", B_NO_BORDER_WINDOW_LOOK, B_FLOATING_SUBSET_WINDOW_FEEL,
              B_AVOID_FOCUS | B_NOT_MOVABLE | B_NOT_CLOSABLE | B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_NOT_RESIZABLE
                  | B_WILL_ACCEPT_FIRST_CLICK | B_ASYNCHRONOUS_CONTROLS)
    {
        fView = new ListView(BMessenger(owner));
        fView->SetResizingMode(B_FOLLOW_ALL);
        fView->ResizeTo(Bounds().Width(), Bounds().Height());
        AddChild(fView);
        AddToSubset(owner);
        // Run the window hidden, so later calls only need its lock.
        Hide();
        Show();
    }
    ListView* View() const { return fView; }

private:
    ListView* fView;
};

AddressSuggestions::AddressSuggestions(BWindow* owner)
    : fOwner(owner)
{
}

AddressSuggestions::~AddressSuggestions()
{
    if (fWindow && fWindow->Lock()) fWindow->Quit();
}

void AddressSuggestions::Update(BRect field, std::vector<SuggestionRow> rows)
{
    int32 hovered = -1;
    const int32 selected = fSelected;
    if (fShowing && fWindow && fWindow->Lock()) {
        hovered = fWindow->View()->Hovered();
        fWindow->Unlock();
    }
    std::vector<size_t> held;
    for (const int32 row : { hovered, selected }) if (row >= 0 && size_t(row) < fRows.size()) held.push_back(row);
    if (held.empty()) {
        Show(field, std::move(rows));
        return;
    }
    // By what each puts in the field.
    auto keys = [](const std::vector<SuggestionRow>& from) {
        std::vector<Suggestion> list;
        for (const auto& row : from) list.push_back({ row.fill, row.title });
        return list;
    };
    std::vector<SuggestionRow> placed;
    for (const auto& entry : HoldRows(keys(fRows), keys(rows), held, std::max(rows.size(), *std::max_element(held.begin(), held.end()) + 1))) {
        auto same = [&](const SuggestionRow& row) { return row.fill == entry.url; };
        auto found = std::find_if(rows.begin(), rows.end(), same);
        if (found != rows.end()) placed.push_back(*found);
        else if (found = std::find_if(fRows.begin(), fRows.end(), same); found != fRows.end()) placed.push_back(*found);
    }
    Show(field, std::move(placed));
    if (selected >= 0) Select(selected);
    if (hovered >= 0 && fWindow && fWindow->Lock()) {
        fWindow->View()->SetHovered(hovered);
        fWindow->Unlock();
    }
}

void AddressSuggestions::Show(BRect field, std::vector<SuggestionRow> rows)
{
    if (rows.empty()) {
        Hide();
        return;
    }
    if (static_cast<int32>(rows.size()) > kMaximumRows) rows.resize(kMaximumRows);
    Place(field, std::move(rows));
}

void AddressSuggestions::InsertSearches(BRect field, std::vector<SuggestionRow> rows, size_t place)
{
    if (!fShowing || rows.empty() || !fWindow || !fWindow->Lock()) return;
    const int32 selected = fSelected, hovered = fWindow->View()->Hovered();
    auto all = fRows;
    const auto held = std::max(selected, hovered);
    if (place > all.size() || (held >= 0 && size_t(held) >= place)) place = all.size();
    all.insert(all.begin() + place, std::make_move_iterator(rows.begin()), std::make_move_iterator(rows.end()));
    Place(field, std::move(all));
    if (selected >= 0) Select(selected);
    if (hovered >= 0) fWindow->View()->SetHovered(hovered);
    fWindow->Unlock();
}

void AddressSuggestions::Place(BRect field, std::vector<SuggestionRow> rows)
{
    fRows = rows;
    fSelected = -1;
    if (!fWindow) fWindow = new ListWindow(fOwner);
    if (!fWindow->Lock()) return;
    auto* view = fWindow->View();
    const float height = view->RowHeight() * rows.size();
    view->SetRows(std::move(rows), fSelected);
    // Under the field, as wide as it, kept on the field's screen.
    BRect screen = BScreen(fOwner).Frame();
    float width = std::max(field.Width(), Scaled(360));
    float left = std::clamp(field.left, screen.left, std::max(screen.left, screen.right - width));
    fWindow->MoveTo(left, field.bottom + 2);
    fWindow->ResizeTo(width, height);
    if (fWindow->IsHidden()) fWindow->Show();
    fWindow->Unlock();
    fShowing = true;
}

void AddressSuggestions::Hide()
{
    fRows.clear();
    fSelected = -1;
    if (!fShowing || !fWindow) {
        fShowing = false;
        return;
    }
    fShowing = false;
    if (!fWindow->Lock()) return;
    if (!fWindow->IsHidden()) fWindow->Hide();
    fWindow->View()->SetRows({}, -1);
    fWindow->Unlock();
}

void AddressSuggestions::Select(int32 index)
{
    if (index < -1 || index >= static_cast<int32>(fRows.size())) index = -1;
    fSelected = index;
    if (fWindow && fWindow->Lock()) {
        fWindow->View()->SetSelected(index);
        fWindow->Unlock();
    }
}

std::vector<SuggestionRow::Run> OmniboxMarkup(const std::string& description)
{
    std::vector<SuggestionRow::Run> runs;
    int match = 0, dim = 0, url = 0;
    std::string pending;
    auto style = [&] {
        return uint8_t((match ? SuggestionRow::Run::Match : 0) | (dim ? SuggestionRow::Run::Dim : 0)
            | (url ? SuggestionRow::Run::URL : 0));
    };
    auto flush = [&] {
        if (pending.empty()) return;
        if (!runs.empty() && runs.back().style == style()) runs.back().text += pending;
        else runs.push_back({pending, style()});
        pending.clear();
    };
    for (size_t i = 0; i < description.size();) {
        const char c = description[i];
        if (c == '<') {
            const size_t end = description.find('>', i);
            if (end == std::string::npos) { pending += description.substr(i); break; }
            std::string tag = description.substr(i + 1, end - i - 1);
            const bool closing = !tag.empty() && tag[0] == '/';
            if (closing) tag.erase(0, 1);
            if (!tag.empty() && tag.back() == '/') tag.pop_back();
            flush();
            int* counter = tag == "match" ? &match : tag == "dim" ? &dim : tag == "url" ? &url : nullptr;
            if (counter) *counter = std::max(0, *counter + (closing ? -1 : 1));
            i = end + 1;
            continue;
        }
        if (c == '&') {
            static const std::pair<const char*, char> entities[] = {
                {"&lt;", '<'}, {"&gt;", '>'}, {"&amp;", '&'}, {"&quot;", '"'}, {"&apos;", '\''}};
            bool replaced = false;
            for (const auto& [name, value] : entities) {
                if (description.compare(i, std::strlen(name), name) == 0) {
                    pending += value;
                    i += std::strlen(name);
                    replaced = true;
                    break;
                }
            }
            if (replaced) continue;
        }
        pending += c;
        ++i;
    }
    flush();
    return runs;
}
}
