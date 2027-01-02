#include "Import.h"
#include "Menu.h"
#include "PanelDialog.h"
#include "SidebarFile.h"
#include "Sync.h"
#include "core/BookmarkIO.h"
#include "core/BrowserImport.h"
#include "core/SyncVault.h"
#include <WebKit/WKCookieManager.h>
#include <WebKit/WKHTTPCookieStoreRef.h>
#include <WebKit/WKWebsiteDataStoreRef.h>
#include <atomic>
#include <commctrl.h>
#include <commdlg.h>
#include <condition_variable>
#include <fstream>
#include <mutex>
#include <shellapi.h>
#include <thread>
#include <windowsx.h>

namespace summit::win {
namespace {
using namespace importing;

constexpr Kind kinds[] = { BookmarksAndHistory, OpenTabs, Passwords, Cookies };

const wchar_t* detail(Kind kind)
{
    switch (kind) {
    case BookmarksAndHistory: return L"Into a folder in Other Bookmarks, and into the history.";
    case OpenTabs: return L"In new windows. Each loads when you go to it.";
    case Passwords: return L"Into Summit’s saved sign-ins. Accounts that are there stay as they are.";
    case Cookies: return L"Sites see you as signed in, as in that browser.";
    }
    return L"";
}

// Reads in a thread of its own; the dialog looks at it from a timer. The
// thread keeps it alive when the dialog goes. Nothing in it is ever logged.
struct Job {
    Source source;
    uint32_t kinds = 0;
    fs::path file; // instead of a browser's profile
    fs::path jar;
    std::atomic<bool> cancelled = false, read = false, wantsJar = false;

    std::mutex mutex;
    std::condition_variable changed;
    bool asks = false, again = false, jarOpen = false; // with the mutex
    std::optional<std::optional<std::string>> answer;

    // The thread's until `read`.
    Imported imported;
    ImportedBookmarks bookmarks;
    bool readBookmarks = false, passwordFile = false;
    std::string bookmarksError, passwordsError, cookiesError;
    std::vector<std::string> bookmarkNotes;
    EngineAnswer engine; // what that browser searches with (#827)
    CookieCount cookies;

    void cancel()
    {
        std::lock_guard lock(mutex);
        cancelled = true;
        changed.notify_all();
    }

    void run()
    {
        if (!file.empty() && lstrcmpiW(file.extension().c_str(), L".csv") == 0) readPasswordFile();
        else if (!file.empty() || (kinds & BookmarksAndHistory)) {
            readBookmarks = file.empty() ? ReadBookmarks(source, {}, bookmarks, bookmarksError, bookmarkNotes) : ReadImport(file, {}, bookmarks, bookmarksError);
        }
        if (const auto rest = kinds & (Passwords | Cookies | OpenTabs); rest && !cancelled) {
            Helpers helpers;
            helpers.unprotect = [](std::string_view sealed, std::string& clear) { return protect(false, sealed, clear); };
            helpers.primaryPassword = [this](bool wrong) { return ask(wrong); };
            helpers.cancelled = [this] { return cancelled.load(); };
            auto got = Read(source, rest, helpers);
            imported.logins.swap(got.logins);
            imported.cookies.swap(got.cookies);
            imported.windows.swap(got.windows);
            imported.notes.swap(got.notes);
            if (!imported.cookies.empty() && !cancelled) storeCookies();
        }
        if (file.empty() && !cancelled) engine = ReadSearchEngine(source);
        read = true;
    }

    void readPasswordFile()
    {
        passwordFile = true;
        std::error_code code;
        std::ifstream stream(file, std::ios::binary);
        if (const auto size = fs::file_size(file, code); code || size > 64 << 20 || !stream) {
            passwordsError = "The file could not be read.";
            return;
        } else {
            std::string text(size_t(size), '\0');
            stream.read(text.data(), std::streamsize(size));
            text.resize(size_t(stream.gcount()));
            ReadPasswordsCSV(text, imported, passwordsError);
            sync::Erase(text);
        }
    }

    std::optional<std::string> ask(bool wrong)
    {
        std::unique_lock lock(mutex);
        answer.reset();
        again = wrong;
        asks = true;
        changed.wait(lock, [&] { return answer || cancelled; });
        asks = false;
        if (!answer) return std::nullopt;
        return std::exchange(answer, std::nullopt).value();
    }

