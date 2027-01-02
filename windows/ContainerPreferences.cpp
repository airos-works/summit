#include "Browser.h"
#include "DialogLook.h"
#include "Containers.h"
#include "Menu.h"
#include "PanelDialog.h"
#include "Preferences.h"
#include "core/ContainerHistory.h"
#include "core/ContainerRules.h"
#include "core/EntryProblems.h"
#include <commctrl.h>
#include <windowsx.h>

// Preferences, Containers (#1032): as the other desktops have it
// (linux/gnome/ContainerPreferences.cpp).
namespace summit::win {
namespace {
using Kind = PreferenceRow::Kind;

Containers* containers() { return Application::shared ? Application::shared->containers.get() : nullptr; }
std::wstring shownName(const std::string& name) { return wide(DisplayText(name, 60)); }

int indexOf(const std::vector<ContainerLook>& all, const std::string& value)
{
    for (size_t i = 0; i < all.size(); ++i) if (value == all[i].value) return int(i);
    return 0;
}

class ContainerDialog final : public PanelDialog {
public:
    explicit ContainerDialog(Containers::Container& container) : container(container) { }

private:
    enum { Name = 10, Color, Icon, Note, Problem };
    HWND choice(const wchar_t* label, int id, const std::vector<ContainerLook>& all, const std::string& value)
    {
        add(L"STATIC", label, 0, -1);
        const auto box = add(WC_COMBOBOXW, L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, id);
        for (const auto& one : all) ComboBox_AddString(box, one.name);
        ComboBox_SetCurSel(box, indexOf(all, value));
        return box;
    }
    HWND create() override
    {
        add(L"STATIC", L"&Name", 0, -1);
        const auto name = add(L"EDIT", wide(container.name), WS_TABSTOP | ES_AUTOHSCROLL, Name, WS_EX_CLIENTEDGE);
        // What the engine takes.
        SendMessageW(name, EM_SETLIMITTEXT, 256, 0);
        choice(L"&Colour", Color, containerColors(), container.color);
        choice(L"&Icon", Icon, containerIcons(), container.icon);
        add(L"STATIC", L"Its tabs keep cookies and site data of their own. Extensions show the icon.", SS_NOPREFIX, Note);
        SendMessageW(add(L"STATIC", L"", SS_NOPREFIX, Problem), WM_SETFONT, reinterpret_cast<WPARAM>(bold), FALSE);
        add(L"BUTTON", container.id ? L"&Save" : L"C&reate", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK);
        add(L"BUTTON", L"Cancel", WS_TABSTOP, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0);
        return name;
    }
    void restyled() override { SendMessageW(item(Problem), WM_SETFONT, reinterpret_cast<WPARAM>(bold), FALSE); }
    void layout(int width, int height) override
    {
        const int margin = px(16), inside = width - 2 * margin, label = px(76), bottom = height - margin - px(30);
        int y = margin;
        for (int id : { Name, Color, Icon }) {
            PanelDialog::place(GetWindow(item(id), GW_HWNDPREV), margin, y + px(5), label, px(20));
            place(id, margin + label, y, inside - label, id == Name ? px(28) : px(240));
            y += px(37);
        }
        const int tall = textHeight(font, windowText(item(Note)), inside);
        place(Note, margin, y, inside, tall);
        y += tall + px(8);
        place(Problem, margin, y, inside, std::max(0, bottom - px(8) - y));
        const int cancel = buttonWidth(IDCANCEL), ok = buttonWidth(IDOK);
        place(IDCANCEL, width - margin - cancel, bottom, cancel, px(30));
        place(IDOK, width - margin - cancel - px(8) - ok, bottom, ok, px(30));
    }
    void command(int id, int code) override
    {
        if (id == Name && code == EN_CHANGE) SetWindowTextW(item(Problem), L"");
        if (id != IDOK) return;
        const auto name = Trim(utf8(windowText(item(Name))));
        if (name.empty()) {
            SetWindowTextW(item(Problem), L"Give it a name.");
            sayProblem(item(Problem), L"Give it a name.");
            MessageBeep(MB_ICONWARNING);
            SetFocus(item(Name));
            return;
        }
        container.name = name;
        container.color = containerColors()[size_t(std::max(0, ComboBox_GetCurSel(item(Color))))].value;
        container.icon = containerIcons()[size_t(std::max(0, ComboBox_GetCurSel(item(Icon))))].value;
        finish(IDOK);
    }
    Containers::Container& container;
};

class SiteRuleDialog final : public PanelDialog {
public:
    std::string site;
    uint32_t container = 0;

private:
    enum { Site = 10, Place, Problem };
    std::vector<uint32_t> ids;
    HWND create() override
    {
        add(L"STATIC", L"&Site", 0, -1);
        const auto field = add(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, Site, WS_EX_CLIENTEDGE);
        setCue(field, L"example.com");
        add(L"STATIC", L"&Opens in", 0, -1);
        const auto box = add(WC_COMBOBOXW, L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, Place);
        if (const auto* self = containers())
            for (const auto& one : self->all()) {
                if (self->temporary(one.id)) continue;
                ids.push_back(one.id);
                ComboBox_AddString(box, shownName(one.name).c_str());
            }
        ComboBox_SetCurSel(box, 0);
        SendMessageW(add(L"STATIC", L"", SS_NOPREFIX, Problem), WM_SETFONT, reinterpret_cast<WPARAM>(bold), FALSE);
        add(L"BUTTON", L"&Add", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK);
        add(L"BUTTON", L"Cancel", WS_TABSTOP, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0);
        return field;
    }
    void restyled() override { SendMessageW(item(Problem), WM_SETFONT, reinterpret_cast<WPARAM>(bold), FALSE); }
    void layout(int width, int height) override
    {
        const int margin = px(16), inside = width - 2 * margin, label = px(76), bottom = height - margin - px(30);
        int y = margin;
        for (int id : { Site, Place }) {
            PanelDialog::place(GetWindow(item(id), GW_HWNDPREV), margin, y + px(5), label, px(20));
            place(id, margin + label, y, inside - label, id == Site ? px(28) : px(240));
            y += px(37);
        }
        place(Problem, margin, y, inside, std::max(0, bottom - px(8) - y));
        const int cancel = buttonWidth(IDCANCEL), ok = buttonWidth(IDOK);
        place(IDCANCEL, width - margin - cancel, bottom, cancel, px(30));
        place(IDOK, width - margin - cancel - px(8) - ok, bottom, ok, px(30));
    }
    void command(int id, int code) override
    {
        if (id == Site && code == EN_CHANGE) SetWindowTextW(item(Problem), L"");
        if (id != IDOK) return;
        const auto typed = Trim(utf8(windowText(item(Site))));
        const auto at = ComboBox_GetCurSel(item(Place));
        if (const auto wrong = desktop::ContainerSiteProblem(typed); !wrong.empty() || at < 0) {
            const auto text = wrong.empty() ? std::wstring(L"Choose a container.") : wide(wrong);
            SetWindowTextW(item(Problem), text.c_str());
            sayProblem(item(Problem), text);
            MessageBeep(MB_ICONWARNING);
            SetFocus(item(wrong.empty() ? Place : Site));
            return;
        }
        site = typed;
        container = ids[size_t(at)];
        finish(IDOK);
    }
};
}

// Turning it off asks what becomes of its pages; Cancel is what Enter and
// Escape mean.
static void setOwnHistory(uint32_t id, bool on)
{
    auto& app = *Application::shared;
    const auto* container = app.containers ? app.containers->find(id) : nullptr;
    if (!container || on == app.hasOwnHistory(id)) return refreshPreferences();
    const auto name = shownName(container->name);
    std::string error;
    if (on) error = app.giveOwnHistory(id);
    else {
        bool merge = false;
        if (const auto text = app.endOwnHistoryText(id); !text.empty()) {
            const auto title = L"Turn off own history for “" + name + L"”?";
            const TASKDIALOG_BUTTON buttons[] = { { 100, L"&Add to shared history" }, { 101, L"&Delete history" } };
            TASKDIALOGCONFIG config { sizeof(config) };
            config.hwndParent = preferencesWindow();
            config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
            config.dwCommonButtons = TDCBF_CANCEL_BUTTON;
            config.pButtons = buttons;
            config.cButtons = UINT(std::size(buttons));
            config.nDefaultButton = IDCANCEL;
            config.pszWindowTitle = L"Summit";
            config.pszMainInstruction = title.c_str();
            config.pszContent = text.c_str();
            int answer = 0;
            if (FAILED(showTaskDialog(&config, &answer, nullptr, nullptr)) || (answer != 100 && answer != 101)) return refreshPreferences();
            merge = answer == 100;
        }
        error = app.endOwnHistory(id, merge);
    }
    refreshPreferences();
    if (!error.empty())
        showMessage(preferencesWindow(), (on ? L"Summit could not turn on the container’s history: " : L"Summit could not turn off the container’s history: ") + wide(error), L"Own history", MB_OK | MB_ICONWARNING);
}

PreferencePage containersPage(Application& app)
{
    auto& self = *app.containers;
    PreferencePage page { "containers", L"Containers", L"\uE71D", {} };
    auto& rows = page.rows;

    PreferenceRow place;
    place.kind = Kind::Choice;
    place.id = "container-new-tabs";
    place.title = L"New tabs open in";
    place.detail = L"New tab, Ctrl+T and the New tab button; not links, and not private windows.";
    std::vector<int64_t> choices { kNewTabsNoContainer, kNewTabsTemporary };
    place.choices = { L"No container", L"A new temporary container" };
    // The list's order is that of `ids`, whatever changes meanwhile.
    std::vector<uint32_t> ids;
    std::vector<std::wstring> items;
    for (const auto& one : self.all()) {
        ids.push_back(one.id);
        const bool temporary = self.temporary(one.id);
        const auto hosts = ContainerRuleHosts(app.profile.containerRules, one.id);
        const auto colors = containerColors();
        items.push_back(shownName(one.name) + L"\t" + (temporary ? L"Temporary: goes with its last tab"
            : colors[size_t(indexOf(colors, one.color))].name + (hosts.empty() ? std::wstring() : L", " + std::to_wstring(hosts.size()) + (hosts.size() == 1 ? L" site" : L" sites"))));
        if (temporary) continue;
        choices.push_back(one.id);
        place.choices.push_back(shownName(one.name));
    }
    const auto chosen = std::ranges::find(choices, app.profile.newTabContainer);
    place.chosen = chosen == choices.end() ? 0 : int(chosen - choices.begin());
    place.choose = [choices](int index) {
        if (auto* self = containers()) self->setForNewTab(choices[size_t(index)]);
    };
    rows.push_back(std::move(place));

    PreferenceRow list;
    list.kind = Kind::List;
    list.id = "container-create";
    list.title = L"Containers";
    list.detail = L"Each container keeps its own cookies and site data. Temporary ones are deleted when their last tab closes.";
    list.items = std::move(items);
    list.empty = L"No containers";
    // The container of a line, unless it has gone.
    auto at = [ids](int item) {
        const auto* self = containers();
        return self && size_t(item) < ids.size() ? self->find(ids[size_t(item)]) : nullptr;
    };
    list.buttons = {
        { L"New container…", [](int) {
            Containers::Container made { 0, "", "blue", "circle" };
            if (ContainerDialog(made).run(preferencesWindow(), L"New container", 420, 240) != IDOK) return;
            if (auto* self = containers(); self && !self->create(made.name, made.color, made.icon))
                showMessage(preferencesWindow(), L"The container could not be made.", L"New container", MB_OK | MB_ICONWARNING);
        } },
        { L"Edit…", [at](int item) {
            const auto* found = at(item);
            if (!found) return;
            const auto before = *found;
            auto next = before;
            if (ContainerDialog(next).run(preferencesWindow(), L"Edit container", 420, 240) != IDOK) return;
            // Only what was changed: a temporary one that is edited stays.
            if (next.name == before.name && next.color == before.color && next.icon == before.icon) return;
            if (auto* self = containers(); self && self->find(next.id)) self->update(next.id, next.name, next.color, next.icon);
        }, true },
        { L"Clear data…", [at](int item) {
            const auto* found = at(item);
            if (!found) return;
            const auto id = found->id;
            const auto name = shownName(found->name);
            if (!askQuestion(preferencesWindow(), L"Clear the website data of “" + name + L"”?", L"Its cookies and website data are deleted. It signs you out of its sites.", L"Clear")) return;
            if (auto* self = containers(); self && self->find(id))
                self->clearData(id, [name] {
                    if (const auto over = preferencesWindow(); Application::shared && !Application::shared->windows.empty() && over)
                        Application::shared->windows.back()->announce(L"Cleared the website data of “" + name + L"”.");
                });
        }, true },
        { L"Delete…", [at](int item) {
            const auto* found = at(item);
            if (!found) return;
            const auto id = found->id;
            if (!askQuestion(preferencesWindow(), L"Delete the container “" + shownName(found->name) + L"”?", wide(DeleteContainerText(Application::shared->hasOwnHistory(id))), L"Delete")) return;
            if (auto* self = containers()) self->remove(id);
        }, true } };
    rows.push_back(std::move(list));

    // A history of a container's own (#1318).
    if (app.ownHistories && choices.size() > 2) {
        PreferenceRow heading;
        heading.kind = Kind::Heading;
        heading.id = "container-history";
        heading.title = L"Own history";
        rows.push_back(std::move(heading));
        PreferenceRow note;
        note.kind = Kind::Note;
        note.detail = L"The pages visited in such a container, their suggestions and what is typed into forms are kept apart. It begins empty, and is not synced; neither are the container’s open tabs.";
        rows.push_back(std::move(note));
        for (const auto& one : self.all()) {
            if (self.temporary(one.id)) continue;
            PreferenceRow own;
            own.kind = Kind::Toggle;
            own.id = "container-history-" + std::to_string(one.id);
            own.title = L"Keep “" + shownName(one.name) + L"” apart";
            own.detail = app.ownHistoryText(one.id);
            own.on = app.hasOwnHistory(one.id);
            own.toggle = [id = one.id](bool on) { setOwnHistory(id, on); };
            rows.push_back(std::move(own));
        }
    }

    PreferenceRow sites;
    sites.kind = Kind::List;
    sites.id = "container-sites";
    sites.title = L"Sites that always open in a container";
    sites.detail = L"With their subdomains, also from links in other containers. A tab’s menu has this too.";
    sites.empty = L"No sites";
    std::vector<std::string> hosts;
    for (const auto& one : self.all())
        for (const auto& host : ContainerRuleHosts(app.profile.containerRules, one.id)) {
            hosts.push_back(host);
            sites.items.push_back(wide(host) + L"\t" + shownName(one.name));
        }
    // Rules of another device for a container this one does not have (#683).
    for (const auto& [name, waiting] : WaitingContainerRules(app.profile.containerRules))
        for (const auto& host : waiting) {
            hosts.push_back(host);
            sites.items.push_back(wide(host) + L"\tWaits for a container named “" + shownName(name) + L"”");
        }
    const bool lasting = choices.size() > 2;
    sites.buttons = {
        { L"Add site…", [lasting](int) {
            if (!lasting) {
                showMessage(preferencesWindow(), L"Make a container first.", L"Add site", MB_OK | MB_ICONINFORMATION);
                return;
            }
            SiteRuleDialog dialog;
            if (dialog.run(preferencesWindow(), L"Add site", 420, 180) != IDOK) return;
            if (auto* self = containers()) self->setRule(dialog.site, dialog.container);
        } },
        { L"Remove", [hosts](int item) {
            if (auto* self = containers(); self && size_t(item) < hosts.size()) self->setRule(hosts[size_t(item)], 0);
        }, true } };
    rows.push_back(std::move(sites));
    return page;
}

} // namespace summit::win
