#include "Browser.h"
#include "PanelDialog.h"
#include "Preferences.h"
#include "core/Commands.h"
#include "core/Shortcuts.h"

// "Use Arc's shortcuts" (#1373): the keys that would change and those that are
// left out, before anything does. What they are is core/Shortcuts.h's.
namespace summit::win {
namespace {
std::wstring nameOf(const std::string& id)
{
    const auto* command = commands::Find(id);
    return wide(command ? std::string(command->label) : id);
}

std::wstring keysOf(const std::string& keys) { return keys.empty() ? L"none" : shortcutLabel(keys); }

class PresetDialog final : public PanelDialog {
public:
    explicit PresetDialog(const shortcuts::PresetPlan& plan)
    {
        for (const auto& change : plan.changes) text += nameOf(change.id) + L": " + keysOf(change.to) + L" (now " + keysOf(change.from) + L")\r\n";
        if (plan.changes.empty()) text = L"Nothing: they are as in Arc.\r\n";
        if (!plan.left.empty()) text += L"\r\nLeft out:\r\n";
        for (const auto& left : plan.left) text += nameOf(left.id) + L", " + wide(left.keys) + L": " + wide(left.why) + L"\r\n";
        some = !plan.changes.empty();
    }

private:
    enum { Note = 10, List };
    HWND create() override
    {
        add(L"STATIC", L"These shortcuts would &change. Reset all brings Summit’s own back.", 0, Note);
        const auto list = add(L"EDIT", text, WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY, List, WS_EX_CLIENTEDGE);
        add(L"BUTTON", L"&Use them", WS_TABSTOP | (some ? BS_DEFPUSHBUTTON : WS_DISABLED), IDOK);
        add(L"BUTTON", L"Cancel", WS_TABSTOP, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, some ? IDOK : IDCANCEL, 0);
        return some ? item(IDOK) : list;
    }
    void layout(int width, int height) override
    {
        const int margin = px(16), inside = width - 2 * margin, bottom = height - margin - px(30);
        place(Note, margin, margin, inside, px(20));
        place(List, margin, margin + px(26), inside, bottom - px(12) - margin - px(26));
        const int cancel = buttonWidth(IDCANCEL), use = buttonWidth(IDOK);
        place(IDCANCEL, width - margin - cancel, bottom, cancel, px(30));
        place(IDOK, width - margin - cancel - px(8) - use, bottom, use, px(30));
    }
    void command(int id, int) override { if (id == IDOK || id == IDCANCEL) finish(id); }
    std::wstring text;
    bool some = false;
};
}

bool askArcShortcuts(Application& app, HWND owner)
{
    const auto plan = shortcuts::PlanArcPreset(app.profile.shortcuts, [](std::string_view id) { return commandNumber(id) != 0; });
    if (PresetDialog(plan).run(owner, L"Use Arc’s shortcuts", 520, 460, true) != IDOK) return false;
    app.profile.shortcuts = plan.settings;
    return true;
}
}
