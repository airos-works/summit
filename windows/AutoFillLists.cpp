#include "AutoFillLists.h"
#include "DialogLook.h"
#include "Browser.h"
#include "Menu.h"
#include "PanelDialog.h"
#include "Preferences.h"
#include "Sync.h"
#include "core/Address.h"
#include "core/AutoFill.h"
#include "core/LocalCards.h"
#include "core/SyncVault.h"
#include <commctrl.h>
#include <ctime>

namespace summit::win {
namespace {
constexpr const wchar_t* kNotSaved = L"Summit could not save this. Check the profile folder and the free space.";
constexpr const wchar_t* kNoCards = L"Windows could not open the saved cards. Try again; Summit has not changed them.";

std::string trimmed(const std::wstring& text) { return Trim(utf8(text)); }

// What the two lists have in common. A row is known by its id: Sync can
// change the addresses while the list is open.
class EntriesDialog : public PanelDialog {
protected:
    struct Entry { std::string id; std::wstring first, second; };
    virtual std::vector<Entry> entries() = 0;
    // The id of what was added or changed; empty when nothing was.
    virtual std::string edit(const std::string& id) = 0;
    virtual bool remove(const std::string& id) = 0;
    const wchar_t *label = L"", *columns[2] {}, *none = L"", *question = L"";

    std::string chosen() const
    {
        const int at = ListView_GetNextItem(item(List), -1, LVNI_SELECTED);
        return at >= 0 && at < int(shown.size()) ? shown[size_t(at)].id : std::string();
    }

private:
    enum { List = 10, Add, Edit, Remove, Status };

    HWND create() override
    {
        add(L"STATIC", label, 0, -1);
        const auto list = add(WC_LISTVIEWW, L"", WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, List);
        ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        LVCOLUMNW column { LVCF_TEXT };
        for (const auto* name : columns) {
            column.pszText = const_cast<wchar_t*>(name);
            ListView_InsertColumn(list, column.iSubItem, &column);
            ++column.iSubItem;
        }
        add(L"BUTTON", L"&Add…", WS_TABSTOP, Add);
        add(L"BUTTON", L"&Edit…", WS_TABSTOP, Edit);
        add(L"BUTTON", L"&Remove…", WS_TABSTOP, Remove);
        add(L"STATIC", L"", SS_NOPREFIX, Status);
        add(L"BUTTON", L"Close", WS_TABSTOP, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0); // Return comes to command()
        fill({});
        return shown.empty() ? item(Add) : list;
    }

    void fill(const std::string& select)
    {
        const auto list = item(List);
        const int before = std::max(0, ListView_GetNextItem(list, -1, LVNI_SELECTED));
        shown = entries();
        int at = std::min(before, int(shown.size()) - 1);
        ListView_DeleteAllItems(list);
        for (int row = 0; row < int(shown.size()); ++row) {
            auto& entry = shown[size_t(row)];
            LVITEMW made { LVIF_TEXT, row };
            made.pszText = entry.first.data();
            ListView_InsertItem(list, &made);
            ListView_SetItemText(list, row, 1, entry.second.data());
            if (entry.id == select) at = row;
        }
        if (at >= 0) {
            ListView_SetItemState(list, at, LVIS_FOCUSED | LVIS_SELECTED, LVIS_FOCUSED | LVIS_SELECTED);
            ListView_EnsureVisible(list, at, FALSE);
        }
        SetWindowTextW(item(Status), shown.empty() ? none : L"");
        for (int id : { Edit, Remove }) {
            if (shown.empty() && GetFocus() == item(id)) SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(item(Add)), TRUE);
            EnableWindow(item(id), !shown.empty());
        }
    }

    bool notify(const NMHDR& header) override
    {
        if (header.idFrom != List || header.code != NM_DBLCLK) return false;
        command(Edit, 0);
        return true;
    }

    void command(int id, int) override
    {
        if (id == IDOK) id = GetFocus() == item(List) ? int(Edit) : 0;
        const auto at = chosen();
        if (id == Add || (id == Edit && !at.empty())) {
            if (const auto saved = edit(id == Add ? std::string() : at); !saved.empty()) fill(saved);
        } else if (id == Remove && !at.empty()) {
            const auto row = std::ranges::find(shown, at, &Entry::id);
            if (!askQuestion(hwnd, question, row->first + (row->second.empty() ? L"" : L"\n" + row->second), L"Remove")) return;
            if (!remove(at)) showMessage(hwnd, kNotSaved, L"Summit", MB_ICONWARNING);
            fill({});
        }
    }

