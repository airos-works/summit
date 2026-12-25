#include "Passwords.h"
#include "DialogLook.h"
#include "Browser.h"
#include "IdentityCheck.h"
#include "MainThread.h"
#include "Menu.h"
#include "PanelDialog.h"
#include "Preferences.h"
#include "Sync.h"
#include "core/Address.h"
#include "core/BrowserImport.h"
#include "core/OwnConnections.h"
#include "core/OwnRequest.h"
#include "core/PasswordReport.h"
#include "core/SyncVault.h"
#include <commctrl.h>
#include <commdlg.h>
#include <ctime>
#include <sddl.h>
#include <shlwapi.h>
#include <thread>

namespace summit::win {
namespace {
constexpr const wchar_t* kNoStore = L"Windows could not open the saved sign-ins. Try again; Summit has not changed them.";
constexpr UINT kCopied = 30 * 1000, kShown = 60 * 1000;

void wipe(std::wstring& text) { SecureZeroMemory(text.data(), text.size() * sizeof(wchar_t)); text.clear(); }
void wipe(std::vector<sync::Login>& logins)
{
    for (auto& login : logins) sync::Erase(login.password);
    logins.clear();
}

std::wstring siteText(const std::string& origin)
{
    return wide(DisplayText(origin.starts_with("https://") ? std::string_view(origin).substr(8) : std::string_view(origin), 200));
}

std::wstring countText(size_t count, const wchar_t* one, const wchar_t* many) { return std::to_wstring(count) + L" " + (count == 1 ? one : many); }

class SignInsDialog final : public PanelDialog {
public:
    explicit SignInsDialog(Application& app) : app(app), store(app.sync->store()), check(app.sync->hello()) { }
    // False when the store cannot be opened.
    bool read() { return store.Summaries(all); }

private:
    enum { Find = 10, List, Secret, Show, Copy, Edit, Remove, Status };
    enum Column { Site, User, Kind };

    HWND create() override
    {
        add(L"STATIC", L"&Search", 0, -1);
        const auto find = add(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, Find, WS_EX_CLIENTEDGE);
        SendMessageW(find, EM_SETLIMITTEXT, 200, 0);
        setCue(find, L"Site or user name");
        add(L"STATIC", L"Si&gn-ins", 0, -1);
        const auto list = add(WC_LISTVIEWW, L"", WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, List);
        ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        LVCOLUMNW column { LVCF_TEXT };
        for (const auto* name : { L"Site", L"User name", L"Kind" }) {
            column.pszText = const_cast<wchar_t*>(name);
            ListView_InsertColumn(list, column.iSubItem, &column);
            ++column.iSubItem;
        }
        add(L"STATIC", L"&Password", 0, -1);
        setCue(add(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL | ES_READONLY, Secret, WS_EX_CLIENTEDGE), L"Hidden. Windows asks who you are before it is shown.");
        add(L"BUTTON", L"S&how", WS_TABSTOP, Show);
        add(L"BUTTON", L"&Copy password", WS_TABSTOP, Copy);
        add(L"BUTTON", L"&Edit…", WS_TABSTOP, Edit);
        add(L"BUTTON", L"&Remove…", WS_TABSTOP, Remove);
        add(L"STATIC", L"", SS_NOPREFIX, Status);
        add(L"BUTTON", L"Close", WS_TABSTOP, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0); // Return comes to command()
        std::ranges::sort(all, {}, [](const auto& entry) { return std::tuple(siteText(entry.site), entry.user, entry.id); });
        fill();
        return find;
    }

    const sync::SignInSummary* chosen() const
    {
        const int at = ListView_GetNextItem(item(List), -1, LVNI_SELECTED);
        return at >= 0 && at < int(shown.size()) ? &all[shown[size_t(at)]] : nullptr;
    }

