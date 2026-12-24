#include "CrashNotes.h"
#include "Browser.h"
#include "PanelDialog.h"
#include "Preferences.h"
#include "core/CrashReport.h"
#include <csignal>
#include <psapi.h>
#include <windowsx.h>

namespace summit::win {
namespace {
fs::path notes;
struct Offer {
    const Window* window; // the one that asks
    std::string text, form;
};
std::optional<Offer> offer;

// ---- In the process that crashes: nothing here allocates or takes a lock of
// the C library or the loader. ----

wchar_t notePath[1024];
char noteVersion[64];
HANDLE noteFile = INVALID_HANDLE_VALUE;
char noteText[4096];
DWORD noteUsed = 0;
std::atomic<bool> noted { false };

void flushNote()
{
    DWORD written = 0;
    WriteFile(noteFile, noteText, noteUsed, &written, nullptr);
    noteUsed = 0;
}

void add(char c)
{
    if (noteUsed == sizeof(noteText)) flushNote();
    noteText[noteUsed++] = c;
}

void add(const char* text) { while (*text) add(*text++); }

void addHex(uint64_t value)
{
    char digits[16];
    int count = 0;
    do digits[count++] = "0123456789abcdef"[value & 15];
    while (value >>= 4);
    while (count) add(digits[--count]);
}

// The program file that an address is in, by its name alone; `last` saves
// asking again for the frames of the same one.
void addProgram(DWORD64 address, void*& last)
{
    MEMORY_BASIC_INFORMATION memory {};
    if (!VirtualQuery(reinterpret_cast<void*>(address), &memory, sizeof(memory)) || memory.Type != MEM_IMAGE || memory.AllocationBase == last) return;
    last = memory.AllocationBase;
    const auto* start = static_cast<const BYTE*>(memory.AllocationBase);
    const auto* headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(start + reinterpret_cast<const IMAGE_DOS_HEADER*>(start)->e_lfanew);
    static wchar_t path[1024];
    const DWORD length = K32GetMappedFileNameW(GetCurrentProcess(), memory.AllocationBase, path, DWORD(std::size(path)));
    if (!length) return;
    DWORD name = length;
    while (name && path[name - 1] != L'\\') --name;
    add("map ");
    addHex(reinterpret_cast<uint64_t>(start));
    add('-');
    addHex(reinterpret_cast<uint64_t>(start) + headers->OptionalHeader.SizeOfImage);
    add(" r-xp 0 0 0 ");
    for (; name < length; ++name) add(path[name] > 32 && path[name] < 127 ? char(path[name]) : '?');
    add('\n');
}

void addFrames(CONTEXT& state)
{
    void* last = nullptr;
    for (int i = 0; i < 64; ++i) {
#ifdef _M_X64
        const DWORD64 place = state.Rip;
#else
        const DWORD64 place = state.Pc;
#endif
        // A call to nothing is a frame too.
        if (!place && i) return;
        addProgram(place, last);
        add("frame ");
        addHex(place);
        add('\n');
        DWORD64 base = 0;
        auto* function = RtlLookupFunctionEntry(place, &base, nullptr);
        if (function) {
            void* handler = nullptr;
            DWORD64 frame = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, place, function, &state, &handler, &frame, nullptr);
#ifdef _M_X64
        } else {
            state.Rip = *reinterpret_cast<const DWORD64*>(state.Rsp);
            state.Rsp += sizeof(DWORD64);
        }
#else
        } else if (state.Lr == place) return;
        else state.Pc = state.Lr;
#endif
    }
}