    void storeCookies()
    {
        // The engine makes its cookie store when it is first used: the dialog
        // asks for that.
        wantsJar = true;
        {
            std::unique_lock lock(mutex);
            if (!changed.wait_for(lock, std::chrono::seconds(20), [&] { return jarOpen || cancelled; })) cookiesError = "the network process did not answer";
        }
        if (cancelled || !cookiesError.empty()) return;
        StoreCookies(jar, imported.cookies, {}, cookies, cookiesError);
    }
};

// Firefox's primary password.
class PasswordDialog final : public PanelDialog {
public:
    explicit PasswordDialog(bool wrong) : wrong(wrong) { }
    std::string password;

private:
    enum { Text = 10, Password };
    HWND create() override
    {
        add(L"STATIC", wrong ? L"That password was not right. Try again, or skip the passwords." : L"This profile’s passwords are protected with a primary password.", SS_NOPREFIX, Text);
        add(L"STATIC", L"&Primary password", 0, -1);
        const auto edit = add(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD, Password, WS_EX_CLIENTEDGE);
        add(L"BUTTON", L"&Continue", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK);
        add(L"BUTTON", L"&Skip passwords", WS_TABSTOP, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0);
        return edit;
    }
    void layout(int width, int height) override
    {
        const int margin = px(14), inside = width - 2 * margin;
        const int text = textHeight(font, windowText(item(Text)), inside);
        place(Text, margin, margin, inside, text);
        place(GetWindow(item(Password), GW_HWNDPREV), margin, margin + text + px(12), inside, px(20));
        place(Password, margin, margin + text + px(34), inside, px(28));
        const int skip = buttonWidth(IDCANCEL), go = buttonWidth(IDOK), bottom = height - margin - px(30);
        place(IDCANCEL, width - margin - skip, bottom, skip, px(30));
        place(IDOK, width - margin - skip - px(8) - go, bottom, go, px(30));
    }
    void command(int id, int) override
    {
        if (id != IDOK) return;
        auto text = windowText(item(Password));
        password = utf8(text);
        SecureZeroMemory(text.data(), text.size() * sizeof(wchar_t));
        SetWindowTextW(item(Password), L"");
        finish(IDOK);
    }
    bool wrong;
};

class ImportDialog final : public PanelDialog {
public:
    ImportDialog(Application& app, int64_t window) : app(app), window(window), sources(FindSources())
    {
        if (!PinsWanted()) return;
        // Arc's sidebar comes as what it is, by the last row of the list.
        for (auto& source : sources) {
            if (source.sidebar.empty()) continue;
            arcFile = std::exchange(source.sidebar, {});
            source.kinds &= ~uint32_t(OpenTabs | (source.bookmarks.empty() ? BookmarksAndHistory : 0));
        }
    }
    ~ImportDialog() override { if (job) job->cancel(); }

private:
    // Start is not IDOK: Return in the list or on a check box must not read
    // anything. It presses the button only when that has the focus.
    enum { Browser = 10, Note, Start, File, Progress, Report, EngineText, UseEngine, Choose, OwnFile, Undo, AsOpen, InContainers, Box = 30, Detail = 40, Profile = 50, Part = 60 };
    enum class Page { Choose, Working, Done, Sidebar };