    static std::wstring kind(const sync::SignInSummary& entry)
    {
        if (entry.id.empty()) return L"Password";
        std::wstring text = entry.backedUp ? L"Passkey, backed up" : entry.eligible ? L"Passkey" : L"Passkey, only here";
        const std::time_t created = entry.created / 1000000;
        std::tm time {};
        wchar_t date[72] {};
        if (created && !localtime_s(&time, &created) && std::wcsftime(date, std::size(date), L", %x", &time)) text += date;
        return text;
    }

    void fill()
    {
        const auto list = item(List);
        const auto wanted = wide(Trim(utf8(windowText(item(Find)))));
        const int before = std::max(0, ListView_GetNextItem(list, -1, LVNI_SELECTED));
        filling = true;
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(list);
        shown.clear();
        for (size_t i = 0; i < all.size(); ++i) {
            auto site = siteText(all[i].site), user = wide(DisplayText(all[i].user, 200)), type = kind(all[i]);
            if (!wanted.empty() && !StrStrIW(site.c_str(), wanted.c_str()) && !StrStrIW(user.c_str(), wanted.c_str())) continue;
            if (user.empty()) user = L"(none)";
            const int row = int(shown.size());
            LVITEMW made { LVIF_TEXT, row };
            made.pszText = site.data();
            ListView_InsertItem(list, &made);
            ListView_SetItemText(list, row, User, user.data());
            ListView_SetItemText(list, row, Kind, type.data());
            shown.push_back(i);
        }
        if (!shown.empty()) {
            const int at = std::min(before, int(shown.size()) - 1);
            ListView_SetItemState(list, at, LVIS_FOCUSED | LVIS_SELECTED, LVIS_FOCUSED | LVIS_SELECTED);
            ListView_EnsureVisible(list, at, FALSE);
        }
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);
        filling = false;
        say(all.empty() ? L"No password or passkey is saved. Signing in to a site offers to save its password."
            : shown.empty() ? L"Nothing found." : countText(shown.size(), L"sign-in", L"sign-ins"));
        hide();
    }

    void say(const std::wstring& text) { if (windowText(item(Status)) != text) SetWindowTextW(item(Status), text.c_str()); }

    void enable(int id, bool on)
    {
        if (!on && GetFocus() == item(id)) SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(item(List)), TRUE);
        EnableWindow(item(id), on);
    }

    void hide()
    {
        KillTimer(hwnd, 1);
        if (GetWindowTextLengthW(item(Secret))) SetWindowTextW(item(Secret), L"");
        SetWindowTextW(item(Show), L"S&how");
        const auto* entry = chosen();
        const bool password = entry && entry->id.empty();
        for (int id : { Show, Copy, Edit }) enable(id, password);
        enable(Remove, entry);
    }

    std::wstring unsafe(const std::wstring& text) const
    {
        return check.unprotected() ? L"No Windows password is set: anyone at this computer can see these." : text;
    }

    void timer(UINT_PTR) override { hide(); }

    bool notify(const NMHDR& header) override
    {
        if (header.idFrom != List || header.code != LVN_ITEMCHANGED || filling) return false;
        if (reinterpret_cast<const NMLISTVIEW&>(header).uChanged & LVIF_STATE) hide();
        return true;
    }

    // The chosen password, after Windows said that it is the person.
    bool secret(const wchar_t* reason, sync::Login& found)
    {
        const auto* entry = chosen();
        if (!entry || !entry->id.empty()) return false;
        const auto origin = entry->site, user = entry->user;
        if (!check.confirm(hwnd, reason)) return false;
        std::vector<sync::Login> logins;
        const bool opened = store.LoginsFor(origin, logins);
        bool there = false;
        for (auto& login : logins) {
            if (login.user != user) continue;
            found = login;
            there = true;
        }
        wipe(logins);
        if (!opened) showMessage(hwnd, kNoStore, L"Summit", MB_ICONWARNING);
        else if (!there) {
            again();
            say(L"That password is no longer saved.");
        }
        return there;
    }

    void again()
    {
        if (!read()) showMessage(hwnd, kNoStore, L"Summit", MB_ICONWARNING);
        std::ranges::sort(all, {}, [](const auto& entry) { return std::tuple(siteText(entry.site), entry.user, entry.id); });
        fill();
    }

