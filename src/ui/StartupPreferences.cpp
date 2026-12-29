#include "StartupPreferences.h"
#include "EntryProblem.h"

#include "Messages.h"
#include "SharedProfile.h"
#include "core/Address.h"
#include <Alert.h>
#include <Application.h>
#include <Button.h>
#include <CheckBox.h>
#include <Directory.h>
#include <Entry.h>
#include <FindDirectory.h>
#include <LayoutBuilder.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <Path.h>
#include <PopUpMenu.h>
#include <Roster.h>
#include <ScrollView.h>
#include <StringView.h>
#include <SymLink.h>
#include <TextView.h>
#include <Window.h>
#include <algorithm>
#include <cstring>

namespace summit {
namespace {
constexpr uint32 kStartChosen = 'spst', kPagesEdited = 'sppe', kPagesDue = 'sppd', kPagesLeft = 'sppl', kUseOpen = 'spuo', kLoginToggled = 'splg',
    kAskToggled = 'spas';

// One address a line. Tab moves on to the next control; what is typed is
// kept shortly after, and when the field loses the focus.
class PagesView final : public BTextView {
public:
    PagesView() : BTextView("start-pages") { SetWordWrap(false); }
    void SetOwner(const BMessenger& owner) { fOwner = owner; }
    void KeyDown(const char* bytes, int32 count) override
    {
        if (count == 1 && bytes[0] == B_TAB) BView::KeyDown(bytes, count);
        else BTextView::KeyDown(bytes, count);
    }
    void MakeFocus(bool focus) override
    {
        BTextView::MakeFocus(focus);
        // Text views in a scroll view: its border shows the focus.
        if (auto* scroll = dynamic_cast<BScrollView*>(Parent())) scroll->SetBorderHighlighted(focus);
        if (!focus) fOwner.SendMessage(kPagesLeft);
    }
    void InsertText(const char* text, int32 length, int32 offset, const text_run_array* runs) override
    {
        BTextView::InsertText(text, length, offset, runs);
        fOwner.SendMessage(kPagesEdited);
    }
    void DeleteText(int32 start, int32 finish) override
    {
        BTextView::DeleteText(start, finish);
        fOwner.SendMessage(kPagesEdited);
    }

private:
    BMessenger fOwner;
};

// problem: why a line is not taken, "" when all are.
std::vector<std::string> PagesIn(const std::string& text, std::string* problem = nullptr)
{
    std::vector<std::string> pages;
    for (size_t start = 0; start < text.size();) {
        const size_t end = std::min(text.find('\n', start), text.size());
        const auto line = Trim(text.substr(start, end - start));
        start = end + 1;
        if (line.empty()) continue;
        const auto address = ResolveAddress(line);
        const auto url = address.search ? std::string() : WebActionURL(address.url);
        if (url.empty()) {
            if (problem && problem->empty()) *problem = "“" + line + "” is not an address. Write it as in example.com.";
        } else if (std::find(pages.begin(), pages.end(), url) != pages.end()) continue;
        else if (pages.size() < Profile::kMaxStartPages) pages.push_back(url);
        else if (problem && problem->empty()) *problem = "Summit opens " + std::to_string(Profile::kMaxStartPages) + " pages at most.";
    }
    return pages;
}

std::string Lines(const std::vector<std::string>& pages)
{
    std::string text;
    for (const auto& page : pages) text += (text.empty() ? "" : "\n") + page;
    return text;
}

BPath LoginLink()
{
    BPath path;
    if (find_directory(B_USER_SETTINGS_DIRECTORY, &path) != B_OK || path.Append("boot/launch/Summit") != B_OK) path.Unset();
    return path;
}
}

StartupPreferences::StartupPreferences(std::shared_ptr<SharedProfile> profile)
    : BGroupView("startup", B_VERTICAL, 6)
    , fProfile(std::move(profile))
{
    auto hint = [](const char* name, const char* text) {
        auto* view = new BStringView(name, text);
        view->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
        return view;
    };
    auto* menu = new BPopUpMenu("start-menu");
    for (const auto& [label, restore, unloaded] : std::initializer_list<std::tuple<const char*, bool, bool>> {
            {"Keep windows and tabs", true, false}, {"Keep tabs but load none", true, true}, {"Start fresh", false, false}}) {
        auto* message = new BMessage(kStartChosen);
        message->AddBool("restore", restore);
        message->AddBool("unloaded", unloaded);
        menu->AddItem(new BMenuItem(label, message));
    }
    fStart = new BMenuField("restore-session", "When Summit starts:", menu);
    auto* pages = new PagesView();
    fPages = pages;
    auto* scroll = new BScrollView("start-pages-scroll", fPages, 0, false, true);
    // Three lines or so; long lists scroll.
    font_height height;
    fPages->GetFontHeight(&height);
    const float line = height.ascent + height.descent + height.leading;
    scroll->SetExplicitMinSize(BSize(420, line * 3 + 10));
    scroll->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, line * 5 + 10));
    fLogin = new BCheckBox("open-at-login", "Open Summit when I log in", new BMessage(kLoginToggled));
    auto ask = [](const char* name, const char* label) { return new BCheckBox(name, label, new BMessage(kAskToggled)); };
    fAskWindow = ask("ask-close-window", "Ask before closing a window with several tabs");
    fAskGroup = ask("ask-close-group", "Ask before closing a tab group");
    fAskDownloads = ask("ask-quit-downloads", "Ask before quitting while files download");
    BLayoutBuilder::Group<>(this)
        .AddGroup(B_HORIZONTAL, 0).Add(fStart).AddGlue().End()
        .Add(hint("restore-hint", "Also after the computer was shut down or restarted, or Summit crashed."))
        .Add(new BStringView("start-pages-label", "Pages to open at every start, one address a line:"))
        .Add(scroll)
        .Add(fPagesProblem = new EntryProblem("start-pages-problem"))
        .AddGroup(B_HORIZONTAL, 0).AddGlue().Add(new BButton("use-open-pages", "Use open pages", new BMessage(kUseOpen))).End()
        .Add(fLogin)
        .AddStrut(2)
        .Add(fAskWindow)
        .Add(fAskGroup)
        .Add(fAskDownloads);
}