    HWND create() override
    {
        const bool sidebars = PinsWanted();
        add(L"STATIC", sources.empty() && !sidebars ? L"No other browser of yours was found on this computer. You can import a file that another browser or computer exported."
            : L"Nothing is read before you press Import.", SS_NOPREFIX, Note);
        add(L"STATIC", L"&Browser", 0, -1);
        const auto list = add(WC_COMBOBOXW, L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, Browser);
        int first = 0;
        for (size_t i = sources.size(); i-- > 0;) if (sources[i].lastUsed) first = int(i);
        for (const auto& source : sources) ComboBox_AddString(list, wide(DisplayText(source.Label(), 200)).c_str());
        if (sidebars) ComboBox_AddString(list, wide(std::string("Arc, from a file (") + kSidebarFile + " or " + kSidebarList + ")").c_str());
        ComboBox_SetCurSel(list, first);
        for (int i = 0; i < int(std::size(kinds)); ++i) {
            const auto box = add(L"BUTTON", wide(KindName(kinds[i])), WS_TABSTOP | BS_AUTOCHECKBOX, Box + i);
            if (kinds[i] == BookmarksAndHistory) Button_SetCheck(box, BST_CHECKED);
            SendMessageW(add(L"STATIC", detail(kinds[i]), SS_NOPREFIX, Detail + i), WM_SETFONT, reinterpret_cast<WPARAM>(small), FALSE);
        }
        if (sidebars) {
            add(L"BUTTON", L"Use &Arc’s on this computer", WS_TABSTOP, OwnFile);
            add(L"BUTTON", L"C&hoose file…", WS_TABSTOP, Choose);
            for (int i = 0; i < int(SidebarFile::kMostProfiles); ++i) add(L"BUTTON", L"", WS_TABSTOP | BS_AUTOCHECKBOX, Profile + i);
            for (int i = 0; i < int(SidebarFile::kParts); ++i) add(L"BUTTON", L"", WS_TABSTOP | BS_AUTOCHECKBOX, Part + i);
            add(L"BUTTON", L"As &open tabs, not as pinned ones", WS_TABSTOP | BS_AUTOCHECKBOX, AsOpen);
            add(L"BUTTON", L"", WS_TABSTOP | BS_AUTOCHECKBOX, InContainers);
            DragAcceptFiles(hwnd, TRUE);
        }
        add(PROGRESS_CLASSW, L"Importing", PBS_MARQUEE, Progress);
        SendMessageW(item(Progress), PBM_SETMARQUEE, TRUE, 0);
        // Never shown: the name of the report for a screen reader.
        ShowWindow(add(L"STATIC", L"What was imported", 0, -1), SW_HIDE);
        add(L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY, Report, WS_EX_CLIENTEDGE);
        add(L"STATIC", L"", SS_NOPREFIX, EngineText);
        add(L"BUTTON", L"", WS_TABSTOP, UseEngine);
        if (sidebars) add(L"BUTTON", L"&Undo import", WS_TABSTOP, Undo);
        add(L"BUTTON", L"Import from a &file…", WS_TABSTOP, File);
        add(L"BUTTON", L"&Import", WS_TABSTOP, Start);
        add(L"BUTTON", L"Cancel", WS_TABSTOP, IDCANCEL);
        choose();
        return item(sources.empty() && !sidebars ? File : Browser);
    }

    void show(Page next)
    {
        page = next;
        const auto visible = [&](HWND control, bool on) { ShowWindow(control, on ? SW_SHOWNA : SW_HIDE); };
        const bool choose = page == Page::Choose, any = (choose && !sources.empty()) || page == Page::Sidebar;
        visible(item(Note), page != Page::Done);
        visible(GetWindow(item(Browser), GW_HWNDPREV), any);
        visible(item(Browser), any);
        const auto* from = chosen();
        for (int i = 0; i < int(std::size(kinds)); ++i) {
            const bool has = any && from && (from->kinds & kinds[i]);
            visible(item(Box + i), has);
            visible(item(Detail + i), has);
        }
        visible(item(Progress), page == Page::Working);
        visible(item(Report), page == Page::Done || page == Page::Sidebar);
        visible(item(EngineText), page == Page::Done && GetWindowTextLengthW(item(EngineText)));
        visible(item(UseEngine), page == Page::Done && engine);
        visible(item(File), choose);
        visible(item(Start), any);
        if (PinsWanted()) showSidebar();
        if (page != Page::Sidebar) EnableWindow(item(Start), wanted() != 0);
        if (hwnd && IsWindowVisible(hwnd)) relayout();
    }

    // The page for what the list has chosen.
    void choose()
    {
        const bool sidebar = fromFile();
        if (PinsWanted())
            SetWindowTextW(item(Note), sidebar ? wide(std::string("Choose Arc’s file ") + kSidebarFile + " or " + kSidebarList + ", or drop it on this window. Nothing changes before you press Import.").c_str()
                                               : L"Nothing is read before you press Import.");
        if (sidebar) tellSidebar();
        show(sidebar ? Page::Sidebar : Page::Choose);
    }

    // ---- Arc's sidebar from its file (#1039) ----

