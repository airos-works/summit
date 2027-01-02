#include "Palette.h"
#include "DialogLook.h"
#include "Menu.h"
#include "core/AddressField.h"
#include "core/Bangs.h"
#include "core/Commands.h"
#include "core/InternalPages.h"
#include "core/SpaceLock.h"
#include "core/Tor.h"
#include <commctrl.h>
#include <ctime>
#include <dwmapi.h>
#include <uxtheme.h>
#include <windowsx.h>

namespace summit::win {
namespace {
constexpr size_t kPages = 8;
constexpr int kVisibleRows = 12;

const wchar_t* glyph(PaletteRow::Kind kind)
{
    switch (kind) {
    case PaletteRow::Kind::Search: case PaletteRow::Kind::Bang: return L"\uE721";
    case PaletteRow::Kind::Page: return L"\uE81C";
    case PaletteRow::Kind::Bookmark: return L"\uE734";
    case PaletteRow::Kind::Tab: return L"\uE7C4";
    case PaletteRow::Kind::Command: return L"\uE756";
    case PaletteRow::Kind::Settings: return L"\uE713";
    case PaletteRow::Kind::Calculator: return L"\uE8EF";
    case PaletteRow::Kind::Create: return L"\uE710";
    case PaletteRow::Kind::Site: return L"\uE774";
    case PaletteRow::Kind::Space: return L"\uF168";
    case PaletteRow::Kind::Folder: return L"\uE8B7";
    }
    return L"\uE721";
}

std::vector<OpenTab> openTabs(const Window& window)
{
    std::vector<OpenTab> result;
    size_t position = 0;
    for (const auto& tab : window.tabs) {
        const auto space = utf8(window.spaceWords(*tab));
        if (space.empty()) ++position;
        if (tab.get() == window.tab() || tab->lockedAway()) continue;
        auto where = space.empty() ? "Tab " + std::to_string(position) : "Space " + space;
        if (auto* item = window.strip.Find(tab->id))
            if (auto* group = window.strip.FindGroup(item->group); group && !group->title.empty()) where += " · " + group->title;
        if (const auto words = containerWords(*tab); !words.empty()) where += " · " + utf8(words);
        auto title = tab->record.title;
        if (auto name = utf8(label(*tab)); name != title) title = title.empty() ? name : name + " — " + title;
        result.push_back({ tab->id, tab->record.url, title, where, {}, window.tab() && window.tab()->container != tab->container });
    }
    // Pins that have no tab here yet, after them (Pins.cpp).
    if (window.pinsOn())
        for (const auto& place : window.app.placedPins()) {
            const auto item = window.listed(window.pinKey(place.id));
            if (!item.key || item.tab || item.url.empty() || !spacelock::MayShow(window.app.profile, place)) continue;
            result.push_back({ item.key, item.url, utf8(item.title), place.space == kFavorites ? "Favorite"
                : "Space " + DisplayText(ResolveSpace(window.app.spaces(), place.space).space.name, 60) + " · Pinned" });
        }
    std::stable_sort(result.begin(), result.end(), [&](const auto& a, const auto& b) {
        const auto* first = window.findTab(a.id);
        const auto* second = window.findTab(b.id);
        return first && (!second || first->lastUsed > second->lastUsed);
    });
    return result;
}
}

Palette::~Palette()
{
    if (list) RemoveWindowSubclass(list, listProc, 1);
}

void Palette::create()
{
    list = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"LISTBOX", L"Suggestions",
        WS_POPUP | WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS,
        0, 0, 0, 0, window.hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
    const DWORD round = 2; // DWMWCP_ROUND, for DWMWA_WINDOW_CORNER_PREFERENCE (Windows 11)
    DwmSetWindowAttribute(list, 33, &round, sizeof(round));
    SetWindowSubclass(list, listProc, 1, reinterpret_cast<DWORD_PTR>(this));
    SetWindowSubclass(window.address, fieldProc, 1, reinterpret_cast<DWORD_PTR>(this));
}

int Palette::rowHeight() const { return window.px(34); }

void Palette::theme()
{
    if (!list) return;
    SetWindowTheme(list, window.dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    SendMessageW(list, LB_SETITEMHEIGHT, 0, rowHeight());
}

void Palette::hide()
{
    if (visible()) ShowWindow(list, SW_HIDE);
    selected = hovered = -1;
    rows.clear();
    fill = {};
    stopSearches();
}

void Palette::typed()
{
    if (window.filling || GetFocus() != window.address) return;
    const auto value = windowText(window.address);
    auto now = utf8(value);
    DWORD start = 0, end = 0;
    SendMessageW(window.address, EM_GETSEL, reinterpret_cast<WPARAM>(&start), reinterpret_cast<LPARAM>(&end));
    // Completed only while typing forward at the end, a character at a time:
    // not when deleting, pasting or composing (#664).
    const auto before = wide(text);
    const bool forward = !composing && value.size() > before.size() && value.size() - before.size() <= (before.empty() ? 1 : 2)
        && value.starts_with(before) && start == value.size() && end == start
        && (value.size() - before.size() == 1 || IS_HIGH_SURROGATE(value[before.size()]));
    text = std::move(now);
    build(forward);
    if (forward && !fill.Empty() && fill.text.size() > text.size() && fill.text.starts_with(text)) {
        const auto rest = wide(fill.text).substr(value.size());
        window.filling = true;
        SendMessageW(window.address, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(rest.c_str()));
        // The caret stays where the typing is.
        SendMessageW(window.address, EM_SETSEL, value.size() + rest.size(), value.size());
        window.filling = false;
    } else if (!fill.Empty()) build(false);
    auto typedHint = wide(site.Active() ? std::string() : site.Hint(utf8(windowText(window.address)), window.unrecorded(),
        [this](std::string_view word) { return window.app.profile.bookmarks.ResolveKeyword(word).has_value(); }));
    if (typedHint != hint) {
        hint = std::move(typedHint);
        window.layoutAddress();
        window.invalidate();
    }
}

void Palette::build(bool complete)
{
    rows.clear();
    selected = hovered = -1;
    fill = {};
    stopSearches();
    const auto trimmed = Trim(text);
    if (trimmed.empty() || text.size() > 512) {
        hide();
        return;
    }
    auto& profile = window.app.profile;
    const auto now = std::time(nullptr);
    static const std::vector<PageRecord> none;
    // Private and Tor windows do not show where ordinary ones have been.
    const auto& history = window.privateMode ? none : window.app.historyOf(window.tab()).history;
    if (site.Active()) {
        PaletteRow search;
        search.title = wide(DisplayText(trimmed, 200));
        search.detail = wide(site.Label());
        search.text = text;
        rows.push_back(std::move(search));
        for (const auto& item : SuggestPages(history, profile.bookmarks.Pages(), site.Host() + " " + trimmed, now, kPages))
            rows.push_back(row({ AddressRow::What::Page, item }));
        show();
        return;
    }
    const auto keyword = profile.bookmarks.ResolveKeyword(trimmed);
    auto matches = MatchAddress(history, profile.bookmarks.Pages(), text, now, kPages, complete && !keyword, profile.neverSuggest);
    if (!window.unrecorded() && !keyword) AddTypedRedirects(matches, window.app.historyOf(window.tab()).typedRedirects, text, kPages, complete, profile.neverSuggest);
    const auto provider = SuggestionSearchEngine(window.tor, window.unrecorded());
    if (!keyword) {
        AddEmailSite(matches, trimmed, kPages);
        const auto tabs = openTabs(window);
        AddOpenTabs(matches, tabs, trimmed, kPages);
        if (profile.openTabFirst) PreferOpenTab(matches, tabs, trimmed, kPages);
        if (window.pinsOn()) AddPlaces(matches, profile, trimmed, kPages, window.activeSpace().id);
    }
    fill = matches.fill;
    suggestSearches(matches);

    AddressListParts parts;
    parts.typed = trimmed;
    parts.matches = std::move(matches);
    if (!keyword && !trimmed.starts_with("!"))
        parts.commands = commands::Suggest(trimmed, { window.webPage(), window.privateMode, window.tor }, profile.commandPicks, now, 5,
            [this](std::string_view id) { return window.available(id); },
            [](std::string_view id) { return utf8(shortcutFor(id)); });
    if (keyword) parts.keyword = Suggestion { keyword->url, keyword->title, Suggestion::Kind::Bookmark };
    else {
        // As in go().
        if (const auto path = wide(trimmed); fs::path(path).is_absolute()) parts.address.url = fileURL(path);
        else if (const auto onion = summit::tor::OnionAddress(trimmed)) parts.address.url = *onion;
        if (parts.address.url.empty()) parts.address = window.resolve(trimmed);
        for (const auto& bang : bangs::Suggest(trimmed, 8))
            if (bang.fill != trimmed) parts.bangs.push_back({ bang.fill, "!" + bang.trigger, Suggestion::Kind::Search, 0, 0, bang.name + " · " + bang.host });
        if (!window.tor) parts.engines = SearchChoices(trimmed, window.unrecorded());
    }
    // What Tab does with the text, completed as the field will have it.
    parts.siteSearch = site.Hint(fill.Empty() ? trimmed : fill.text, window.unrecorded(), [&](std::string_view word) { return profile.bookmarks.ResolveKeyword(word).has_value(); });
    parts.provider = provider;
    parts.limit = kVisibleRows;
    for (const auto& item : AddressRows(std::move(parts))) rows.push_back(row(item));
    show();
}

PaletteRow Palette::row(const AddressRow& from) const
{
    using What = AddressRow::What;
    using Kind = PaletteRow::Kind;
    const auto& item = from.item;
    const auto trimmed = Trim(text);
    const auto address = wide(DisplayText(ShortAddress(item.url), 300));
    PaletteRow row;
    row.what = from.what;
    row.first = from.enter;
    row.text = text;
    switch (from.what) {
    case What::Go:
        row.kind = item.kind == Suggestion::Kind::Bookmark ? Kind::Bookmark : Kind::Site;
        row.title = L"Go to " + address;
        if (!item.title.empty()) row.detail = wide(DisplayText(item.title, 200));
        row.text = fill.Empty() ? trimmed : fill.text;
        row.typed = true;
        row.address = item.url;
        break;
    case What::Keyword:
        row.kind = Kind::Bookmark;
        row.title = item.title.empty() ? address : wide(DisplayText(item.title, 200));
        row.detail = L"Bookmark keyword · " + address;
        row.text = trimmed;
        row.typed = true;
        row.address = item.url;
        break;
    case What::Bang:
        row.kind = Kind::Bang;
        row.title = wide(item.title);
        if (const auto to = window.resolve(trimmed); to.search) row.detail = wide("Search " + from.engine.name + " · " + to.terms);
        else row.detail = L"Bang · " + address;
        row.text = trimmed;
        row.typed = true;
        break;
    case What::BangHint:
        row.kind = Kind::Bang;
        row.title = wide(item.title);
        row.detail = wide(item.label);
        row.text = item.url;
        break;
    case What::Search:
        row.title = wide(DisplayText(item.title, 200));
        row.detail = wide("Search " + from.engine.name);
        if (from.enter) {
            row.text = trimmed;
            row.typed = true;
        } else row.engine = from.engine.id;
        break;
    case What::Engine:
        // Once with another engine.
        row.title = wide("Search with " + from.engine.name);
        row.detail = wide(DisplayText(trimmed, 200));
        row.engine = from.engine.id;
        break;
    case What::SiteSearch:
        row.title = wide(item.title);
        row.shortcut = L"Tab";
        row.text = row.site = fill.Empty() ? trimmed : fill.text;
        break;
    case What::Suggested:
        row = searchRow(item);
        row.what = from.what;
        break;
    case What::Command:
        row.title = wide(item.title);
        if (item.kind == Suggestion::Kind::Calculator) {
            row.kind = Kind::Calculator;
            row.detail = wide("Enter copies " + item.url);
            row.result = item.url;
        } else if (item.kind == Suggestion::Kind::QuickCreate) {
            row.kind = Kind::Create;
            row.detail = address;
            row.text = item.url;
        } else {
            const auto* known = commands::Find(item.command);
            const bool settings = known && commands::OpensPreferences(*known);
            row.kind = settings ? Kind::Settings : Kind::Command;
            row.detail = settings ? L"Settings" : L"";
            row.shortcut = wide(item.label);
            row.command = item.command;
        }
        break;
    case What::Page:
        if (item.kind == Suggestion::Kind::Space || item.kind == Suggestion::Kind::PinFolder) {
            const bool folder = item.kind == Suggestion::Kind::PinFolder;
            row.kind = folder ? Kind::Folder : Kind::Space;
            row.title = wide(DisplayText(item.title, 200));
            row.detail = folder ? L"Folder of pinned tabs" + (item.label.empty() ? L"" : L" · " + wide(DisplayText(item.label, 60))) : std::wstring(L"Go to space");
            row.place = item.command;
            row.text = text; // the field keeps what was typed
            break;
        }
        if (item.tabID) {
            row.kind = Kind::Tab;
            row.title = wide(DisplayText(item.title.empty() ? ShortAddress(item.url) : item.title, 200));
            row.detail = wide("Switch to " + item.label);
            row.tab = item.tabID;
        } else {
            row.kind = item.kind == Suggestion::Kind::Bookmark ? Kind::Bookmark : item.kind == Suggestion::Kind::Site ? Kind::Site : Kind::Page;
            row.title = item.title.empty() ? address : wide(DisplayText(item.title, 200));
            if (address != row.title) row.detail = address;
        }
        row.text = item.url;
        break;
    }
    return row;
}

void Palette::show()
{
    if (rows.empty()) {
        hide();
        return;
    }
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    for (const auto& row : rows) addToList(row);
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    GetCursorPos(&pointer);
    place();
}

// The strings are what a screen reader says.
void Palette::addToList(const PaletteRow& row, int at)
{
    auto name = row.title;
    if (!row.detail.empty()) name += L", " + row.detail;
    if (!row.shortcut.empty()) name += L", " + row.shortcut;
    SendMessageW(list, LB_INSERTSTRING, WPARAM(at), reinterpret_cast<LPARAM>(name.c_str()));
}

void Palette::place()
{
    const auto& field = window.addressRect;
    POINT at { field.left, field.bottom + window.px(3) };
    ClientToScreen(window.hwnd, &at);
    MONITORINFO monitor { sizeof(monitor) };
    GetMonitorInfoW(MonitorFromWindow(window.hwnd, MONITOR_DEFAULTTONEAREST), &monitor);
    const int border = GetSystemMetricsForDpi(SM_CYBORDER, window.dpi) * 2;
    const int room = std::max<int>(1, (int(monitor.rcWork.bottom) - int(at.y) - border) / rowHeight());
    const int count = std::min<int>({ int(rows.size()), kVisibleRows, room });
    SetWindowPos(list, HWND_TOP, at.x, at.y, std::max<int>(window.addressInside() ? std::min(window.px(560), int(window.tabRow.right) - int(field.left) - window.px(8)) : window.px(320), field.right - field.left), count * rowHeight() + border,
        SWP_SHOWWINDOW | SWP_NOACTIVATE);
    InvalidateRect(list, nullptr, FALSE);
    // At once: until it is drawn it is white, and keys put its own painting off.
    UpdateWindow(list);
}

void Palette::select(int index)
{
    const auto old = selected;
    selected = index;
    SendMessageW(list, LB_SETCURSEL, WPARAM(index), 0);
    InvalidateRect(list, nullptr, FALSE);
    // The field shows the row, or again what was typed.
    window.fillAddress(wide(index >= 0 ? rows[index].text : text));
    SendMessageW(window.address, EM_SETSEL, WPARAM(-2), -1);
    const auto end = GetWindowTextLengthW(window.address);
    SendMessageW(window.address, EM_SETSEL, end, end);
    if (index >= 0 && index != old) {
        const auto& row = rows[index];
        window.announce(row.title + (row.detail.empty() ? L"" : L", " + row.detail) + (row.shortcut.empty() ? L"" : L", " + row.shortcut));
    }
}

bool Palette::move(unsigned key)
{
    if (!visible() || rows.empty()) return false;
    const int count = int(rows.size());
    int next = selected;
    switch (key) {
    case VK_DOWN: next = selected + 1 >= count ? -1 : selected + 1; break;
    case VK_UP: next = selected < 0 ? count - 1 : selected - 1; break;
    case VK_NEXT: next = std::min(count - 1, selected + 5); break;
    case VK_PRIOR: next = std::max(0, selected - 5); break;
    default: return false;
    }
    select(next);
    return true;
}

// What can be done with a suggested page (#1365): Shift+Delete, or its menu.
bool Palette::removePage(int index)
{
    if (!visible() || index < 0 || size_t(index) >= rows.size() || window.privateMode) return false;
    const auto& row = rows[size_t(index)];
    if (!row.page()) return false;
    // From the history that the rows are of.
    auto& app = window.app;
    const auto* tab = window.tab();
    const auto remove = [&](Profile& records) { return records.RemoveSuggestion(row.text); };
    if (!(tab && app.hasOwnHistory(tab->container) ? app.changeHistory(*tab, remove, true) : remove(app.profile))) return false;
    window.announce(L"Removed from history");
    rebuild();
    app.scheduleRemoval();
    return true;
}

// The list again for what was typed, without completing it: the page that went
// may be what the field was filled with.
void Palette::rebuild()
{
    const auto typed = text;
    window.fillAddress(wide(typed));
    const auto end = GetWindowTextLengthW(window.address);
    SendMessageW(window.address, EM_SETSEL, end, end);
    text = typed;
    build(false);
}

void Palette::rowMenu(int index, POINT screen)
{
    if (index < 0 || size_t(index) >= rows.size() || window.privateMode || !rows[size_t(index)].page()) return;
    const auto url = rows[size_t(index)].text;
    const auto host = AddressHost(url);
    PopupMenu menu;
    menu.add(L"&Remove from history\tShift+Del", [this, index, url] {
        if (size_t(index) < rows.size() && rows[size_t(index)].text == url) removePage(index);
    }, std::ranges::any_of(window.app.historyOf(window.tab()).history, [&](const auto& page) { return page.url == url; }));
    menu.add(L"&Never suggest this site", [this, url] {
        if (!window.app.profile.NeverSuggest(url)) return;
        window.announce(L"This site is no longer suggested");
        rebuild();
        window.app.schedule();
    }, !host.empty());
    menu.show(window.hwnd, screen);
}

bool Palette::escape()
{
    if (!visible()) return false;
    const auto typed = text;
    hide();
    window.fillAddress(wide(typed));
    const auto end = GetWindowTextLengthW(window.address);
    SendMessageW(window.address, EM_SETSEL, end, end);
    return true;
}

void Palette::accept(Where where, bool word)
{
    if (visible() && selected >= 0) {
        choose(selected, where);
        return;
    }
    const auto now = utf8(windowText(window.address));
    // Not what was filled in after the typed letters.
    if (word && !site.Active())
        if (const auto url = WordAddress(!fill.Empty() && now == fill.text ? text : now); !url.empty()) {
            go(url, where);
            return;
        }
    if (site.Active()) {
        const auto url = site.URL(now);
        open(url, where, false);
        return;
    }
    // The first row, as long as the field holds what it was made for.
    if (visible() && !rows.empty() && rows.front().first && now == (fill.Empty() ? text : fill.text)) {
        choose(0, where);
        return;
    }
    // The completion's own address: with the scheme it was visited with.
    if (!fill.Empty() && now == fill.text) {
        const auto url = fill.url;
        open(url, where, true);
        return;
    }
    go(now, where);
}

void Palette::choose(int index, Where where)
{
    if (index < 0 || size_t(index) >= rows.size()) return;
    const auto row = rows[index];
    if (!row.result.empty()) {
        copyText(window.hwnd, wide(row.result));
        hide();
        window.editing = false;
        window.leaveAddress();
        window.showToast(L"Copied " + wide(row.result) + L".");
        return;
    }
    if (row.typed) {
        // The completion's own address: with the scheme it was visited with.
        if (!fill.Empty() && !row.address.empty()) open(row.address, where, true);
        else go(row.text, where);
        return;
    }
    if (!row.site.empty()) {
        enterSite(row.site);
        return;
    }
    if (!row.command.empty()) {
        run(row.command);
        return;
    }
    if (!row.place.empty()) {
        hide();
        window.editing = false;
        window.leaveAddress();
        window.showPlace(row.place, row.kind == PaletteRow::Kind::Folder);
        return;
    }
    if (row.tab) {
        hide();
        window.editing = false;
        if (window.listed(row.tab).key) window.selectTab(row.tab);
        window.leaveAddress();
        return;
    }
    if (site.Active() && row.kind == PaletteRow::Kind::Search) {
        const auto url = site.URL(row.text);
        open(url, where, false);
        return;
    }
    if (!row.engine.empty()) {
        // The first search row is the provider in use here.
        const auto terms = Trim(row.text);
        auto url = window.tor ? summit::tor::kTorSearchPrefix + PercentEncode(terms) : SearchOnce(row.engine, terms, window.unrecorded());
        if (url.empty()) url = SearchURL(terms, window.unrecorded());
        open(url, where, false);
        return;
    }
    if (row.page()) open(row.text, where, false, row.detail.empty() ? std::string() : utf8(row.title));
    else go(row.text, where);
}

void Palette::run(const std::string& id)
{
    auto& profile = window.app.profile;
    if (!window.unrecorded()) {
        commands::RecordPick(profile.commandPicks, Trim(text), id, std::time(nullptr));
        window.app.schedule();
    }
    hide();
    window.editing = false;
    window.leaveAddress();
    window.standInTyped = false;
    window.runCommand(id);
}

void Palette::go(const std::string& value, Where where)
{
    const auto trimmed = Trim(value);
    if (trimmed.empty()) return;
    if (const auto path = wide(trimmed); fs::path(path).is_absolute())
        if (auto file = fileURL(path); !file.empty()) {
            open(file, where, false);
            return;
        }
    if (auto keyword = window.app.profile.bookmarks.ResolveKeyword(trimmed)) {
        open(keyword->url, where, false);
        return;
    }
    if (auto onion = summit::tor::OnionAddress(trimmed)) {
        // Onion sites open only through Tor (#609).
        if (window.tor) open(*onion, where, false);
        else if (showMessage(window.hwnd, L"This is an onion site, which opens only through Tor. Open it in a Tor window?",
                     L"Summit", MB_YESNO | MB_ICONQUESTION, L"&Open in Tor window", L"Cancel") == IDYES) {
            if (auto* other = window.app.open(true, nullptr, true)) other->navigate(*onion);
        }
        return;
    }
    const auto result = window.resolve(trimmed);
    std::string http;
    if (result.error.empty()) open(window.typedAddress(result, http), where, !result.search && result.bang.empty(), {}, http);
    else showMessage(window.hwnd, wide(result.error).c_str(), L"Summit", MB_ICONWARNING);
}

bool Palette::wouldSearch(const std::string& value) const
{
    const auto trimmed = Trim(value);
    if (fs::path(wide(trimmed)).is_absolute() || window.app.profile.bookmarks.ResolveKeyword(trimmed) || summit::tor::OnionAddress(trimmed)) return false;
    const auto result = window.resolve(trimmed);
    return result.error.empty() && (result.search || !result.bang.empty());
}

// The field's menu: what Windows' own has for text, and Paste and go (#1370).
void Palette::fieldMenu(POINT screen)
{
    const auto field = window.address;
    SetFocus(field);
    if (screen.x == -1 && screen.y == -1) {
        RECT area;
        GetWindowRect(field, &area);
        screen = { area.left, area.bottom };
    }
    DWORD start = 0, end = 0;
    SendMessageW(field, EM_GETSEL, WPARAM(&start), LPARAM(&end));
    const auto length = GetWindowTextLengthW(field);
    // One line: an address that was broken into several is joined, words are not.
    const auto copied = clipboardText(field);
    std::wstring joined, spaced;
    for (const auto c : copied) {
        if (c != L'\r' && c != L'\n') joined += c, spaced += c;
        else if (!spaced.empty() && spaced.back() != L' ') spaced += L' ';
    }
    const bool usable = !Trim(utf8(joined)).empty() && joined.size() <= 65536;
    const bool search = usable && wouldSearch(utf8(joined));
    const auto text = utf8(search ? spaced : joined);
    const auto send = [field](UINT message, WPARAM w = 0, LPARAM l = 0) { return [=] { SendMessageW(field, message, w, l); }; };
    PopupMenu menu;
    menu.add(L"&Undo\tCtrl+Z", send(EM_UNDO), SendMessageW(field, EM_CANUNDO, 0, 0));
    menu.separator();
    menu.add(L"Cu&t\tCtrl+X", send(WM_CUT), start != end);
    menu.add(L"&Copy\tCtrl+C", send(WM_COPY), start != end);
    menu.add(L"&Paste\tCtrl+V", send(WM_PASTE), !copied.empty());
    menu.add(search ? L"Paste and &search" : L"Paste and &go", [this, text] {
        leaveSite();
        go(text, Where::Here);
    }, usable);
    menu.add(L"&Delete\tDel", send(WM_CLEAR), start != end);
    menu.separator();
    menu.add(L"Select &all\tCtrl+A", send(EM_SETSEL, 0, -1), length && (start || int(end) < length));
    hide();
    menu.show(window.hwnd, screen);
}

void Palette::open(const std::string& url, Where where, bool typed, const std::string& title, const std::string& http)
{
    if (url.empty()) return;
    hide();
    if (where == Where::Here || url.starts_with("summit:")) {
        const auto id = window.tab()->id;
        window.navigate(url);
        if (auto* tab = window.findTab(id)) tab->typedHttp = http;
        // Where an address leads in a container, ordinary tabs are not told.
        if (typed && !window.unrecorded() && !window.tab()->container) window.app.typedWatch.Typed(id, url, int64_t(GetTickCount64()));
        return;
    }
    PageRecord record;
    record.url = url;
    record.title = title;
    window.editing = false;
    // A new tab of the person's own: not after its opener's tabs.
    if (auto* tab = window.open(std::move(record), where == Where::NewTab, nullptr, nullptr, window.tab()->container)) tab->typedHttp = http;
    window.leaveAddress();
}

bool Palette::enterSite()
{
    if (selected >= 0 && rows[selected].site.empty()) return false;
    return enterSite(selected >= 0 ? rows[selected].site : utf8(windowText(window.address)));
}

bool Palette::enterSite(const std::string& typed)
{
    if (site.Active() || !site.Enter(typed, window.unrecorded(),
            [this](std::string_view word) { return window.app.profile.bookmarks.ResolveKeyword(word).has_value(); })) return false;
    hide();
    text.clear();
    hint.clear();
    window.fillAddress(L"");
    window.layoutAddress();
    window.invalidate();
    window.announce(wide(site.Label()));
    return true;
}

bool Palette::backspace()
{
    if (!site.Active()) return false;
    const auto typed = site.Typed();
    if (!site.Backspace(GetWindowTextLengthW(window.address) == 0)) return false;
    text = typed;
    window.fillAddress(wide(typed));
    const auto end = GetWindowTextLengthW(window.address);
    SendMessageW(window.address, EM_SETSEL, end, end);
    window.layoutAddress();
    window.invalidate();
    return true;
}

void Palette::leaveSite()
{
    text.clear();
    if (!site.Active() && hint.empty()) return;
    site.Leave();
    hint.clear();
    window.layoutAddress();
    window.invalidate();
}

void Palette::draw(const DRAWITEMSTRUCT& item)
{
    if (item.itemID == UINT(-1) || item.itemID >= rows.size()) return;
    const auto& row = rows[item.itemID];
    const auto color = window.colors();
    const int width = item.rcItem.right - item.rcItem.left, height = item.rcItem.bottom - item.rcItem.top;
    auto memory = CreateCompatibleDC(item.hDC);
    auto bitmap = CreateCompatibleBitmap(item.hDC, width, height);
    auto old = SelectObject(memory, bitmap);
    SetBkMode(memory, TRANSPARENT);
    Painter painter { memory };
    const RECT whole { 0, 0, width, height };
    painter.fill(whole, color.input);
    const int index = int(item.itemID);
    // What Enter does without choosing looks chosen.
    const bool chosen = index == selected || (selected < 0 && !index && row.first);
    if (chosen || index == hovered) {
        RECT inside = whole;
        InflateRect(&inside, -window.px(4), -window.px(1));
        painter.fill(inside, chosen ? mix(color.input, color.accent, window.dark ? 32 : 18) : mix(color.input, color.ink, 7), window.px(5));
        if (chosen) painter.fill({ inside.left, inside.top + window.px(8), inside.left + window.px(3), inside.bottom - window.px(8) }, color.accent, window.px(1));
    }
    const int side = window.px(16);
    HBITMAP picture = row.page() || row.tab || !row.address.empty() ? siteIcon(row.address.empty() ? row.text : row.address, side, window.unrecorded()) : nullptr;
    if (picture) painter.icon(picture, side, window.px(14), (height - side) / 2);
    else painter.text({ window.px(8), 0, window.px(36), height }, window.icons, chosen ? color.accent : color.soft, glyph(row.kind));
    int right = width - window.px(14);
    if (!row.shortcut.empty()) {
        const int wide = painter.width(window.smallFont, row.shortcut);
        painter.text({ right - wide, 0, right, height }, window.smallFont, color.soft, row.shortcut.c_str(), DT_RIGHT);
        right -= wide + window.px(12);
    }
    const int left = window.px(42), room = right - left;
    int titled = painter.width(window.font, row.title);
    const int detailed = row.detail.empty() ? 0 : painter.width(window.smallFont, row.detail) + window.px(18);
    // A long title leaves the detail at least a third.
    if (detailed) titled = std::min(titled, std::max(room - detailed, room * 2 / 3));
    titled = std::min(titled, room);
    painter.text({ left, 0, left + titled + 1, height }, window.font, color.ink, row.title.c_str(), DT_LEFT);
    if (detailed && room - titled > window.px(40))
        painter.text({ left + titled + window.px(14), 0, right, height }, window.smallFont,
            row.page() ? color.accent : color.soft, row.detail.c_str(), DT_LEFT);
    BitBlt(item.hDC, item.rcItem.left, item.rcItem.top, width, height, memory, 0, 0, SRCCOPY);
    SelectObject(memory, old);
    DeleteObject(bitmap);
    DeleteDC(memory);
}

LRESULT CALLBACK Palette::listProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<Palette*>(data);
    auto rowAt = [&] {
        const auto hit = SendMessageW(hwnd, LB_ITEMFROMPOINT, 0, l);
        return HIWORD(hit) || LOWORD(hit) >= self.rows.size() ? -1 : int(LOWORD(hit));
    };
    switch (msg) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_TIMER:
        if (self.askSearches(w)) return 0;
        break;
    case WM_MOUSEMOVE: {
        // A list that opens under a resting pointer chooses nothing.
        POINT now {};
        GetCursorPos(&now);
        if (now.x == self.pointer.x && now.y == self.pointer.y) return 0;
        self.pointer = { -1, -1 };
        if (const int row = rowAt(); row != self.hovered) {
            self.hovered = row;
            InvalidateRect(hwnd, nullptr, FALSE);
            TRACKMOUSEEVENT tracking { sizeof(tracking), TME_LEAVE, hwnd };
            TrackMouseEvent(&tracking);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        self.hovered = -1;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    // The list box would take the focus from the field.
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_MBUTTONDOWN: return 0;
    case WM_LBUTTONUP: case WM_MBUTTONUP: {
        const bool behind = msg == WM_MBUTTONUP || GetKeyState(VK_CONTROL) < 0;
        self.choose(rowAt(), behind ? GetKeyState(VK_SHIFT) < 0 ? Where::NewTab : Where::Behind : Where::Here);
        return 0;
    }
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: return 0;
    case WM_RBUTTONUP: {
        POINT at { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        ClientToScreen(hwnd, &at);
        self.rowMenu(rowAt(), at);
        return 0;
    }
    case WM_NCPAINT: {
        const auto result = DefSubclassProc(hwnd, msg, w, l);
        if (auto dc = GetWindowDC(hwnd)) {
            RECT frame {};
            GetWindowRect(hwnd, &frame);
            OffsetRect(&frame, -frame.left, -frame.top);
            const auto color = self.window.colors();
            Painter { dc }.frame(frame, mix(color.input, color.ink, 25), 1);
            ReleaseDC(hwnd, dc);
        }
        return result;
    }
    }
    return DefSubclassProc(hwnd, msg, w, l);
}

LRESULT CALLBACK Palette::fieldProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<Palette*>(data);
    const auto& drawn = self.window.siteDrawn;
    if (msg == WM_PAINT && !drawn.empty() && GetFocus() != hwnd) {
        // The host where the address has no room (Window::showSite).
        PAINTSTRUCT ps;
        const auto dc = BeginPaint(hwnd, &ps);
        RECT client, place;
        GetClientRect(hwnd, &client);
        SendMessageW(hwnd, EM_GETRECT, 0, reinterpret_cast<LPARAM>(&place));
        const auto brush = SendMessageW(GetParent(hwnd), WM_CTLCOLOREDIT, reinterpret_cast<WPARAM>(dc), reinterpret_cast<LPARAM>(hwnd));
        FillRect(dc, &client, reinterpret_cast<HBRUSH>(brush));
        const auto old = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(hwnd, WM_GETFONT, 0, 0)));
        DrawTextW(dc, drawn.c_str(), int(drawn.size()), &place, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_CONTEXTMENU) return self.fieldMenu({ GET_X_LPARAM(l), GET_Y_LPARAM(l) }), 0;
    if (msg == WM_SETFOCUS && !drawn.empty()) InvalidateRect(hwnd, nullptr, TRUE);
    if (msg == WM_IME_STARTCOMPOSITION) self.composing = true;
    else if (msg == WM_IME_ENDCOMPOSITION) self.composing = false;
    else if (msg == WM_NCDESTROY) RemoveWindowSubclass(hwnd, fieldProc, 1);
    return DefSubclassProc(hwnd, msg, w, l);
}
}
