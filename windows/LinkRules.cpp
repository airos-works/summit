#include "Browser.h"
#include "Containers.h"
#include "LinkRules.h"
#include "Menu.h"
#include "PanelDialog.h"
#include <commctrl.h>
#include <windowsx.h>

// The editors for the rules for links (#715, core/LinkRouting.h), which
// PreferencePages.cpp lists. docs/windows.md.
namespace summit::win {
namespace {
constexpr routing::Match kMatches[] = { routing::Match::Site, routing::Match::Pattern, routing::Match::Contains, routing::Match::Any };

bool hasContainer(const std::string& name)
{
    const auto* self = Application::shared ? Application::shared->containers.get() : nullptr;
    return self && self->named(name);
}

// Profiles, which Windows does not have, and a container or space that is not
// here; or empty.
std::wstring missingPlace(const routing::Rule& rule)
{
    std::wstring names;
    for (const auto& [kind, name] : { std::pair<const wchar_t*, std::string>(L"container ", hasContainer(rule.container) ? std::string() : rule.container), { L"space ", Application::shared->spaceNamed(rule.space) ? std::string() : rule.space }, { L"profile ", rule.profile } })
        if (!name.empty()) names += (names.empty() ? L"" : L", ") + std::wstring(kind) + wide(DisplayText(name, 60));
    return names;
}

class RuleDialog final : public PanelDialog {
public:
    explicit RuleDialog(routing::Rule& rule) : rule(rule) { }

private:
    enum { Match = 10, Text, Target, Place, Container, Pages, Enabled, Note, Problem };

