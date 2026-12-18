// First-run setup (#647, core/FirstRun.h): a sheet over the first window.
#include "FirstRunWindow.h"
#include "DefaultBrowser.h"
#include "Messages.h"
#include "core/Address.h"
#include "core/FirstRun.h"
#include "core/OwnConnections.h"
#include <Button.h>
#include <CardLayout.h>
#include <CheckBox.h>
#include <GroupView.h>
#include <LayoutBuilder.h>
#include <RadioButton.h>
#include <StringView.h>
#include <TextView.h>

namespace summit {
namespace {
constexpr uint32 kRecommended = 'frrc', kCustomise = 'frcu', kNext = 'frnx', kBackStep = 'frbk', kMasterToggled = 'frms',
    kImport = 'frim';

BStringView* MakeTitle(const char* text)
{
    auto* title = new BStringView(nullptr, text);
    BFont font(be_bold_font);
    font.SetSize(font.Size() * 1.3f);
    title->SetFont(&font);
    return title;
}

// Wrapped text that sizes to its contents.
BTextView* MakeText(const std::string& text, bool dim = false)
{
    auto* view = new BTextView("text");
    view->SetText(text.c_str());
    view->MakeEditable(false);
    view->MakeSelectable(false);
    view->SetWordWrap(true);
    view->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
    rgb_color color = ui_color(B_PANEL_TEXT_COLOR);
    if (dim) color = tint_color(color, color.Brightness() > 128 ? B_LIGHTEN_1_TINT : B_DARKEN_2_TINT);
    view->SetFontAndColor(be_plain_font, B_FONT_ALL, &color);
    view->SetExplicitMinSize(BSize(460, B_SIZE_UNSET));
    view->SetExplicitPreferredSize(BSize(460, B_SIZE_UNSET));
    return view;
}
}

FirstRunWindow::FirstRunWindow(BWindow* parent, BMessenger application, BMessenger browser, const Profile& profile, bool first)
    : BWindow(BRect(0, 0, 560, 440), "Set Up Summit", B_TITLED_WINDOW_LOOK, B_MODAL_SUBSET_WINDOW_FEEL,
        B_NOT_ZOOMABLE | B_NOT_RESIZABLE | B_AUTO_UPDATE_SIZE_LIMITS | B_ASYNCHRONOUS_CONTROLS | (first ? B_NOT_CLOSABLE : 0))
    , fApplication(application), fBrowser(browser), fFirst(first), fChoices(firstrun::Recommended(profile))
{
    if (parent) AddToSubset(parent);
    fCards = new BCardLayout();
    auto* cards = new BView("first-run-cards", 0, fCards);
    cards->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);

    // 0: welcome.
    auto* welcome = new BGroupView(B_VERTICAL, 10);
    BLayoutBuilder::Group<>(welcome)
        .Add(MakeTitle(first ? "Welcome to Summit" : "Set Up Summit"))
        .Add(MakeText(first ? "Summit is set up to protect your privacy: it blocks trackers and ads from other sites, adds "
                              "noise to fingerprinting and searches with DuckDuckGo. It makes a few connections of its own "
                              "(updates, filter lists, safety lists); none is made before you choose here."
                            : "Review Summit's own connections, the search engine, the protection level, passwords and the "
                              "default browser. Your current settings are chosen on every page."))
        .Add(MakeText(first ? "Use Recommended Settings keeps exactly these defaults. Customise lets you choose the connections, "
                              "the search engine, the protection level, importing, passwords and the default browser. You can "
                              "change everything later in Preferences, or with File › Run Setup Again."
                            : "Keep Current Settings changes nothing. Customise goes through the pages.", true))
        .AddGlue();
    fCards->AddView(welcome);

    // 1: Summit's own connections (#625).
    auto* connections = new BGroupView(B_VERTICAL, 4);
    fMaster = new BCheckBox("first-run-connections", "Summit may make its own connections", new BMessage(kMasterToggled));
    fMaster->SetValue(fChoices.ownConnections);
    BLayoutBuilder::Group<> list(connections);
    list.Add(MakeTitle("Summit's own connections"))
        .Add(MakeText("Requests Summit makes by itself, not for a page you open. Each says where it goes.", true))
        .Add(fMaster);
    for (const auto& connection : kOwnConnections) {
        if (!connection.switchable) continue;
        auto* box = new BCheckBox(connection.id, connection.name, nullptr);
        box->SetValue(!fChoices.ownConnectionsOff.contains(connection.id));
        box->SetToolTip((std::string(connection.destination) + "; " + connection.when + ".\nOff: " + connection.whenOff + ".").c_str());
        fConnections.emplace_back(connection.id, box);
        list.AddGroup(B_HORIZONTAL, 0).AddStrut(16).Add(box).AddGlue().End();
    }
    list.AddGlue();
    fCards->AddView(connections);