    bool fromFile() const { return PinsWanted() && ComboBox_GetCurSel(item(Browser)) == int(sources.size()); }
    bool ticked(int id) const { return Button_GetCheck(item(id)) == BST_CHECKED; }
    bool readable() const { return file && !reading && file->good(); }
    SidebarFile::Choice choice() const
    {
        SidebarFile::Choice choice;
        for (size_t i = 0; i < file->profiles().size(); ++i) choice.profiles.push_back(ticked(Profile + int(i)));
        for (size_t i = 0; i < choice.parts.size(); ++i) choice.parts[i] = ticked(Part + int(i));
        choice.asOpen = file->list() && ticked(AsOpen);
        choice.containers = ticked(InContainers);
        return choice;
    }

    static std::wstring textLines(std::string text)
    {
        for (size_t at = 0; (at = text.find('\n', at)) != text.npos; at += 2) text.insert(at, 1, '\r');
        return wide(text);
    }

    static std::wstring boxLabel(const std::string& text)
    {
        auto label = wide(text);
        for (size_t at = 0; (at = label.find(L'&', at)) != label.npos; at += 2) label.insert(at, 1, L'&');
        return label;
    }

    void focus(int id) { SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(item(id)), TRUE); }

    // What would come over, what did, or where the file is.
    void tellSidebar()
    {
        std::string text;
        if (reading) text = "Reading the file…";
        else if (readable() && file->stored()) {
            text = file->said();
            for (const auto& note : file->notes()) text += "\n" + note;
        } else if (readable()) text = file->text(app, choice());
        else text = (file ? file->problem() + "\n\n" : std::string()) + kSidebarPlaceOnMac + ".\n" + kSidebarPlaceOnWindows + ".";
        SetWindowTextW(item(Report), textLines(text).c_str());
    }

    void showSidebar()
    {
        const bool here = page == Page::Sidebar, read = here && readable(), waits = read && !file->stored();
        const auto visible = [&](int id, bool on) { ShowWindow(item(id), on ? SW_SHOWNA : SW_HIDE); };
        visible(OwnFile, here && !arcFile.empty());
        visible(Choose, here);
        SetWindowTextW(item(Choose), read ? L"C&hoose another file…" : L"C&hoose file…");
        for (int id : { int(OwnFile), int(Choose) }) EnableWindow(item(id), !reading);
        const auto profiles = read ? file->profiles() : std::vector<std::string>();
        for (size_t i = 0; i < SidebarFile::kMostProfiles; ++i) {
            const int id = Profile + int(i);
            visible(id, i < profiles.size());
            EnableWindow(item(id), waits);
            if (i < profiles.size()) SetWindowTextW(item(id), boxLabel(profiles[i]).c_str());
        }
        bool any = false;
        for (size_t i = 0; i < SidebarFile::kParts; ++i) {
            const int id = Part + int(i);
            const auto count = read ? file->count(i, choice()) : 0;
            visible(id, read);
            if (read) SetWindowTextW(item(id), boxLabel(SidebarFile::partName(i) + (" (" + std::to_string(count) + ")")).c_str());
            EnableWindow(item(id), waits && count);
            any = any || (count && ticked(id));
        }
        visible(AsOpen, read && file->list());
        EnableWindow(item(AsOpen), waits);
        const auto others = read ? file->newContainers(app, choice()).size() : 0;
        visible(InContainers, others);
        EnableWindow(item(InContainers), waits);
        SetWindowTextW(item(InContainers), (L"A container for each profile a&fter the first, with sign-ins of its own (" + std::to_wstring(others) + L")").c_str());
        visible(Undo, read && file->canUndo());
        if (here) EnableWindow(item(Start), waits && any);
    }

    void readSidebar(const fs::path& path)
    {
        if (reading || path.empty()) return;
        SetWindowTextW(item(IDCANCEL), L"Cancel");
        file.emplace(path);
        reading = true;
        choose();
        SetTimer(hwnd, 2, 50, nullptr);
    }

    void sidebarRead()
    {
        if (!file->ready()) return;
        KillTimer(hwnd, 2);
        reading = false;
        for (int i = 0; i < int(SidebarFile::kMostProfiles); ++i) Button_SetCheck(item(Profile + i), BST_CHECKED);
        for (int i = 0; i < int(SidebarFile::kParts); ++i) Button_SetCheck(item(Part + i), BST_CHECKED);
        for (int id : { int(AsOpen), int(InContainers) }) Button_SetCheck(item(id), BST_UNCHECKED);
        if (!fromFile()) return;
        choose();
        focus(readable() ? Start : Choose);
        sayProblem(item(Report), readable() ? L"The file was read. " + wide(file->summary()) + L"." : wide(file->problem()));
    }