    HWND choice(const wchar_t* label, int id, const std::vector<const wchar_t*>& names, int selected)
    {
        add(L"STATIC", label, 0, -1);
        const auto box = add(WC_COMBOBOXW, L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, id);
        for (const auto* name : names) ComboBox_AddString(box, name);
        ComboBox_SetCurSel(box, selected);
        return box;
    }
    HWND create() override
    {
        std::vector<const wchar_t*> matches { L"A site", L"An address pattern", L"Text in the address" };
        // Only a rule for an application can be for any address.
        if (!rule.source.empty()) matches.push_back(L"Any address");
        choice(L"&Links to", Match, matches, std::min<int>(int(std::ranges::find(kMatches, rule.match) - kMatches), int(matches.size()) - 1));
        add(L"STATIC", L"&Address", 0, -1);
        const auto text = add(L"EDIT", wide(rule.text), WS_TABSTOP | ES_AUTOHSCROLL, Text, WS_EX_CLIENTEDGE);
        SendMessageW(text, EM_SETLIMITTEXT, routing::kMaxText, 0);
        choice(L"&Open in", Target, { L"A tab", L"A new window", L"A private window", L"A small window" }, std::clamp(int(rule.target) - 1, 0, 3));
        choice(L"S&pace", Place, { L"The one on show" }, 0);
        for (const auto& entry : Application::shared->spaces()) {
            ComboBox_AddString(item(Place), wide(DisplayText(entry.space.name, 60)).c_str());
            places.push_back(entry.space.name);
        }
        if (const auto* named = Application::shared->spaceNamed(rule.space); !rule.space.empty() && !named) {
            ComboBox_AddString(item(Place), (wide(DisplayText(rule.space, 60)) + L" (not here)").c_str());
            places.push_back(rule.space);
            ComboBox_SetCurSel(item(Place), int(places.size()));
        } else if (named) ComboBox_SetCurSel(item(Place), 1 + int(std::ranges::find(places, named->space.name) - places.begin()));
        if (const auto* containers = Application::shared->containers.get()) {
            // By name: that is what a rule keeps, and other devices know.
            std::vector<std::wstring> shown { L"No container" };
            boxes = { "" };
            for (const auto& one : containers->all())
                if (!containers->temporary(one.id)) {
                    boxes.push_back(one.name);
                    shown.push_back(wide(DisplayText(one.name, 60)));
                }
            auto at = std::ranges::find_if(boxes, [&](const auto& name) { return containers->named(name) == containers->named(rule.container) && name.empty() == rule.container.empty(); });
            if (at == boxes.end()) {
                boxes.push_back(rule.container);
                shown.push_back(wide(DisplayText(rule.container, 60)) + L" (not on this computer)");
                at = boxes.end() - 1;
            }
            std::vector<const wchar_t*> names;
            for (const auto& one : shown) names.push_back(one.c_str());
            choice(L"&In container", Container, names, int(at - boxes.begin()));
        }
        Button_SetCheck(add(L"BUTTON", L"Also links from one &site to another", WS_TABSTOP | BS_AUTOCHECKBOX, Pages), rule.pages);
        Button_SetCheck(add(L"BUTTON", L"&Use this rule", WS_TABSTOP | BS_AUTOCHECKBOX, Enabled), rule.enabled);
        std::wstring note;
        if (!rule.source.empty()) note = L"Only for links from " + wide(DisplayText(rule.source, 80)) + L". Windows does not say which application a link comes from, so the rule is not used here.";
        else if (const auto place = missingPlace(rule); !place.empty()) note = L"The rule also names " + place + L" of another device. That is not here, so its links open as usual.";
        add(L"STATIC", note, SS_NOPREFIX, Note);
        SendMessageW(add(L"STATIC", L"", SS_NOPREFIX, Problem), WM_SETFONT, reinterpret_cast<WPARAM>(bold), FALSE);
        add(L"BUTTON", L"&Save", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK);
        add(L"BUTTON", L"Cancel", WS_TABSTOP, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0);
        update();
        return text;
    }
    void restyled() override { SendMessageW(item(Problem), WM_SETFONT, reinterpret_cast<WPARAM>(bold), FALSE); }
    void update()
    {
        const auto match = kMatches[std::max(0, ComboBox_GetCurSel(item(Match)))];
        setCue(item(Text), match == routing::Match::Site ? L"example.com" : match == routing::Match::Pattern ? L"*.example.com/docs/*" : match == routing::Match::Contains ? L"/watch?" : L"");
        EnableWindow(item(Text), match != routing::Match::Any);
        // Private windows have no containers.
        if (!places.empty()) EnableWindow(item(Container), routing::Target(ComboBox_GetCurSel(item(Target)) + 1) != routing::Target::PrivateWindow);
        SetWindowTextW(item(Problem), L"");
    }
    void layout(int width, int height) override
    {
        const int margin = px(16), inside = width - 2 * margin, label = px(places.empty() ? 76 : 92), bottom = height - margin - px(30);
        int y = margin;
        for (int id : { Match, Text, Target, Place, Container }) {
            if (!item(id)) continue;
            place(GetWindow(item(id), GW_HWNDPREV), margin, y + px(5), label, px(20));
            place(id, margin + label, y, inside - label, id == Text ? px(28) : px(240));
            y += px(37);
        }
        for (int id : { Pages, Enabled }) {
            place(id, margin + label, y, inside - label, px(24));
            y += px(28);
        }
        y += px(6);
        const auto note = windowText(item(Note));
        const int tall = note.empty() ? 0 : textHeight(font, note, inside);
        place(Note, margin, y, inside, tall);
        if (tall) y += tall + px(8);
        place(Problem, margin, y, inside, std::max(0, bottom - px(8) - y));
        const int cancel = buttonWidth(IDCANCEL), ok = buttonWidth(IDOK);
        place(IDCANCEL, width - margin - cancel, bottom, cancel, px(30));
        place(IDOK, width - margin - cancel - px(8) - ok, bottom, ok, px(30));
    }
    void command(int id, int code) override
    {
        if ((id == Match || id == Target) && code == CBN_SELCHANGE) update();
        if (id != IDOK) return;
        auto next = rule;
        next.match = kMatches[std::max(0, ComboBox_GetCurSel(item(Match)))];
        next.text = next.match == routing::Match::Any ? std::string() : utf8(windowText(item(Text)));
        next.target = routing::Target(ComboBox_GetCurSel(item(Target)) + 1);
        const int at = ComboBox_GetCurSel(item(Place));
        next.space = at > 0 && size_t(at) <= places.size() ? places[size_t(at) - 1] : std::string();
        if (!boxes.empty()) next.container = boxes[size_t(std::max(0, ComboBox_GetCurSel(item(Container))))];
        next.pages = Button_GetCheck(item(Pages)) == BST_CHECKED;
        next.enabled = Button_GetCheck(item(Enabled)) == BST_CHECKED;
        next = routing::Cleaned(std::move(next));
        if (const auto wrong = routing::Problem(next); !wrong.empty()) {
            SetWindowTextW(item(Problem), wide(wrong).c_str());
            sayProblem(item(Problem), wide(wrong));
            MessageBeep(MB_ICONWARNING);
            SetFocus(item(Text));
            return;
        }
        rule = std::move(next);
        finish(IDOK);
    }
    routing::Rule& rule;
    std::vector<std::string> places; // the names after the first
    // What the entries of In container stand for; none without containers.
    std::vector<std::string> boxes;
};
static_assert(int(routing::Target::Tab) == 1 && int(routing::Target::SmallWindow) == 4);

class TestDialog final : public PanelDialog {
public:
    explicit TestDialog(const routing::Rules& rules) : rules(rules) { }

private:
    enum { Link = 10, Answer };
    HWND create() override
    {
        add(L"STATIC", L"&Address of a link from another application", 0, -1);
        const auto link = add(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, Link, WS_EX_CLIENTEDGE);
        setCue(link, L"https://example.com/page");
        add(L"STATIC", L"", SS_NOPREFIX, Answer);
        add(L"BUTTON", L"Close", WS_TABSTOP | BS_DEFPUSHBUTTON, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDCANCEL, 0);
        update();
        return link;
    }
    void update()
    {
        const auto typed = Trim(utf8(windowText(item(Link))));
        const auto url = typed.find("://") == typed.npos ? "https://" + typed : typed;
        auto text = typed.empty() ? std::wstring(L"Type or paste an address to see where it opens.") : wide(routing::Explain(rules, { url, "", true }));
        const auto decision = routing::Route(rules, { url, "", true });
        if (typed.empty()) { }
        else if (!decision.profile.empty()) text += L" Summit for Windows has no profiles, so here it opens as usual.";
        else if (!decision.container.empty() && !hasContainer(decision.container)) text += L" There is no container of that name here, so it opens as usual.";
        else if (!decision.space.empty() && !Application::shared->spaceNamed(decision.space)) text += L" There is no space of that name here, so it opens as usual.";
        SetWindowTextW(item(Answer), text.c_str());
        if (!typed.empty()) sayProblem(item(Answer), text);
    }
    void layout(int width, int height) override
    {
        const int margin = px(16), inside = width - 2 * margin, bottom = height - margin - px(30);
        place(GetWindow(item(Link), GW_HWNDPREV), margin, margin, inside, px(20));
        place(Link, margin, margin + px(24), inside, px(28));
        place(Answer, margin, margin + px(64), inside, bottom - margin - px(72));
        place(IDCANCEL, width - margin - buttonWidth(IDCANCEL), bottom, buttonWidth(IDCANCEL), px(30));
    }
    void command(int id, int code) override
    {
        if (id == Link && code == EN_CHANGE) update();
    }
    const routing::Rules& rules;
};
}

std::wstring linkRuleText(const routing::Rule& rule)
{
    static constexpr const wchar_t* places[] = { L"As usual", L"A tab", L"A new window", L"A private window", L"A small window" };
    auto text = rule.match == routing::Match::Any ? L"Links from " + wide(DisplayText(rule.source, 60))
        : rule.match == routing::Match::Contains ? L"Addresses with “" + wide(DisplayText(rule.text, 80)) + L"”" : wide(DisplayText(rule.text, 80));
    // Short: the list can be narrow.
    if (!rule.enabled) return text + L"\tOff";
    text += std::wstring(L"\t") + places[std::clamp(int(rule.target), 0, 4)];
    if (!rule.space.empty() && Application::shared->spaceNamed(rule.space)) text += L", space " + wide(DisplayText(rule.space, 60));
    if (!rule.container.empty() && hasContainer(rule.container)) text += L", container " + wide(DisplayText(rule.container, 60));
    if (const auto place = missingPlace(rule); !place.empty()) text += L", " + place;
    return text;
}

bool editLinkRule(HWND over, routing::Rule& rule, bool added)
{
    return RuleDialog(rule).run(over, added ? L"Add link rule" : L"Edit link rule", 440, Application::shared->containers ? 404 : 367) == IDOK;
}

void testLinkRules(HWND over, const routing::Rules& rules) { TestDialog(rules).run(over, L"Test a link", 460, 210); }

} // namespace summit::win