StartupPreferences::~StartupPreferences() = default;

void StartupPreferences::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    fStart->Menu()->SetTargetForItems(this);
    for (const char* name : { "use-open-pages", "open-at-login", "ask-close-window", "ask-close-group", "ask-quit-downloads" })
        if (auto* control = dynamic_cast<BControl*>(FindView(name))) control->SetTarget(this);
    fProfile->AddListener(BMessenger(this));
    Show();
    static_cast<PagesView*>(fPages)->SetOwner(BMessenger(this));
}

void StartupPreferences::DetachedFromWindow()
{
    fProfile->RemoveListener(BMessenger(this));
    // The window closed right after typing.
    if (fSavePages) SavePages();
    BGroupView::DetachedFromWindow();
}

void StartupPreferences::Show()
{
    const auto state = fProfile->Read([](const Profile& profile) {
        return std::tuple { profile.restoreSession, profile.startUnloaded, profile.startPages, profile.closeWarnings };
    });
    const auto& [restore, unloaded, pages, warnings] = state;
    fStart->Menu()->ItemAt(!restore ? 2 : unloaded ? 1 : 0)->SetMarked(true);
    // Never over what is being typed.
    if (!fPages->IsFocus() && !fSavePages && fPagesProblem->IsHidden(fPagesProblem) && PagesIn(fPages->Text()) != pages) {
        fShowing = true;
        fPages->SetText(Lines(pages).c_str());
        fShowing = false;
    }
    const auto link = LoginLink();
    fLogin->SetValue(link.InitCheck() == B_OK && BEntry(link.Path()).Exists() ? B_CONTROL_ON : B_CONTROL_OFF);
    fAskWindow->SetValue(warnings.window ? B_CONTROL_ON : B_CONTROL_OFF);
    fAskGroup->SetValue(warnings.group ? B_CONTROL_ON : B_CONTROL_OFF);
    fAskDownloads->SetValue(warnings.downloads ? B_CONTROL_ON : B_CONTROL_OFF);
}