    // 2: search engine.
    auto* search = new BGroupView(B_VERTICAL, 4);
    BLayoutBuilder::Group<> searchList(search);
    searchList.Add(MakeTitle("Search engine")).Add(MakeText("For what you type in the address field that is not an address.", true));
    std::vector<std::string> ids;
    std::map<std::string, std::string> names;
    for (const auto& engine : SearchEngines())
        if (!engine.id.starts_with("extension:")) ids.push_back(engine.id), names[engine.id] = engine.name;
    for (const auto& id : firstrun::EngineOrder(ids)) {
        auto* radio = new BRadioButton(id.c_str(), names[id].c_str(), nullptr);
        radio->SetValue(id == fChoices.searchEngine);
        fEngines.emplace_back(id, radio);
        searchList.Add(radio).AddGroup(B_HORIZONTAL, 0).AddStrut(22).Add(MakeText(std::string(firstrun::EngineBlurb(id)), true)).End();
    }
    searchList.AddGlue();
    fCards->AddView(search);

    // 3: protection level.
    auto* protection = new BGroupView(B_VERTICAL, 4);
    BLayoutBuilder::Group<> levels(protection);
    levels.Add(MakeTitle("Protection")).Add(MakeText("Against trackers, ads and fingerprinting, for every site. A site can have its "
                                             "own level from the shield in the toolbar.", true));
    for (const auto& level : firstrun::Levels()) {
        auto* radio = new BRadioButton(std::string(level.id).c_str(), std::string(level.label).c_str(), nullptr);
        radio->SetValue(level.id == fChoices.contentBlocking);
        fLevels.emplace_back(std::string(level.id), radio);
        levels.Add(radio).AddGroup(B_HORIZONTAL, 0).AddStrut(22).Add(MakeText(std::string(level.blurb), true)).End();
    }
    levels.AddGlue();
    fCards->AddView(protection);

    // 4: import, passwords, default browser.
    auto* rest = new BGroupView(B_VERTICAL, 4);
    BLayoutBuilder::Group<> others(rest);
    others.Add(MakeTitle("Bookmarks, passwords and links"))
        .AddGroup(B_HORIZONTAL, 8)
            .Add(new BButton("first-run-import", "Import Bookmarks and History…", new BMessage(kImport)))
            .AddGlue()
        .End()
        .Add(MakeText("From WebPositive, or from a bookmarks file another browser exported.", true))
        .AddStrut(6);
    auto addPasswords = [&](const std::string& id, const std::string& label) {
        auto* radio = new BRadioButton(id.c_str(), label.c_str(), nullptr);
        radio->SetValue(id == fChoices.passwords);
        fPasswords.emplace_back(id, radio);
        others.Add(radio);
    };
    addPasswords("summit", "Summit saves passwords (encrypted, on this computer)");
    for (const auto& manager : firstrun::PasswordManagers())
        addPasswords(std::string(manager.id), "Use " + std::string(manager.name) + " (opens its page to install the extension)");
    addPasswords("none", "Do not save passwords");
    fDefault = new BCheckBox("first-run-default", "Make Summit the default browser", nullptr);
    const auto state = QueryDefaultBrowser();
    if (state.isDefault) {
        fDefault->SetLabel("Summit is the default browser");
        fDefault->SetValue(B_CONTROL_ON);
        fDefault->SetEnabled(false);
    }
    others.AddStrut(6).Add(fDefault).AddGlue();
    fCards->AddView(rest);

    fBack = new BButton("first-run-back", "Back", new BMessage(kBackStep));
    fSecondary = new BButton("first-run-customise", "Customise…", new BMessage(kCustomise));
    fPrimary = new BButton("first-run-recommended", "Use Recommended Settings", new BMessage(kRecommended));
    fStep = new BStringView("first-run-step", "");
    BLayoutBuilder::Group<>(this, B_VERTICAL, 12)
        .SetInsets(B_USE_WINDOW_SPACING)
        .Add(cards)
        .AddGroup(B_HORIZONTAL, 8)
            .Add(fStep)
            .AddGlue()
            .Add(fBack)
            .Add(fSecondary)
            .Add(fPrimary)
        .End();
    ShowPage(0);
    if (parent) {
        // Centred over the window, a little below its top.
        Lock();
        const BRect frame = parent->Frame();
        MoveTo(frame.left + (frame.Width() - Bounds().Width()) / 2, frame.top + 60);
        Unlock();
    }
}

