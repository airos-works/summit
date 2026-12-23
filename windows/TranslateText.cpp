#include "Browser.h"
#include "MainThread.h"
#include "PanelDialog.h"
#include "Script.h"
#include "Translation.h"
#include "core/Address.h"
#include "core/PageSelection.h"
#include "core/TranslationModels.h"
#include <windowsx.h>

// Translate text and Translate selection (#745): typed, pasted or selected
// text, on this computer. docs/page-translation.md.
namespace summit::win {
namespace {

// Edit controls want both characters at the end of a line.
std::wstring lines(const std::string& text)
{
    std::wstring result;
    for (wchar_t c : wide(text)) {
        if (c == L'\r') continue;
        if (c == L'\n') result += L'\r';
        result += c;
    }
    return result;
}

class TranslateDialog final : public PanelDialog {
public:
    TranslateDialog(Translation& translation, std::string text) : translation(translation), text(std::move(text)), codes(Translation::languages()) { }
    ~TranslateDialog() { if (busy) translation.cancelText(); }

private:
    enum { From = 10, To, Swap, Source, Result, Status, Copy };

    HWND create() override
    {
        const DWORD list = WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST;
        const DWORD area = WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL;
        add(L"STATIC", L"&From", 0, -1);
        add(L"COMBOBOX", L"", list, From);
        add(L"BUTTON", L"&Swap", WS_TABSTOP, Swap);
        add(L"STATIC", L"T&o", 0, -1);
        add(L"COMBOBOX", L"", list, To);
        add(L"STATIC", L"Te&xt", 0, -1);
        add(L"EDIT", L"", area | ES_WANTRETURN, Source, WS_EX_CLIENTEDGE);
        add(L"STATIC", L"Trans&lation", 0, -1);
        add(L"EDIT", L"", area | ES_READONLY, Result, WS_EX_CLIENTEDGE);
        add(L"STATIC", L"Nothing leaves this computer: the language files are downloaded once.", SS_NOPREFIX, Status);
        add(L"BUTTON", L"&Copy translation", WS_TABSTOP, Copy);
        add(L"BUTTON", L"&Translate", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK);
        add(L"BUTTON", L"Close", WS_TABSTOP, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0);
        for (int id : { Source, Result }) SendMessageW(item(id), EM_SETLIMITTEXT, 200000, 0);
        ComboBox_AddString(item(From), L"Detect language");
        for (const auto& code : codes) {
            const auto name = wide(TranslationLanguageName(code));
            for (int id : { From, To }) ComboBox_AddString(item(id), name.c_str());
        }
        ComboBox_SetCurSel(item(From), 0);
        const auto target = std::ranges::find(codes, translation.target());
        ComboBox_SetCurSel(item(To), target == codes.end() ? -1 : int(target - codes.begin()));
        SetWindowTextW(item(Source), lines(text).c_str());
        enable();
        if (!text.empty()) translate();
        return item(text.empty() ? Source : Result);
    }

    void layout(int width, int height) override
    {
        const int margin = px(14), gap = px(10), label = px(20), inside = width - 2 * margin;
        auto before = [this](int id) { return GetWindow(item(id), GW_HWNDPREV); };
        const int swap = buttonWidth(Swap), half = (inside - swap - 2 * gap) / 2;
        int y = margin;
        place(before(From), margin, y, half, label);
        place(before(To), margin + half + swap + 2 * gap, y, half, label);
        y += label;
        place(From, margin, y, half, px(300));
        place(Swap, margin + half + gap, y - px(1), swap, px(27));
        place(To, margin + half + swap + 2 * gap, y, half, px(300));
        y += px(26) + gap;
        const int bottom = height - margin - px(30), note = std::max(px(20), textHeight(font, windowText(item(Status)), inside));
        const int area = (bottom - gap - note - gap - y - 2 * label - gap) / 2;
        place(before(Source), margin, y, inside, label);
        place(Source, margin, y + label, inside, area);
        y += label + area + gap;
        place(before(Result), margin, y, inside, label);
        place(Result, margin, y + label, inside, area);
        place(Status, margin, bottom - gap - note, inside, note);
        int right = width - margin;
        for (int id : { int(IDCANCEL), int(IDOK), int(Copy) }) {
            const int w = buttonWidth(id);
            place(id, right - w, bottom, w, px(30));
            right -= w + px(8);
        }
    }