    void storeSidebar()
    {
        if (!readable() || file->stored()) return;
        const auto wanted = choice();
        // It may be long; and nobody presses twice.
        EnableWindow(item(Start), FALSE);
        SetWindowTextW(item(Report), L"Importing…");
        UpdateWindow(item(Report));
        const auto before = app.windows.size();
        file->store(app, window, wanted);
        SetWindowTextW(item(IDCANCEL), L"Close");
        choose();
        focus(IDCANCEL);
        // A window opened for the tabs came in front.
        if (app.windows.size() != before) {
            SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
            SetForegroundWindow(hwnd);
        }
        sayProblem(item(Report), wide(file->said()));
    }

    void undoSidebar()
    {
        if (!readable() || !file->canUndo()) return;
        SetWindowTextW(item(Report), L"Undoing…");
        UpdateWindow(item(Report));
        const auto said = wide(file->undo(app));
        choose();
        SetWindowTextW(item(Report), said.c_str());
        focus(IDCANCEL);
        sayProblem(item(Report), said);
    }

    void dropped(const std::wstring& path) override
    {
        if (page != Page::Choose && page != Page::Sidebar) return;
        ComboBox_SetCurSel(item(Browser), int(sources.size()));
        readSidebar(path);
    }

    void sidebarCommand(int id)
    {
        if (id == Start) storeSidebar();
        else if (id == Undo) undoSidebar();
        else if (id == OwnFile) readSidebar(arcFile);
        else if (id == Choose && !reading) {
            std::wstring path(32768, L'\0');
            const auto start = arcFile.parent_path().wstring();
            OPENFILENAMEW panel { sizeof(panel) };
            panel.hwndOwner = hwnd;
            panel.lpstrTitle = L"Choose Arc’s file";
            panel.lpstrFilter = L"Arc’s sidebar or list of links (*.json, *.md)\0*.json;*.md\0All files\0*.*\0";
            panel.lpstrInitialDir = start.empty() ? nullptr : start.c_str();
            panel.lpstrFile = path.data();
            panel.nMaxFile = DWORD(path.size());
            panel.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT | OFN_HIDEREADONLY;
            if (GetOpenFileNameW(&panel)) readSidebar(path.c_str());
        } else if ((id == AsOpen || id == InContainers || (id >= Profile && id < Profile + int(SidebarFile::kMostProfiles)) || (id >= Part && id < Part + int(SidebarFile::kParts))) && readable() && !file->stored()) {
            showSidebar();
            relayout();
            tellSidebar();
        }
    }

    void layoutSidebar(int margin, int inside, int y, int under)
    {
        const int choose = buttonWidth(Choose), own = arcFile.empty() ? 0 : buttonWidth(OwnFile);
        const bool stacked = own && own + px(8) + choose > inside;
        if (own) place(OwnFile, margin, y, std::min(own, inside), px(30));
        if (stacked) y += px(36);
        place(Choose, margin + (own && !stacked ? own + px(8) : 0), y, std::min(choose, inside), px(30));
        y += px(42);
        const size_t profiles = readable() ? file->profiles().size() : 0;
        for (size_t i = 0; i < profiles; ++i, y += px(23)) place(Profile + int(i), margin, y, inside, px(20));
        if (profiles) y += px(8);
        if (readable()) {
            for (int i = 0; i < int(SidebarFile::kParts); ++i, y += px(23)) place(Part + i, margin, y, inside, px(20));
            for (int id : { int(AsOpen), int(InContainers) }) {
                if (GetWindowLongW(item(id), GWL_STYLE) & WS_VISIBLE) {
                    place(id, margin, y, inside, px(20));
                    y += px(23);
                }
            }
            y += px(8);
        }
        place(Report, margin, y, inside, std::max(px(40), under - y));
    }