    void edit()
    {
        sync::Login login;
        if (!secret(L"Edit a saved password", login)) return;
        const auto origin = login.origin, user = login.user;
        std::vector<FormField> fields { { L"&User name", wide(user) }, { L"&Password", wide(login.password), L"", 16384, {}, true } };
        sync::Erase(login.password);
        auto values = askForm(hwnd, L"Edit sign-in", fields, L"Save", siteText(origin), nullptr, [&](const std::vector<std::wstring>& typed) -> FormProblem {
            sync::Login after { origin, utf8(typed[0]), utf8(typed[1]) };
            if (after.password.empty()) return { 1, L"Type a password, or use Remove." };
            std::vector<sync::Login> logins;
            const bool opened = store.LoginsFor(origin, logins);
            const bool taken = after.user != user && std::ranges::any_of(logins, [&](const auto& other) { return other.user == after.user; });
            wipe(logins);
            if (taken) return { 0, L"This site has another sign-in with that name." };
            const bool saved = opened && store.Change(origin, user, after);
            sync::Erase(after.password);
            return saved ? FormProblem {} : FormProblem { 1, L"Summit could not save this. Check the profile folder and the free space." };
        });
        wipe(fields[1].value);
        if (!values) return;
        for (auto& value : *values) wipe(value);
        again();
        say(L"Saved.");
    }

    void remove()
    {
        const auto* entry = chosen();
        if (!entry) return;
        const auto item = *entry;
        const auto status = app.sync->service().GetStatus();
        std::wstring text = item.id.empty() ? L"The password" : L"The passkey";
        if (!item.user.empty()) text += L" of " + wide(DisplayText(item.user, 100));
        text += L" for " + siteText(item.site) + L" is deleted.";
        if (!item.id.empty()) text += L" The site may have no other way for you to sign in.";
        if (status.connected && status.categories & (item.id.empty() ? sync::Logins : sync::Passkeys)) text += L" It also goes from your other devices with the next sync.";
        if (!askQuestion(hwnd, item.id.empty() ? L"Remove this password?" : L"Remove this passkey?", text, L"Remove")) return;
        const bool gone = store.Forget(item);
        again();
        say(gone ? L"Removed." : L"Summit could not remove it.");
    }

    void command(int id, int code) override
    {
        if (id == IDOK) id = GetFocus() == item(List) ? int(Show) : 0;
        switch (id) {
        case Find:
            if (code == EN_CHANGE) fill();
            break;
        case Show: {
            if (GetWindowTextLengthW(item(Secret))) return hide();
            sync::Login login;
            if (!secret(L"Show a saved password", login)) return;
            auto text = wide(login.password);
            sync::Erase(login.password);
            SetWindowTextW(item(Secret), text.c_str());
            wipe(text);
            SetWindowTextW(item(Show), L"&Hide");
            SetTimer(hwnd, 1, kShown, nullptr);
            say(unsafe(L"Shown for a minute."));
            SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(item(Secret)), TRUE);
            break;
        }
        case Copy: {
            sync::Login login;
            if (!secret(L"Copy a saved password", login)) return;
            auto text = wide(login.password);
            sync::Erase(login.password);
            copySecret(hwnd, text);
            wipe(text);
            say(unsafe(L"Copied for 30 seconds."));
            break;
        }
        case Edit: edit(); break;
        case Remove: remove(); break;
        }
    }

    void layout(int width, int height) override
    {
        const int margin = px(16), gap = px(8), inside = width - 2 * margin, button = px(30), line = px(20), label = px(68);
        const auto list = item(List);
        place(GetWindow(item(Find), GW_HWNDPREV), margin, margin + px(5), label, line);
        place(Find, margin + label, margin, inside - label, px(28));
        const int close = buttonWidth(IDCANCEL);
        int y = height - margin - button;
        place(IDCANCEL, width - margin - close, y, close, button);
        place(Status, margin, y + px(5), inside - close - gap, line);
        y -= px(10) + button;
        int x = margin + label;
        for (int id : { Show, Copy, Edit, Remove }) {
            const int wide = buttonWidth(id);
            place(id, x, y, wide, button);
            x += wide + gap;
        }
        y -= gap + px(28);
        place(GetWindow(item(Secret), GW_HWNDPREV), margin, y + px(5), label, line);
        place(Secret, margin + label, y, inside - label, px(28));
        y -= px(12);
        const int top = margin + px(38);
        place(GetWindow(list, GW_HWNDPREV), margin, top, label, line);
        place(List, margin, top + px(22), inside, y - top - px(22));
        if (!std::exchange(placed, true)) ListView_EnsureVisible(list, 0, FALSE);
        const int room = inside - GetSystemMetricsForDpi(SM_CXVSCROLL, dpi) - 2 * GetSystemMetricsForDpi(SM_CXBORDER, dpi), type = px(170);
        ListView_SetColumnWidth(list, Site, (room - type) / 2);
        ListView_SetColumnWidth(list, User, room - type - (room - type) / 2);
        ListView_SetColumnWidth(list, Kind, type);
    }

    Application& app;
    sync::LocalSignIns& store;
    IdentityCheck check;
    std::vector<sync::SignInSummary> all;
    std::vector<size_t> shown;
    bool filling = false, placed = false;
};