    void command(int id, int code) override
    {
        switch (id) {
        case IDOK:
            if (!busy) translate();
            break;
        case Swap: swap(); break;
        case Copy:
            SendMessageW(item(Result), EM_SETSEL, 0, -1);
            SendMessageW(item(Result), WM_COPY, 0, 0);
            say("Copied.");
            break;
        case Source:
            if (code == EN_CHANGE) {
                found = 0;
                enable();
            }
            break;
        case From: case To:
            if (code == CBN_SELCHANGE) enable();
            break;
        }
    }

    void enable()
    {
        const struct { int id; bool on; } states[] {
            { IDOK, !busy && GetWindowTextLengthW(item(Source)) > 0 },
            { Copy, GetWindowTextLengthW(item(Result)) > 0 },
            { Swap, !busy && source() > 0 },
        };
        // A disabled button would keep the focus. Before any is disabled: the
        // default button is drawn as such again only while it is enabled.
        for (const auto& [id, on] : states)
            if (!on && GetFocus() == item(id)) SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(item(id == IDOK ? Result : Source)), TRUE);
        for (const auto& [id, on] : states) EnableWindow(item(id), on);
    }

    // The chosen language of the text, or the one found when it was translated.
    int source() const
    {
        const int chosen = ComboBox_GetCurSel(item(From));
        return chosen > 0 ? chosen : found;
    }

    void say(const std::string& message)
    {
        const auto line = wide(message);
        if (line == windowText(item(Status))) return;
        SetWindowTextW(item(Status), line.c_str());
        relayout();
        if (Application::shared)
            for (const auto& window : Application::shared->windows) if (window->hwnd == GetParent(hwnd)) window->announce(line);
    }

    void translate()
    {
        const int from = ComboBox_GetCurSel(item(From)), to = ComboBox_GetCurSel(item(To));
        auto typed = utf8(windowText(item(Source)));
        std::erase(typed, '\r');
        busy = true;
        enable();
        say("Translating…");
        // The dialog may be gone when these come.
        const std::weak_ptr here = alive;
        translation.translateText(typed, from > 0 ? codes[size_t(from) - 1] : std::string(), to >= 0 ? codes[size_t(to)] : std::string(),
            [this, here](const std::string& message) { if (!here.expired()) say(message); },
            [this, here](const Translation::TextResult& answer) {
                if (here.expired()) return;
                busy = false;
                const auto language = std::ranges::find(codes, answer.from);
                found = answer.error.empty() && language != codes.end() ? int(language - codes.begin()) + 1 : 0;
                SetWindowTextW(item(Result), lines(answer.translation).c_str());
                enable();
                say(answer.error.empty() ? "Translated from " + TranslationLanguageName(answer.from) + " to " + TranslationLanguageName(answer.to) + " on this computer." : answer.error);
            });
    }

    // The text's language becomes the target, and the translation the text.
    void swap()
    {
        const int from = source(), to = ComboBox_GetCurSel(item(To));
        if (from < 1) return;
        ComboBox_SetCurSel(item(From), to + 1);
        ComboBox_SetCurSel(item(To), from - 1);
        if (const auto translated = windowText(item(Result)); !translated.empty()) {
            SetWindowTextW(item(Source), translated.c_str());
            SetWindowTextW(item(Result), L"");
        }
        enable();
    }

    Translation& translation;
    std::string text;
    std::vector<std::string> codes;
    bool busy = false;
    int found = 0;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
};
}

void Window::translateText(const std::string& text)
{
    // A Tor window downloads nothing around Tor.
    if (tor || closing || !app.translation || !IsWindowEnabled(hwnd)) return;
    TranslateDialog(*app.translation, text).run(hwnd, L"Translate", 560, 470, true);
}

void Window::translateSelection()
{
    if (!tab() || !tab()->page) return;
    askWorld(*tab(), L"summit-selection", pageselection::kSelectionForFindScript, [](Tab& tab, std::optional<std::string> selected) {
        const auto text = Trim(selected.value_or(""));
        if (text.empty()) {
            MessageBeep(MB_OK);
            return;
        }
        // Not inside its page's own answer.
        onMain([id = tab.id, text] {
            if (auto* tab = tabWithID(id)) tab->window.translateText(text);
        });
    });
}
}