    void layout(int width, int height) override
    {
        const int margin = px(16), gap = px(8), inside = width - 2 * margin, button = px(30), line = px(20);
        const auto list = item(List);
        place(GetWindow(list, GW_HWNDPREV), margin, margin, inside, line);
        const int close = buttonWidth(IDCANCEL), y = height - margin - button;
        place(IDCANCEL, width - margin - close, y, close, button);
        int x = margin;
        for (int id : { Add, Edit, Remove }) {
            const int wide = buttonWidth(id);
            place(id, x, y, wide, button);
            x += wide + gap;
        }
        const int status = y - gap - line;
        place(Status, margin, status, inside, line);
        place(List, margin, margin + px(22), inside, status - margin - px(22) - px(4));
        const int room = inside - GetSystemMetricsForDpi(SM_CXVSCROLL, dpi) - 2 * GetSystemMetricsForDpi(SM_CXBORDER, dpi);
        ListView_SetColumnWidth(list, 0, room * 2 / 5);
        ListView_SetColumnWidth(list, 1, room - room * 2 / 5);
    }

    std::vector<Entry> shown;
};

class AddressesDialog final : public EntriesDialog {
public:
    explicit AddressesDialog(Application& app) : app(app)
    {
        label = L"A&ddresses";
        columns[0] = L"Name";
        columns[1] = L"Address";
        none = L"No address is saved. Sending a form with an address offers to save it.";
        question = L"Remove this address?";
    }

private:
    std::vector<Entry> entries() override
    {
        std::vector<Entry> rows;
        for (const auto& address : app.profile.autoFillAddresses)
            rows.push_back({ address.id, wide(DisplayText(autofill::AddressName(address), 200)), wide(DisplayText(autofill::AddressSummary(address), 400)) });
        return rows;
    }
    std::string edit(const std::string& id) override
    {
        auto& all = app.profile.autoFillAddresses;
        const auto found = std::ranges::find(all, id, &AutoFillAddress::id);
        AutoFillAddress address = id.empty() || found == all.end() ? AutoFillAddress {} : *found;
        const auto split = address.street.find('\n');
        auto rest = split == std::string::npos ? std::string() : address.street.substr(split + 1);
        for (auto& c : rest) if (c == '\n') c = ' ';
        const std::vector<FormField> fields {
            { L"&First name", wide(address.givenName), L"", 200 }, { L"&Last name", wide(address.familyName), L"", 200, {}, false, false, true },
            { L"&Organization", wide(address.organization), L"", 200 }, { L"&Street", wide(address.street.substr(0, split)), L"", 200 },
            { L"&More of the street", wide(rest), L"", 200 }, { L"&Postal code", wide(address.postalCode), L"", 40 },
            { L"&City", wide(address.city), L"", 200, {}, false, false, true }, { L"&Region", wide(address.region), L"", 200 }, { L"C&ountry", wide(address.country), L"", 100, {}, false, false, true },
            { L"&E-mail", wide(address.email), L"", 300 }, { L"&Telephone", wide(address.tel), L"", 60, {}, false, false, true } };
        const auto values = askForm(hwnd, id.empty() ? L"Add address" : L"Edit address", fields, L"Save", {}, nullptr, [](const std::vector<std::wstring>& typed) -> FormProblem {
            if (std::ranges::all_of(typed, [](const auto& value) { return trimmed(value).empty(); })) return { 0, L"Type a name or an address." };
            return {};
        });
        if (!values) return {};
        std::string* parts[] { &address.givenName, &address.familyName, &address.organization, &address.street, nullptr, &address.postalCode,
            &address.city, &address.region, &address.country, &address.email, &address.tel };
        for (size_t i = 0; i < std::size(parts); ++i) if (parts[i]) *parts[i] = trimmed((*values)[i]);
        if (const auto more = trimmed((*values)[4]); !more.empty()) address.street += "\n" + more;
        // Sync may have changed the list while the form was open.
        const auto now = std::ranges::find(all, id, &AutoFillAddress::id);
        if (id.empty() || now == all.end()) {
            address.id = autofill::NewID();
            address.added = std::time(nullptr);
            all.push_back(address);
        } else *now = address;
        app.schedule();
        return address.id;
    }
    bool remove(const std::string& id) override
    {
        std::erase_if(app.profile.autoFillAddresses, [&](const auto& address) { return address.id == id; });
        app.schedule();
        return true;
    }