// Readable by this user and the system only, before anything is in it.
bool writePrivate(const fs::path& path, std::string_view text)
{
    HANDLE token = nullptr;
    BYTE data[SECURITY_MAX_SID_SIZE + sizeof(TOKEN_USER)];
    DWORD size = 0;
    LPWSTR sid = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    const bool known = GetTokenInformation(token, TokenUser, data, sizeof(data), &size) && ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(data)->User.Sid, &sid);
    CloseHandle(token);
    if (!known) return false;
    const auto rules = L"D:P(A;;FA;;;" + std::wstring(sid) + L")(A;;FA;;;SY)";
    LocalFree(sid);
    SECURITY_ATTRIBUTES security { sizeof(security) };
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(rules.c_str(), SDDL_REVISION_1, &security.lpSecurityDescriptor, nullptr)) return false;
    auto temporary = path;
    temporary += L".new";
    const auto file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, &security, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    LocalFree(security.lpSecurityDescriptor);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(file, text.data(), DWORD(text.size()), &written, nullptr) && written == text.size() && FlushFileBuffers(file);
    CloseHandle(file);
    ok = ok && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok) DeleteFileW(temporary.c_str());
    return ok;
}

DWORD copied = 0; // the clipboard's number when a secret went there
UINT_PTR copiedTimer = 0;

// Have I Been Pwned's list for the first 5 characters of a hash.
std::optional<std::string> askRange(const std::string& prefix, std::string& error, const std::stop_token& stop)
{
    struct Answer { std::string text; const std::stop_token& stop; } answer { {}, stop };
    network::OwnRequest request("https://api.pwnedpasswords.com/range/" + prefix);
    if (!request) {
        error = "libcurl did not start";
        return std::nullopt;
    }
    request.TimeLimit(std::chrono::seconds(10));
    auto* headers = curl_slist_append(nullptr, "Add-Padding: true");
    curl_easy_setopt(request.Handle(), CURLOPT_HTTPHEADER, headers);
    request.Body(+[](char* data, size_t size, size_t count, void* out) -> size_t {
        auto& answer = *static_cast<Answer*>(out);
        if (answer.stop.stop_requested() || answer.text.size() > 4 * 1024 * 1024) return 0;
        answer.text.append(data, size * count);
        return size * count;
    }, &answer);
    const auto result = request.Perform();
    curl_slist_free_all(headers);
    if (result == CURLE_OK && request.Status() == 200) return std::move(answer.text);
    error = result != CURLE_OK ? request.Error() : "the server answered " + std::to_string(request.Status());
    return std::nullopt;
}
}