void writeNote(DWORD code, const CONTEXT& context)
{
    if (!notePath[0] || noted.exchange(true)) return;
    noteFile = CreateFileW(notePath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (noteFile == INVALID_HANDLE_VALUE) return;
    add("summit-crash 1\nversion ");
    add(noteVersion);
    add("\ncode ");
    addHex(code);
    add('\n');
    static CONTEXT state;
    state = context;
    // A stack that is damaged ends the list, not the note.
    __try {
        addFrames(state);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        add('\n');
    }
    add("end\n");
    flushNote();
    CloseHandle(noteFile);
}

// Windows goes on as without it: its own report and dump, where they are on.
LONG WINAPI crashed(EXCEPTION_POINTERS* exception)
{
    writeNote(exception->ExceptionRecord->ExceptionCode, *exception->ContextRecord);
    return EXCEPTION_CONTINUE_SEARCH;
}

// abort(), also of an exception that nothing caught; it goes on after this.
void aborted(int)
{
    static CONTEXT context;
    RtlCaptureContext(&context);
    writeNote(DWORD(STATUS_FATAL_APP_EXIT), context);
}

// ---- At the next start ----

class ReportDialog final : public PanelDialog {
public:
    explicit ReportDialog(std::string text) : text(std::move(text)) { }
    bool never = false;

private:
    enum { Heading = 10, Question, Report, Never };
    HWND create() override
    {
        SendMessageW(add(L"STATIC", wide(crash::kTitle), SS_NOPREFIX, Heading), WM_SETFONT, reinterpret_cast<WPARAM>(bold), FALSE);
        add(L"STATIC", wide(crash::kQuestion), SS_NOPREFIX, Question);
        std::wstring lines;
        for (const auto c : wide(text)) lines += c == L'\n' ? std::wstring(L"\r\n") : std::wstring(1, c);
        add(L"STATIC", L"Report", SS_NOPREFIX, Report + 100);
        add(L"EDIT", lines, WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY, Report, WS_EX_CLIENTEDGE);
        add(L"BUTTON", wide(crash::kNeverAsk), WS_TABSTOP | BS_AUTOCHECKBOX, Never);
        add(L"BUTTON", wide(crash::kSend), WS_TABSTOP, IDOK);
        add(L"BUTTON", wide(crash::kDontSend), WS_TABSTOP | BS_DEFPUSHBUTTON, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDCANCEL, 0);
        return item(IDCANCEL);
    }
    void layout(int width, int height) override
    {
        const int margin = px(16), inside = width - 2 * margin, bottom = height - margin - px(30);
        const int question = textHeight(font, wide(crash::kQuestion), inside), no = buttonWidth(IDCANCEL), send = buttonWidth(IDOK);
        int y = margin;
        place(Heading, margin, y, inside, px(20));
        place(Question, margin, y += px(26), inside, question);
        place(Report + 100, margin, y += question + px(12), inside, px(18));
        y += px(20);
        place(Report, margin, y, inside, bottom - px(38) - y);
        place(Never, margin, bottom - px(30), inside, px(22));
        place(IDCANCEL, width - margin - no, bottom, no, px(30));
        place(IDOK, width - margin - no - px(8) - send, bottom, send, px(30));
    }
    void command(int id, int code) override
    {
        if (code != BN_CLICKED) return;
        if (id == Never) never = Button_GetCheck(item(Never)) == BST_CHECKED;
        else if (id == IDOK) finish(IDOK);
    }
    std::string text;
};

std::string thisSystem()
{
    RTL_OSVERSIONINFOW version { sizeof(version) };
    using Get = LONG(WINAPI*)(RTL_OSVERSIONINFOW*);
    if (const auto get = reinterpret_cast<Get>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"))) get(&version);
#ifdef _M_X64
    constexpr auto kind = "x86_64";
#else
    constexpr auto kind = "arm64";
#endif
    return "Windows " + std::to_string(version.dwMajorVersion) + "." + std::to_string(version.dwMinorVersion) + "." + std::to_string(version.dwBuildNumber) + ", " + kind;
}

void never(Application& app)
{
    app.profile.askAfterCrash = false;
    app.schedule();
    refreshPreferences();
}
}

void keepCrashNotes(const fs::path& folder)
{
    notes = folder;
    std::error_code error;
    fs::create_directories(folder, error);
    const auto path = (folder / (L"crash-" + std::to_wstring(GetCurrentProcessId()) + L".note")).wstring();
    if (error || path.size() >= std::size(notePath)) return;
    std::ranges::copy(path, notePath);
    std::ranges::copy(utf8(SUMMIT_WVERSION).substr(0, std::size(noteVersion) - 1), noteVersion);
    // Where the main thread's stack is what ran out.
    ULONG room = 64 * 1024;
    SetThreadStackGuarantee(&room);
    SetUnhandledExceptionFilter(crashed);
    std::signal(SIGABRT, aborted);
}

void offerCrashReport(Window& window)
{
    auto& app = window.app;
    if (window.privateMode || window.tor || window.compact || notes.empty()) return;
    // The notes go also where nobody is asked.
    const auto report = crash::Take(std::exchange(notes, {}));
    if (!report || !app.profile.askAfterCrash) return;
    const crash::About about { utf8(SUMMIT_WVERSION), thisSystem() };
    offer = Offer { &window, crash::Text(*report, about), crash::IssueURL(*report, about) };
    if (auto* tab = window.tab()) window.noticeChanged(*tab);
}

bool crashReportOffered(const Window& window)
{
    return offer && offer->window == &window;
}

void crashReportAnswer(Window& window, bool see)
{
    auto& app = window.app;
    const auto* asker = &window;
    const auto asked = std::exchange(offer, std::nullopt);
    if (auto* tab = window.tab()) window.noticeChanged(*tab);
    if (!asked) return;
    if (!see) return never(app);
    ReportDialog dialog(asked->text);
    const bool send = dialog.run(window.hwnd, L"Report", 520, 460, true) == IDOK;
    if (!Application::shared) return;
    if (dialog.never) never(app);
    if (!send) return;
    // The window can have closed behind the dialog.
    const auto shows = [](const auto& each) { return !each->closing && !each->privateMode && !each->tor && !each->compact; };
    auto found = std::ranges::find_if(app.windows, [&](const auto& each) { return each.get() == asker && shows(each); });
    if (found == app.windows.end()) found = std::ranges::find_if(app.windows, shows);
    if (auto* at = found == app.windows.end() ? app.open(false) : found->get()) app.openOutside(*at, asked->form);
}
}