    void layout(int width, int height) override
    {
        const int margin = px(16), inside = width - 2 * margin, bottom = height - margin - px(30);
        const int cancel = buttonWidth(IDCANCEL), start = buttonWidth(Start);
        place(IDCANCEL, width - margin - cancel, bottom, cancel, px(30));
        place(Start, width - margin - cancel - px(8) - start, bottom, start, px(30));
        place(File, margin, bottom, buttonWidth(File), px(30));
        int under = bottom - px(12);
        if (const auto said = windowText(item(EngineText)); !said.empty()) {
            // Another search engine than Summit's, below the report.
            const int use = engine ? std::min(buttonWidth(UseEngine), inside / 2) : 0;
            const int lines = textHeight(font, said, inside - (use ? use + px(12) : 0)), high = std::max(lines, use ? px(30) : 0);
            under -= high;
            place(EngineText, margin, under + (high - lines) / 2, inside - (use ? use + px(12) : 0), lines);
            place(UseEngine, width - margin - use, under + (high - px(30)) / 2, use, px(30));
            under -= px(12);
        }
        if (page != Page::Sidebar) place(Report, margin, margin, inside, under - margin);
        if (PinsWanted()) place(Undo, margin, bottom, buttonWidth(Undo), px(30));
        int y = margin;
        const int note = textHeight(font, windowText(item(Note)), inside);
        if (page == Page::Working) {
            y = height / 3;
            place(Note, margin, y, inside, note);
            place(Progress, margin, y + note + px(12), inside, px(8));
            return;
        }
        place(Note, margin, y, inside, note);
        y += note + px(14);
        const int label = px(64);
        place(GetWindow(item(Browser), GW_HWNDPREV), margin, y + px(4), label, px(20));
        place(Browser, margin + label, y, inside - label, px(320));
        y += px(42);
        if (page == Page::Sidebar) return layoutSidebar(margin, inside, y, under);
        const auto* from = chosen();
        for (int i = 0; i < int(std::size(kinds)); ++i) {
            if (!from || !(from->kinds & kinds[i])) continue;
            place(Box + i, margin, y, inside, px(20));
            const int lines = textHeight(small, detail(kinds[i]), inside - px(18));
            place(Detail + i, margin + px(18), y + px(21), inside - px(18), lines);
            y += px(21) + lines + px(11);
        }
    }

    const Source* chosen() const
    {
        const int at = ComboBox_GetCurSel(item(Browser));
        return at >= 0 && size_t(at) < sources.size() ? &sources[size_t(at)] : nullptr;
    }

    uint32_t wanted() const
    {
        const auto* from = chosen();
        uint32_t all = 0;
        for (int i = 0; from && i < int(std::size(kinds)); ++i)
            if ((from->kinds & kinds[i]) && Button_GetCheck(item(Box + i)) == BST_CHECKED) all |= kinds[i];
        return all;
    }

    void command(int id, int code) override
    {
        if (id == Browser && code == CBN_SELCHANGE) choose();
        else if (page == Page::Sidebar) sidebarCommand(id);
        else if (id >= Box && id < Box + int(std::size(kinds))) EnableWindow(item(Start), wanted() != 0);
        else if (id == UseEngine && engine) useEngine();
        else if (id == Start && page == Page::Choose && wanted()) begin(*chosen(), wanted(), {});
        else if (id == File && page == Page::Choose) {
            std::wstring path(32768, L'\0');
            OPENFILENAMEW panel { sizeof(panel) };
            panel.hwndOwner = hwnd;
            panel.lpstrTitle = L"Import from a file";
            panel.lpstrFilter = PinsWanted()
                ? L"Bookmarks, history, passwords and Arc sidebar\0*.html;*.htm;*.csv;places.sqlite;Bookmarks;History;*.json;*.md\0All files\0*.*\0"
                : L"Bookmarks, history and passwords\0*.html;*.htm;*.csv;places.sqlite;Bookmarks;History\0All files\0*.*\0";
            panel.lpstrFile = path.data();
            panel.nMaxFile = DWORD(path.size());
            panel.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT | OFN_HIDEREADONLY;
            if (!GetOpenFileNameW(&panel)) return;
            path.resize(wcslen(path.c_str()));
            const auto kind = fs::path(path).extension().wstring();
            if (PinsWanted() && (!lstrcmpiW(kind.c_str(), L".json") || !lstrcmpiW(kind.c_str(), L".md"))) dropped(path);
            else begin({}, 0, path);
        }
    }