void copySecret(HWND owner, const std::wstring& text)
{
    if (text.empty() || !OpenClipboard(owner)) return;
    EmptyClipboard();
    const auto put = [](UINT format, const void* data, size_t bytes) {
        auto memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (!memory) return;
        std::memcpy(GlobalLock(memory), data, bytes);
        GlobalUnlock(memory);
        if (!SetClipboardData(format, memory)) GlobalFree(memory);
    };
    // First, so that no one takes the text without them.
    const DWORD no = 0;
    for (const auto* name : { L"ExcludeClipboardContentFromMonitorProcessing", L"CanIncludeInClipboardHistory", L"CanUploadToCloudClipboard" })
        put(RegisterClipboardFormatW(name), &no, sizeof(no));
    put(CF_UNICODETEXT, text.c_str(), (text.size() + 1) * sizeof(wchar_t));
    CloseClipboard();
    copied = GetClipboardSequenceNumber();
    if (copiedTimer) KillTimer(nullptr, copiedTimer);
    copiedTimer = SetTimer(nullptr, 0, kCopied, [](HWND, UINT, UINT_PTR, DWORD) { forgetCopiedSecret(); });
}

void forgetCopiedSecret()
{
    if (copiedTimer) KillTimer(nullptr, std::exchange(copiedTimer, 0));
    if (!copied) return;
    // Something else was copied since: that stays.
    if (GetClipboardSequenceNumber() == copied && OpenClipboard(nullptr)) {
        EmptyClipboard();
        CloseClipboard();
    }
    copied = 0;
}

void showSignIns(HWND owner, Application& app)
{
    if (app.sync->store().Unopenable()) return startNewSignIns(owner, app);
    SignInsDialog dialog(app);
    if (!dialog.read()) {
        showMessage(owner, kNoStore, L"Summit", MB_ICONWARNING);
        return;
    }
    dialog.run(owner, L"Saved sign-ins", 640, 480, true);
}

void startNewSignIns(HWND owner, Application& app)
{
    if (!app.sync->store().Unopenable()) return;
    if (!askQuestion(owner, L"Windows cannot open the saved sign-ins any more", L"They are protected for a Windows account, and this is another one: the profile came from another computer or account, or the Windows password was reset from outside.\n\n"
            L"Summit can start a new list. The old file stays in the profile folder under another name. If you use Summit Sync for passwords, they come back with the next sync.", L"Start a new list")) return;
    const auto kept = app.sync->store().SetAside();
    const auto status = app.sync->service().GetStatus();
    const auto text = kept.empty() ? std::wstring(L"The old file could not be renamed, so nothing was changed.")
        : (status.connected && status.locked ? L"Unlock Summit Sync to save sign-ins again" : L"New sign-ins are saved again") + std::wstring(L". The old file is now “") + kept.filename().wstring() + L"”.";
    showMessage(owner, text.c_str(), L"Summit", kept.empty() ? MB_ICONWARNING : MB_OK);
    refreshPreferences();
}

void importPasswords(HWND owner, Application& app)
{
    std::wstring path(32768, L'\0');
    OPENFILENAMEW panel { sizeof(panel) };
    panel.hwndOwner = owner;
    panel.lpstrTitle = L"Import passwords";
    panel.lpstrFilter = L"Password export\0*.csv\0All files\0*.*\0";
    panel.lpstrFile = path.data();
    panel.nMaxFile = DWORD(path.size());
    panel.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&panel)) return;
    constexpr size_t limit = 16 * 1024 * 1024;
    std::string text, error;
    if (FILE* file = _wfopen(path.c_str(), L"rb")) {
        text.resize(limit + 1);
        text.resize(std::fread(text.data(), 1, text.size(), file));
        if (std::ferror(file)) error = "The file could not be read.";
        std::fclose(file);
    } else error = "The file could not be read.";
    if (text.size() > limit) error = "The file is too large for a password export.";
    importing::Imported read;
    std::wstring said;
    if (error.empty() && importing::ReadPasswordsCSV(text, read, error)) {
        sync::LocalSignIns::Added count;
        if (!app.sync->store().Add(read.logins, count)) said = L"Nothing was imported: Windows could not open the saved sign-ins, or they could not be written.";
        else {
            said = L"Imported " + countText(count.added, L"password.", L"passwords.");
            if (count.kept) said += L" " + countText(count.kept, L"account was", L"accounts were") + L" saved already and stays as it is.";
            if (count.refused) said += L" " + countText(count.refused, L"entry", L"entries") + L" could not be used.";
            for (const auto& note : read.notes) said += L" " + wide(note);
            said += L"\n\nThe file still holds the passwords in clear text. Delete it when you no longer need it.";
        }
    }
    sync::Erase(text);
    wipe(read.logins);
    showMessage(owner, said.empty() ? wide(error).c_str() : said.c_str(), L"Import passwords", said.empty() ? MB_ICONWARNING : MB_OK);
}