void StartupPreferences::SavePages()
{
    fSavePages.reset();
    const auto pages = PagesIn(fPages->Text());
    fProfile->Change([&](Profile& profile) -> uint32 {
        if (profile.startPages == pages) return 0;
        profile.startPages = pages;
        return SharedProfile::kSettingsChanged;
    }, BMessenger(this));
}

void StartupPreferences::UseOpenPages()
{
    std::vector<std::string> pages;
    for (const auto& window : fProfile->OpenWindows())
        for (const auto& tab : window.tabs)
            if (const auto url = WebActionURL(tab.url); !url.empty() && pages.size() < Profile::kMaxStartPages
                && std::find(pages.begin(), pages.end(), url) == pages.end()) pages.push_back(url);
    fPages->SetText(Lines(pages).c_str());
    SavePages();
}

void StartupPreferences::SetOpenAtLogin(bool open)
{
    const auto link = LoginLink();
    status_t status = link.InitCheck();
    if (status == B_OK && !open) {
        BEntry entry(link.Path());
        status = entry.Exists() ? entry.Remove() : B_OK;
    } else if (status == B_OK) {
        BPath folder;
        app_info info;
        link.GetParent(&folder);
        if ((status = create_directory(folder.Path(), 0755)) == B_OK && (status = be_app->GetAppInfo(&info)) == B_OK) {
            BDirectory directory(folder.Path());
            BSymLink made;
            const BPath target(&info.ref);
            BEntry(link.Path()).Remove();
            status = directory.CreateSymLink("Summit", target.Path(), &made);
        }
    }
    if (status != B_OK) {
        const std::string text = std::string(open ? "Summit could not be set to open when you log in: "
            : "Summit could not be kept from opening when you log in: ") + std::strerror(status) + ".";
        auto* alert = new BAlert("Open at login", text.c_str(), "OK", nullptr, nullptr, B_WIDTH_AS_USUAL, B_WARNING_ALERT);
        alert->Go(nullptr);
    }
    Show();
}

void StartupPreferences::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kProfileChanged:
        if (message->GetUInt32("changes", ~0u) & SharedProfile::kSettingsChanged) Show();
        break;
    case kStartChosen:
        fProfile->Change([&](Profile& profile) -> uint32 {
            profile.restoreSession = message->GetBool("restore", true);
            profile.startUnloaded = message->GetBool("unloaded", false);
            return SharedProfile::kSettingsChanged;
        });
        break;
    case kPagesEdited:
        if (!fShowing) {
            fPagesProblem->Clear(nullptr);
            BMessage due(kPagesDue);
            fSavePages = std::make_unique<BMessageRunner>(BMessenger(this), &due, 800000, 1);
        }
        break;
    case kPagesDue:
        if (fSavePages) SavePages();
        break;
    case kPagesLeft: {
        if (fSavePages) SavePages();
        std::string problem;
        PagesIn(fPages->Text(), &problem);
        fPagesProblem->Show(problem);
        break;
    }
    case kUseOpen: UseOpenPages(); break;
    case kLoginToggled: SetOpenAtLogin(fLogin->Value() == B_CONTROL_ON); break;
    case kAskToggled:
        fProfile->Change([&](Profile& profile) -> uint32 {
            profile.closeWarnings = { fAskWindow->Value() == B_CONTROL_ON, fAskGroup->Value() == B_CONTROL_ON,
                fAskDownloads->Value() == B_CONTROL_ON };
            return SharedProfile::kSettingsChanged;
        });
        break;
    default: BGroupView::MessageReceived(message);
    }
}

} // namespace summit