    void begin(const Source& from, uint32_t what, const fs::path& file)
    {
        job = std::make_shared<Job>();
        job->source = from;
        job->kinds = what;
        job->file = file;
        job->jar = app.path.parent_path() / L"Data" / L"Cookies.sqlite";
        SetWindowTextW(item(Note), (L"Importing from " + (file.empty() ? wide(DisplayText(from.Label(), 200)) : file.filename().wstring()) + L"…").c_str());
        show(Page::Working);
        SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(item(IDCANCEL)), TRUE);
        std::thread([job = job] { job->run(); }).detach();
        SetTimer(hwnd, 1, 100, nullptr);
    }

    void timer(UINT_PTR id) override
    {
        if (id == 2) return sidebarRead();
        if (!job || asking) return;
        if (job->wantsJar.exchange(false)) {
            // The policy it has. Answered once the store is open.
            WKHTTPCookieStoreSetHTTPCookieAcceptPolicy(WKWebsiteDataStoreGetHTTPCookieStore(app.dataStore(false)), kWKHTTPCookieAcceptPolicyAlways,
                new std::shared_ptr<Job>(job), [](void* context) {
                    std::unique_ptr<std::shared_ptr<Job>> job(static_cast<std::shared_ptr<Job>*>(context));
                    std::lock_guard lock((*job)->mutex);
                    (*job)->jarOpen = true;
                    (*job)->changed.notify_all();
                });
        }
        bool asks, again;
        {
            std::lock_guard lock(job->mutex);
            asks = std::exchange(job->asks, false);
            again = job->again;
        }
        if (asks) {
            asking = true;
            PasswordDialog dialog(again);
            const bool given = dialog.run(hwnd, L"Primary password", 380, 170) == IDOK;
            asking = false;
            std::lock_guard lock(job->mutex);
            job->answer.emplace(given ? std::optional<std::string>(dialog.password) : std::nullopt);
            sync::Erase(dialog.password);
            job->changed.notify_all();
        }
        if (job->read) finishUp();
    }

    bool closing() override
    {
        if (job) job->cancel();
        return true;
    }