void FirstRunWindow::ShowPage(int32 page)
{
    fPage = page;
    fCards->SetVisibleItem(page);
    const int32 last = fCards->CountItems() - 1;
    // IsHidden(self): its own state (IsHidden() is also true while the
    // window is not shown yet, and a second Show() would unbalance it).
    if (page == 0) {
        if (!fBack->IsHidden(fBack)) fBack->Hide();
        if (fSecondary->IsHidden(fSecondary)) fSecondary->Show();
        fSecondary->SetLabel("Customise…");
        fSecondary->SetMessage(new BMessage(kCustomise));
        fPrimary->SetLabel(fFirst ? "Use Recommended Settings" : "Keep Current Settings");
        fPrimary->SetMessage(new BMessage(kRecommended));
        fStep->SetText("");
    } else {
        if (fBack->IsHidden(fBack)) fBack->Show();
        if (!fSecondary->IsHidden(fSecondary)) fSecondary->Hide();
        fPrimary->SetLabel(page == last ? "Done" : "Next");
        fPrimary->SetMessage(new BMessage(kNext));
        fStep->SetText(("Step " + std::to_string(page) + " of " + std::to_string(last)).c_str());
    }
    SetDefaultButton(fPrimary);
}

void FirstRunWindow::Collect()
{
    fChoices.ownConnections = fMaster->Value() == B_CONTROL_ON;
    fChoices.ownConnectionsOff.clear();
    for (const auto& [id, box] : fConnections)
        if (box->Value() != B_CONTROL_ON) fChoices.ownConnectionsOff.insert(id);
    for (const auto& [id, radio] : fEngines)
        if (radio->Value() == B_CONTROL_ON) fChoices.searchEngine = id;
    for (const auto& [id, radio] : fLevels)
        if (radio->Value() == B_CONTROL_ON) {
            fChoices.contentBlocking = id;
            fChoices.fingerprintingProtection = id != "off";
        }
    for (const auto& [id, radio] : fPasswords)
        if (radio->Value() == B_CONTROL_ON) fChoices.passwords = id;
    fChoices.makeDefaultBrowser = fDefault->IsEnabled() && fDefault->Value() == B_CONTROL_ON;
}

void FirstRunWindow::Finish(bool recommended)
{
    BMessage done(kFirstRunDone);
    done.AddBool("recommended", recommended);
    done.AddBool("first", fFirst);
    done.AddMessenger("window", fBrowser);
    if (!recommended) {
        Collect();
        done.AddBool("own_connections", fChoices.ownConnections);
        for (const auto& id : fChoices.ownConnectionsOff) done.AddString("own_connection_off", id.c_str());
        done.AddString("search_engine", fChoices.searchEngine.c_str());
        done.AddString("content_blocking", fChoices.contentBlocking.c_str());
        done.AddBool("fingerprinting", fChoices.fingerprintingProtection);
        done.AddString("passwords", fChoices.passwords.c_str());
        done.AddBool("make_default", fChoices.makeDefaultBrowser);
    }
    fApplication.SendMessage(&done);
    fDone = true;
    PostMessage(B_QUIT_REQUESTED);
}

bool FirstRunWindow::QuitRequested()
{
    // Closed without choosing (Run Setup Again only): nothing changes.
    return fDone || !fFirst;
}

void FirstRunWindow::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kRecommended: Finish(true); return;
    case kCustomise: ShowPage(1); return;
    case kBackStep: ShowPage(std::max<int32>(0, fPage - 1)); return;
    case kNext:
        if (fPage + 1 < fCards->CountItems()) ShowPage(fPage + 1);
        else Finish(false);
        return;
    case kMasterToggled:
        for (const auto& [id, box] : fConnections) box->SetEnabled(fMaster->Value() == B_CONTROL_ON);
        return;
    case kImport:
        fBrowser.SendMessage(kImportBookmarks);
        return;
    }
    BWindow::MessageReceived(message);
}
}