void exportPasswords(HWND owner, Application& app)
{
    if (!askQuestion(owner, L"Export passwords?", L"The file holds your passwords in clear text: anyone who gets it, and every program you run, can read them. Delete it when you no longer need it.", L"Export")) return;
    if (!IdentityCheck(app.sync->hello()).confirm(owner, L"Export the saved passwords")) return;
    std::wstring name = L"Summit passwords.csv";
    name.resize(32768);
    OPENFILENAMEW panel { sizeof(panel) };
    panel.hwndOwner = owner;
    panel.lpstrFile = name.data();
    panel.nMaxFile = DWORD(name.size());
    panel.lpstrTitle = L"Export passwords";
    panel.lpstrFilter = L"Password export\0*.csv\0";
    panel.lpstrDefExt = L"csv";
    panel.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_NOREADONLYRETURN | OFN_DONTADDTORECENT;
    if (!GetSaveFileNameW(&panel)) return;
    std::vector<sync::Login> logins;
    if (!app.sync->store().All(logins)) {
        showMessage(owner, kNoStore, L"Summit", MB_ICONWARNING);
        return;
    }
    const auto count = logins.size();
    auto text = PasswordsCSV(std::move(logins));
    const bool written = writePrivate(fs::path(name.c_str()), text);
    sync::Erase(text);
    showMessage(owner, written ? (L"Exported " + countText(count, L"password.", L"passwords.")).c_str() : L"The file could not be written.", L"Export passwords", written ? MB_OK : MB_ICONWARNING);
}

void checkPasswords(HWND owner, Application& app)
{
    // One at a time; it ends before Summit does.
    static bool running = false;
    static std::jthread worker;
    if (running) return;
    const bool allowed = OwnConnectionAllowed("password-check");
    bool breaches = false;
    if (!askQuestion(owner, L"Check passwords", std::wstring(L"Summit looks for weak passwords and for those used on more than one site. That stays on this computer.")
            + (allowed ? L"\n\nIt can also ask Have I Been Pwned (haveibeenpwned.com) which are known from data breaches. Only the first 5 characters of each password’s SHA-1 hash are sent, never the password or the site."
                       : L"\n\nThe breach check is off in Summit’s own connections."), L"Check", allowed ? L"Also look for them in &data breaches" : nullptr, &breaches)) return;
    std::vector<sync::Login> logins;
    if (!app.sync->store().All(logins)) {
        showMessage(owner, kNoStore, L"Summit", MB_ICONWARNING);
        return;
    }
    running = true;
    worker = std::jthread([logins = std::move(logins), breaches](std::stop_token stop) mutable {
        AskRange ask;
        if (breaches) ask = [&stop](const std::string& prefix, std::string& error) { return askRange(prefix, error, stop); };
        auto report = PasswordReport(logins, ask, [&stop] { return stop.stop_requested(); });
        wipe(logins);
        onMain([report = std::move(report)] {
            running = false;
            const auto window = preferencesWindow();
            showMessage(window ? window : GetActiveWindow(), wide(report).c_str(), L"Check passwords", MB_OK);
        });
    });
}
}