    void finishUp()
    {
        KillTimer(hwnd, 1);
        const auto done = std::exchange(job, nullptr);
        std::vector<std::string> lines, notes;
        store(*done, lines, notes);
        if (lines.empty() && notes.empty()) lines.push_back("There was nothing to import.");
        std::wstring text;
        const auto list = [&](const wchar_t* title, const std::vector<std::string>& items) {
            if (items.empty()) return;
            if (title) text += (text.empty() ? L"" : L"\r\n") + std::wstring(title) + L"\r\n";
            for (const auto& item : items) text += L"•  " + wide(item) + L"\r\n";
        };
        list(nullptr, lines);
        list(L"Left out:", notes);
        SetWindowTextW(item(Report), text.c_str());
        if (engine) {
            const auto name = wide(DisplayText(engine->name, 60));
            SetWindowTextW(item(EngineText), (wide(done->source.browser) + L" searches with " + name + L", Summit with " + wide(CurrentSearchEngine().name) + L".").c_str());
            auto label = name;
            for (size_t at = 0; (at = label.find(L'&', at)) != label.npos; at += 2) label.insert(at, 1, L'&');
            SetWindowTextW(item(UseEngine), (L"&Use " + label).c_str());
        }
        SetWindowTextW(item(IDCANCEL), L"Close");
        show(Page::Done);
        SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(item(IDCANCEL)), TRUE);
        // Windows opened for the tabs came in front.
        SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        SetForegroundWindow(hwnd);
    }

    // Only now, and only the ordinary windows' engine (#827).
    void useEngine()
    {
        const auto wrong = UseSearchEngine(app.profile, *engine);
        const auto said = wrong.empty() ? L"Summit searches with " + wide(DisplayText(engine->name, 60)) + L" now. Private windows keep their search engine." : wide(wrong);
        engine.reset();
        SetWindowTextW(item(EngineText), said.c_str());
        SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(item(IDCANCEL)), TRUE);
        show(Page::Done);
        InvalidateRect(item(EngineText), nullptr, TRUE); // wider now
        sayProblem(item(EngineText), said);
        if (!wrong.empty()) return;
        app.schedule();
        for (auto& window : app.windows) if (!window->closing) window->invalidate();
    }

    void store(Job& got, std::vector<std::string>& lines, std::vector<std::string>& notes)
    {
        auto& profile = app.profile;
        if (!got.engine.note.empty()) notes.push_back(got.engine.note);
        if (got.engine.engine && !UsesSearchEngine(profile, *got.engine.engine)) engine = got.engine.engine;
        for (auto& note : got.bookmarkNotes) notes.push_back(std::move(note));
        if (got.readBookmarks) {
            const bool bookmarks = CountBookmarks(got.bookmarks.bookmarks) > 0, history = !got.bookmarks.history.empty();
            bool changed = false;
            if (bookmarks || history)
                if (auto text = StoreBookmarks(profile, got.bookmarks, changed); !text.empty()) lines.push_back(std::move(text));
            if (!bookmarks) notes.push_back(got.bookmarks.source + " has no bookmarks to import.");
            if (!history && got.file.empty()) notes.push_back(got.bookmarks.source + " has no history to import.");
            if (changed) {
                app.bookmarksChanged();
            }
        } else if (!got.bookmarksError.empty()) notes.push_back(got.bookmarksError);
        for (auto& note : got.imported.notes) notes.push_back(std::move(note));
        if (!got.passwordsError.empty()) notes.push_back(got.passwordsError);
        if (const auto& logins = got.imported.logins; !logins.empty()) {
            sync::LocalSignIns::Added count;
            if (app.sync && app.sync->store().Add(logins, count)) {
                if (count.added || !count.kept) lines.push_back("Imported " + CountText(count.added, "password", "passwords") + ".");
                if (count.kept) lines.push_back(CountText(count.kept, "account was", "accounts were") + " saved in Summit already and kept as " + (count.kept == 1 ? "it is." : "they are."));
                if (count.refused) notes.push_back(CountText(count.refused, "password", "passwords") + " could not be saved.");
                if (got.passwordFile) lines.push_back("The file holds your passwords for anyone to read. Delete it when you no longer need it.");
            } else notes.push_back("The passwords could not be saved: Summit’s saved sign-ins could not be opened.");
        }
        if (!got.imported.cookies.empty()) {
            if (!got.cookiesError.empty() && !got.cookies.added) notes.push_back("The cookies could not be stored: " + got.cookiesError + ".");
            else {
                lines.push_back("Imported " + CountText(got.cookies.added, "cookie", "cookies") + "."
                    + (got.cookies.kept ? " " + CountText(got.cookies.kept, "was", "were") + " in Summit already." : ""));
                if (got.cookies.failed) notes.push_back(CountText(got.cookies.failed, "cookie", "cookies") + " could not be stored.");
            }
        }
        openTabs(got.imported.windows, lines);
        if (got.file.empty()) NoteMissing(got.source, got.kinds, got.imported, notes);
    }

    void openTabs(const std::vector<importing::Window>& from, std::vector<std::string>& lines)
    {
        size_t tabs = 0, opened = 0;
        for (const auto& window : from) {
            // Pinned tabs come first in a session.
            WindowSession session;
            for (const bool pinned : { true, false })
                for (size_t i = 0; i < window.tabs.size(); ++i) {
                    const auto& tab = window.tabs[i];
                    if (tab.pinned != pinned) continue;
                    if (i == window.selected) session.selected = session.tabs.size();
                    PageRecord record;
                    record.url = tab.url;
                    record.title = tab.title;
                    session.tabs.push_back(std::move(record));
                    session.pinned += pinned;
                }
            if (session.tabs.empty() || !app.open(false, &session)) continue;
            tabs += session.tabs.size();
            ++opened;
        }
        if (opened) {
            lines.push_back("Opened " + CountText(tabs, "tab", "tabs") + " in " + CountText(opened, "new window", "new windows") + ". Each loads when you go to it.");
            app.save();
        }
    }

    Application& app;
    const int64_t window;
    std::vector<Source> sources;
    fs::path arcFile; // of the Arc on this computer
    std::optional<SidebarFile> file;
    bool reading = false;
    std::shared_ptr<Job> job;
    std::optional<FoundEngine> engine; // offered until it is used
    Page page = Page::Choose;
    bool asking = false;
};
}

void showImport(Window& window)
{
    auto& app = window.app;
    if (!app.writable) {
        window.showToast(L"Nothing can be imported: Summit can’t save to its profile now.");
        return;
    }
    const bool sidebars = PinsWanted(); // with its text the page is longer
    ImportDialog(app, window.id).run(window.hwnd, L"Import from another browser", sidebars ? 520 : 460, sidebars ? 560 : 380, sidebars);
}

} // namespace summit::win