    Application& app;
};

class CardsDialog final : public EntriesDialog {
public:
    explicit CardsDialog(LocalCards& cards) : cards(cards)
    {
        label = L"&Cards";
        columns[0] = L"Card";
        columns[1] = L"Name and expiry";
        none = L"No card is saved. Paying on a secure page offers to save the card.";
        question = L"Remove this card?";
    }

private:
    std::vector<Entry> entries() override
    {
        std::vector<AutoFillCard> all;
        std::vector<Entry> rows;
        if (!cards.List(all)) showMessage(hwnd, kNoCards, L"Summit", MB_ICONWARNING);
        for (const auto& card : all) {
            auto detail = card.name;
            if (const auto expiry = CardExpiry(card); !expiry.empty()) detail += (detail.empty() ? "" : ", ") + expiry;
            rows.push_back({ card.id, wide(MaskedCard(card)), wide(DisplayText(detail, 300)) });
        }
        WipeCards(all);
        return rows;
    }
    std::string edit(const std::string& id) override
    {
        std::vector<AutoFillCard> all;
        if (!cards.List(all)) {
            showMessage(hwnd, kNoCards, L"Summit", MB_ICONWARNING);
            return {};
        }
        AutoFillCard card;
        for (const auto& saved : all) if (!id.empty() && saved.id == id) card = saved;
        const bool isNew = card.id.empty();
        // The number of a saved card is not shown, and stays unless another is typed.
        const std::vector<FormField> fields { { L"Card &number", L"", isNew ? L"" : wide(MaskedCard(card)), 30 }, { L"N&ame on the card", wide(card.name), L"", 200 },
            { L"&Expiry", wide(CardExpiry(card)), L"MM/YYYY", 10 } };
        std::string saved;
        askForm(hwnd, isNew ? L"Add card" : L"Edit card", fields, L"Save", L"Summit never saves the security code.", nullptr, [&](const std::vector<std::wstring>& typed) -> FormProblem {
            auto next = card;
            if (const auto number = trimmed(typed[0]); isNew || !number.empty()) {
                next.number = CardNumberDigits(number);
                if (next.number.empty()) return { 0, L"This is not a card number." };
            }
            next.name = trimmed(typed[1]);
            next.month = next.year = 0;
            if (const auto expiry = trimmed(typed[2]); !expiry.empty()) {
                int month = 0, year = 0, end = 0;
                if (std::sscanf(expiry.c_str(), "%2d / %4d%n", &month, &year, &end) != 2 || size_t(end) != expiry.size() || month < 1 || month > 12)
                    return { 2, L"Type the month and the year, such as 04/2031." };
                if (year < 100) year += 2000;
                if (year < 2000 || year >= 2100) return { 2, L"Type the month and the year, such as 04/2031." };
                next.month = month;
                next.year = year;
            }
            if (next.id.empty()) next.id = autofill::NewID();
            const bool ok = cards.Save(next);
            sync::Erase(next.number);
            if (!ok) return { 0, kNotSaved };
            saved = next.id;
            return {};
        });
        sync::Erase(card.number);
        WipeCards(all);
        return saved;
    }
    bool remove(const std::string& id) override { return cards.Remove(id); }

    LocalCards& cards;
};
}

void showAddresses(HWND owner, Application& app)
{
    AddressesDialog(app).run(owner, L"Saved Addresses", 620, 380, true);
}

void showCards(HWND owner, Application& app)
{
    auto& cards = app.sync->cards();
    if (!cards.Unopenable()) {
        CardsDialog(cards).run(owner, L"Saved Cards", 560, 340, true);
        return;
    }
    if (!askQuestion(owner, L"Windows cannot open the saved cards any more", L"They are protected for a Windows account, and this is another one: the profile came from another computer or account, or the Windows password was reset from outside.\n\n"
            L"Summit can start a new list. The old file stays in the profile folder under another name.", L"Start a new list")) return;
    const auto kept = cards.SetAside();
    showMessage(owner, kept.empty() ? L"The old file could not be renamed, so nothing was changed." : (L"Cards can be saved again. The old file is now “" + kept.filename().wstring() + L"”.").c_str(),
        L"Summit", kept.empty() ? MB_ICONWARNING : MB_OK);
    refreshPreferences();
}
}
