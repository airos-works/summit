// Import from another browser (BrowserImportWindow.h, #726). No password,
// cookie or address is ever logged or written to a file here.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserImportWindow.h"
#include "Containers.h"
#include "Messages.h"
#include "BookmarkImport.h"
#include "EntryProblem.h"
#include "PasswordStore.h"
#include "SharedProfile.h"
#include "core/Address.h"
#include "core/BrowserImport.h"
#include "core/SidebarImport.h"
#include <Application.h>
#include <Button.h>
#include <CardLayout.h>
#include <CheckBox.h>
#include <Entry.h>
#include <FilePanel.h>
#include <LayoutBuilder.h>
#include <ListView.h>
#include <Looper.h>
#include <OS.h>
#include <Path.h>
#include <MessageRunner.h>
#include <Screen.h>
#include <ScrollView.h>
#include <StringItem.h>
#include <StringView.h>
#include <TextControl.h>
#include <TextView.h>
#include <WebKit/WebKitEmbedding.h>
#include <WebKit/WebKitView.h>
#include <Window.h>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <set>
#include <thread>
#include <tuple>

namespace summit {
namespace {
constexpr uint32 kSourceChosen = 'bisc', kKindChanged = 'bikc', kImport = 'biim', kDone = 'bidn', kSecretGiven = 'bisg', kUseEngine = 'bise',
    kChooseFile = 'bicf', kFileChosen = 'bifc', kFileRead = 'bifr', kPartChanged = 'bipc', kStored = 'bist', kUndoImport = 'biun';
constexpr importing::Kind kKinds[] = {importing::Passwords, importing::Cookies, importing::OpenTabs, importing::BookmarksAndHistory};

std::string Counted(size_t count, const char* singular, const char* plural)
{
    return std::to_string(count) + " " + (count == 1 ? singular : plural);
}


// Asks for another browser's primary password; the asking thread waits.
struct Question {
    sem_id answered = create_sem(0, "primary password");
    std::mutex lock;
    std::optional<std::string> answer;
    ~Question() { delete_sem(answered); }
};
class SecretWindow final : public BWindow {
public:
    SecretWindow(const std::string& browser, bool again, std::shared_ptr<Question> question)
        : BWindow(BRect(0, 0, 380, 120), "Primary password", B_TITLED_WINDOW_LOOK, B_MODAL_APP_WINDOW_FEEL,
              B_NOT_ZOOMABLE | B_NOT_RESIZABLE | B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
          fQuestion(std::move(question))
    {
        fText = new BTextControl("import-primary-password", "Password:", "", nullptr);
        fText->TextView()->HideTyping(true);
        fText->TextView()->SetExplicitMinSize(BSize(18 * be_plain_font->Size(), B_SIZE_UNSET));
        auto* give = new BButton("import-primary-ok", "Continue", new BMessage(kSecretGiven));
        BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
            .SetInsets(B_USE_WINDOW_SPACING)
            .Add(new BStringView("import-primary-text", again ? "That is not the primary password. Try again:"
                : (browser + " protects its passwords with a primary password:").c_str()))
            .Add(fText)
            .AddGroup(B_HORIZONTAL)
                .AddGlue()
                .Add(new BButton("import-primary-cancel", "Leave passwords out", new BMessage(B_QUIT_REQUESTED)))
                .Add(give)
            .End();
        give->MakeDefault(true);
        fText->MakeFocus();
        CenterOnScreen();
    }
    ~SecretWindow() override { release_sem(fQuestion->answered); }
    void MessageReceived(BMessage* message) override
    {
        if (message->what != kSecretGiven) {
            BWindow::MessageReceived(message);
            return;
        }
        {
            std::lock_guard lock(fQuestion->lock);
            fQuestion->answer = fText->Text();
        }
        BString blank;
        blank.Append('*', fText->TextView()->TextLength());
        fText->SetText(blank.String());
        fText->SetText("");
        PostMessage(B_QUIT_REQUESTED);
    }

private:
    BTextControl* fText;
    std::shared_ptr<Question> fQuestion;
};

// Puts cookies in the ordinary store: asks what is there, then adds the
// others one by one.
class CookieWriter final : public BLooper {
public:
    CookieWriter() : BLooper("cookie import") {}
    void MessageReceived(BMessage* message) override
    {
        if (message->what == B_WEBKIT_COOKIES) {
            failed = message->HasString("error");
            BMessage cookie;
            for (int32 i = 0; message->FindMessage("cookie", i, &cookie) == B_OK; ++i)
                there.insert(Key(cookie.GetString("name", ""), cookie.GetString("domain", ""), cookie.GetString("path", "/")));
            release_sem(answered);
        } else if (message->what == B_WEBKIT_COOKIES_CHANGED) {
            if (message->HasString("error")) failed = true;
            release_sem(answered);
        } else BLooper::MessageReceived(message);
    }
    static std::string Key(const std::string& name, const std::string& domain, const std::string& path)
    {
        return domain + '\n' + path + '\n' + name;
    }
    bool Wait(int32 count) { return count <= 0 || acquire_sem_etc(answered, count, B_RELATIVE_TIMEOUT, 30000000) == B_OK; }
    const sem_id answered = create_sem(0, "cookies answered");
    std::set<std::string> there;
    std::atomic<bool> failed = false;
};

std::string PutCookies(std::vector<importing::Cookie>& cookies, const WithOrdinaryStore& withStore)
{
    if (cookies.empty()) return {};
    auto* writer = new CookieWriter;
    const BMessenger target(writer);
    writer->Run();
    size_t added = 0, kept = 0;
    int32 asked = 0;
    bool ok = withStore([&](BWebKitView& view) { view.GetCookies("", target, 1); }) && writer->Wait(1) && !writer->failed;
    if (ok) {
        ok = withStore([&](BWebKitView& view) {
            for (const auto& cookie : cookies) {
                if (writer->there.count(CookieWriter::Key(cookie.name, cookie.domain, cookie.path))) {
                    ++kept;
                    continue;
                }
                BMessage fields;
                fields.AddString("name", cookie.name.c_str());
                fields.AddString("value", cookie.value.c_str());
                fields.AddString("domain", cookie.domain.c_str());
                fields.AddString("path", cookie.path.c_str());
                // A site that did not say gets what browsers assume: Lax.
                fields.AddString("sameSite", cookie.sameSite == "None" ? "none" : cookie.sameSite == "Strict" ? "strict" : "lax");
                fields.AddBool("httpOnly", cookie.httpOnly);
                fields.AddBool("secure", cookie.secure);
                if (cookie.expires) fields.AddDouble("expires", double(cookie.expires) * 1000);
                else fields.AddBool("session", true);
                view.SetCookie(fields, target, 2);
                ++added;
                ++asked;
            }
        }) && writer->Wait(asked) && !writer->failed;
    }
    const sem_id answered = writer->answered;
    if (writer->Lock()) writer->Quit();
    delete_sem(answered);
    if (!ok && !asked) return "The cookies were left out: choose Import from another browser in an ordinary window that shows a page.";
    std::string text = "Added " + Counted(added, "cookie", "cookies") + ".";
    if (kept) text += " " + Counted(kept, "was", "were") + " there already and stayed.";
    if (!ok) text += " Some of them were not accepted.";
    return text;
}

std::string PutPasswords(std::vector<sync::Login>& logins, bool replace)
{
    if (logins.empty()) return {};
    bool complete = true;
    std::set<std::pair<std::string, std::string>> there;
    {
        auto accounts = PasswordStore::Accounts({}, &complete);
        for (auto& account : accounts) {
            there.emplace(account.origin, account.username);
            for (auto& c : account.password) const_cast<volatile char&>(c) = 0;
        }
    }
    if (!complete) return "The passwords were left out: Summit's saved passwords could not be read.";
    size_t added = 0, kept = 0, failed = 0;
    std::string problem;
    for (const auto& login : logins) {
        if (!replace && there.count({login.origin, login.user})) {
            ++kept;
            continue;
        }
        const auto error = PasswordStore::Save(login.origin, login.user, login.password);
        if (error.empty()) ++added;
        else {
            ++failed;
            problem = error;
            // The key store said no: it would say so for each of them.
            if (!added && failed == 3) {
                failed = logins.size() - kept;
                break;
            }
        }
    }
    std::string text = "Saved " + Counted(added, "password", "passwords") + ".";
    if (kept) text += " " + Counted(kept, "account was", "accounts were") + " saved already and kept their password.";
    if (failed) text += " " + Counted(failed, "password", "passwords") + " could not be saved: " + problem;
    return text;
}

const char* const kIntroduction = "Nothing is read before you press Import. The other browser is best closed first.";

// report: comes to the front again, over the new windows.
std::string OpenWindows(const std::vector<importing::Window>& windows, const BMessenger& report)
{
    size_t tabs = 0, opened = 0;
    for (const auto& window : windows) {
        if (window.tabs.empty()) continue;
        BMessage open(kOpenImportedWindow);
        for (const auto& tab : window.tabs) {
            open.AddString("url", tab.url.c_str());
            open.AddString("title", tab.title.c_str());
            open.AddBool("pinned", tab.pinned);
        }
        open.AddInt32("selected", int32(std::min(window.selected, window.tabs.size() - 1)));
        open.AddMessenger("report", report);
        if (be_app_messenger.SendMessage(&open) != B_OK) continue;
        tabs += window.tabs.size();
        ++opened;
    }
    if (!opened) return {};
    return "Opened " + Counted(tabs, "tab", "tabs") + " in " + Counted(opened, "window", "windows") + ".";
}

class ImportWindow final : public BWindow {
public:
    ImportWindow(std::shared_ptr<SharedProfile> shared, BRect owner, WithOrdinaryStore withStore)
        : BWindow(BRect(0, 0, 480, 420), "Import from another browser", B_TITLED_WINDOW,
              B_NOT_ZOOMABLE | B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
          fShared(std::move(shared)), fWithStore(std::move(withStore)), fSources(importing::FindSources())
    {
        fList = new BListView("import-sources");
        fList->SetSelectionMessage(new BMessage(kSourceChosen));
        int32 first = 0;
        for (size_t i = 0; i < fSources.size(); ++i) {
            fList->AddItem(new BStringItem(fSources[i].Label().c_str()));
            if (fSources[i].lastUsed && !first) first = int32(i);
        }
        // Arc runs on Macs and on Windows only: its file comes from there.
        if (PinsWanted()) fList->AddItem(new BStringItem("Arc, from a file"));
        auto* scroll = new BScrollView("import-sources-scroll", fList, 0, false, true);
        // What the other controls leave of the screen: the buttons stay on it
        // with large fonts, and else where Arc's file is, or what an import
        // left out, can be read without scrolling.
        const float size = be_plain_font->Size(), room = BScreen(this).Frame().Height() / size - 29;
        const float rows = std::min(std::clamp(room / 3, 2.4f, 6.0f), 1.6f * std::clamp<int32>(fList->CountItems(), 2, 4));
        fList->SetExplicitMinSize(BSize(28 * size, rows * size));
        auto* kinds = new BGroupView(B_VERTICAL, B_USE_SMALL_SPACING);
        for (size_t i = 0; i < std::size(kKinds); ++i) {
            fKinds[i] = new BCheckBox(("import-kind-" + std::to_string(kKinds[i])).c_str(), importing::KindName(kKinds[i]), new BMessage(kKindChanged));
            kinds->AddChild(fKinds[i]);
        }
        fReplace = new BCheckBox("import-replace", "Replace the passwords of accounts that are saved already", nullptr);
        kinds->AddChild(fReplace);
        // Arc's file: its profiles, when there are more, and what to take.
        auto* parts = new BGroupView(B_VERTICAL, B_USE_SMALL_SPACING);
        for (size_t i = 0; i < std::size(fProfiles); ++i) {
            fProfiles[i] = new BCheckBox(("import-profile-" + std::to_string(i + 1)).c_str(), "", new BMessage(kPartChanged));
            parts->AddChild(fProfiles[i]);
            fProfiles[i]->Hide();
        }
        for (size_t i = 0; i < std::size(fParts); ++i) {
            fParts[i] = new BCheckBox(kParts[i][0], kParts[i][1], new BMessage(kPartChanged));
            parts->AddChild(fParts[i]);
        }
        fAsOpen = new BCheckBox("import-as-open", "As open tabs, not pinned", new BMessage(kPartChanged));
        parts->AddChild(fAsOpen);
        fContainers = new BCheckBox("import-containers", "", new BMessage(kPartChanged));
        fContainers->SetToolTip("The new spaces of those profiles get cookies and sign-ins of their own");
        parts->AddChild(fContainers);
        for (auto* box : { fAsOpen, fContainers }) box->Hide();
        fChoose = new BButton("import-choose", "Choose file…", new BMessage(kChooseFile));
        BLayoutBuilder::Group<>(parts->GroupLayout()).AddGroup(B_HORIZONTAL).Add(fChoose).AddGlue().End();
        auto* what = new BView("import-parts", 0);
        fWhat = new BCardLayout;
        what->SetLayout(fWhat);
        fWhat->AddView(kinds);
        fWhat->AddView(parts);
        fResult = new BTextView("import-result");
        fResult->MakeEditable(false);
        fResult->SetViewUIColor(B_DOCUMENT_BACKGROUND_COLOR);
        fResult->SetInsets(5, 5, 5, 5);
        fResultScroll = new BScrollView("import-result-scroll", fResult, 0, false, true);
        fResult->SetExplicitMinSize(BSize(28 * size, std::clamp(room - rows - 8, 4.0f, 20.0f) * size));
        // The search engine of the browser that was read (#827).
        fEngineText = new BStringView("import-engine-text", "");
        fEngineText->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
        fUseEngine = new BButton("import-engine-use", "Use", new BMessage(kUseEngine));
        fUndo = new BButton("import-undo", "Undo import", new BMessage(kUndoImport));
        fClose = new BButton("import-close", "Close", new BMessage(B_QUIT_REQUESTED));
        fImport = new BButton("import-start", "Import", new BMessage(kImport));
        BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
            .SetInsets(B_USE_WINDOW_SPACING)
            .Add(new BStringView("import-from", !fList->CountItems() ? "No other browser's profile was found on this computer."
                : "Import from:"))
            .Add(scroll, 0)
            .Add(new BStringView("import-what", "What to bring:"))
            .AddGroup(B_VERTICAL, B_USE_SMALL_SPACING)
                .SetInsets(B_USE_DEFAULT_SPACING, 0, 0, 0)
                .Add(what)
            .End()
            .Add(fResultScroll, 1)
            .AddGroup(B_HORIZONTAL)
                .Add(fEngineText)
                .Add(fUseEngine)
            .End()
            .AddGroup(B_HORIZONTAL)
                .Add(fUndo)
                .AddGlue()
                .Add(fClose)
                .Add(fImport)
            .End();
        fEngineText->Hide();
        fUseEngine->Hide();
        fUndo->Hide();
        fImport->MakeDefault(true);
        if (fList->CountItems()) fList->Select(first);
        fList->MakeFocus();
        SourceChosen();
        CenterIn(owner);
    }
    ~ImportWindow() override
    {
        *fCancelled = true;
        if (fWorker.joinable()) fWorker.detach();
    }

    void MessageReceived(BMessage* message) override
    {
        switch (message->what) {
        case kSourceChosen: SourceChosen(); break;
        case kChooseFile: ChooseFile(); break;
        case kFileChosen:
        case B_SIMPLE_DATA: {
            entry_ref ref;
            if (!PinsWanted() || fBusy || message->FindRef("refs", &ref) != B_OK) break;
            fList->Select(fList->CountItems() - 1);
            ReadFile(ref);
            break;
        }
        case kFileRead:
            if (fWorker.joinable()) fWorker.join();
            fBusy = false;
            FileRead();
            break;
        case kPartChanged: ShowParts(); break;
        case kStored:
            if (fWorker.joinable()) fWorker.join();
            if (fFile->stored.tabs.empty()) fWindowsLeft = 0;
            fAsked = true;
            WindowsDone();
            break;
        case kImportedTabsDone:
            if (!fBusy || !fFile || message->GetInt64("import", 0) != fFile->import) break;
            if (message->GetBool("late", false)) fWindowsLeft = 0;
            else fWindowsLeft += message->GetInt32("windows", -1);
            fAsked = fAsked || message->HasInt32("windows");
            WindowsDone();
            break;
        case kUndoImport: UndoImport(); break;
        case kOpenImportedWindow: Activate(); break;
        case kKindChanged: ShowKinds(false); break;
        case kImport: FromFile() ? Store() : Start(); break;
        case kDone:
            if (fWorker.joinable()) fWorker.join();
            fBusy = false;
            Say(message->GetString("text", ""));
            if (const char* name = nullptr; message->FindString("engine", &name) == B_OK)
                OfferEngine({ message->GetString("engine_id", ""), name, message->GetString("engine_address", "") }, message->GetString("engine_text", ""));
            ShowKinds(false);
            break;
        case kUseEngine: UseEngine(); break;
        default: BWindow::MessageReceived(message);
        }
    }

private:
    // What Arc's file has, by the check boxes' order in fParts.
    static constexpr const char* kParts[][2] = { { "import-favorites", "Favorites" },
        { "import-spaces", "Spaces with their pinned tabs and folders" }, { "import-open", "Open tabs, loaded when you select them" } };
    struct File {
        std::optional<importing::Sidebar> sidebar;
        std::vector<std::string> profiles; // for each box; what is left of a long list is in the last one
        importing::StoredSidebar stored;
        int64 import = 0; // its tabs' mark, when it is done
        std::string said, error;
        importing::ProfileContainers made; // for the profiles after the first
        bool failed = false, opened = false; // opened: a browser window for its tabs
    };
    bool FromFile() const { return PinsWanted() && fList->CurrentSelection() == int32(fSources.size()); }
    void SourceChosen()
    {
        fWhat->SetVisibleItem(int32(FromFile() ? 1 : 0));
        // What the last import said is not about this one.
        if (!fBusy) {
            OfferEngine({}, {});
            if (FromFile()) ShowFile();
            else Say(kIntroduction);
        }
        ShowKinds(true);
    }
    static std::string FilePlaces()
    {
        return std::string("Choose Arc’s file ") + importing::kSidebarFile + " or " + importing::kSidebarList + ", or drop it on this window. Nothing changes before you press Import.\n\n"
            + importing::kSidebarPlaceOnMac + ".\n" + importing::kSidebarPlaceOnWindows + ".";
    }
    // The file that was read, or where one is.
    void ShowFile()
    {
        const bool read = fFile && fFile->sidebar;
        for (size_t i = 0; i < std::size(fProfiles); ++i) ShowView(fProfiles[i], read && fFile->profiles.size() > 1 && i < fFile->profiles.size());
        fChoose->SetLabel(read ? "Choose another file…" : "Choose file…");
        ShowView(fUndo, fFile && fFile->import && !fFile->stored.Summary().empty());
        if (!read) Say(FilePlaces());
        else if (fFile->import) Say(fFile->said);
        ShowParts();
        // More boxes make the window taller.
        Layout(false);
        MoveOnScreen(B_DO_NOT_RESIZE_TO_FIT | B_MOVE_IF_PARTIALLY_OFFSCREEN);
    }
    importing::SidebarChoice Choice() const
    {
        importing::SidebarChoice choice;
        const auto parts = importing::ListSidebar(*fFile->sidebar, {}).parts;
        for (size_t i = 0; i < parts.size(); ++i)
            if (fFile->profiles.size() < 2 || fProfiles[std::min(i, std::size(fProfiles) - 1)]->Value() == B_CONTROL_ON) choice.profiles.insert(parts[i].profile);
        // Also one that is off because it has nothing: what is left out of it
        // is counted.
        const auto on = [&](size_t part) { return fParts[part]->Value() == B_CONTROL_ON; };
        choice.favorites = on(0);
        choice.spaces = on(1);
        choice.open = on(2);
        choice.asOpen = fFile->sidebar->list && fAsOpen->Value() == B_CONTROL_ON;
        return choice;
    }
    // Arc's profiles that new spaces would come from, except the first.
    std::vector<std::string> OtherProfiles() const
    {
        if (!fFile || !fFile->sidebar || (fFile->import && fFile->made.empty())) return {};
        if (fFile->import) return std::vector<std::string>(fFile->made.size());
        return importing::ProfilesForContainers(importing::ChooseSidebar(*fFile->sidebar, Choice()), fShared->Read([](const Profile& profile) { return profile.spaces; }));
    }
    bool Ticked(size_t part) const { return fParts[part]->IsEnabled() && fParts[part]->Value() == B_CONTROL_ON; }
    void ShowParts()
    {
        if (!FromFile()) return;
        const bool read = fFile && fFile->sidebar;
        size_t count[] = { 0, 0, 0 };
        if (read) {
            auto choice = Choice();
            choice.favorites = choice.spaces = choice.open = true;
            const auto all = importing::ListSidebar(importing::ChooseSidebar(*fFile->sidebar, choice), {});
            count[0] = all.Favorites();
            count[1] = all.Spaces();
            count[2] = all.Open();
        }
        for (size_t i = 0; i < std::size(fParts); ++i) {
            fParts[i]->SetLabel((kParts[i][1] + (read ? " (" + std::to_string(count[i]) + ")" : std::string())).c_str());
            fParts[i]->SetEnabled(count[i] && !fBusy && !fFile->import);
        }
        for (auto* box : fProfiles) box->SetEnabled(!fBusy && !(fFile && fFile->import));
        // The list of links has no favorites and open tabs of its own (#1364).
        const bool list = read && fFile->sidebar->list;
        ShowView(fParts[0], !list);
        ShowView(fParts[2], !list);
        ShowView(fAsOpen, list);
        fAsOpen->SetEnabled(!fBusy && !(fFile && fFile->import));
        const auto others = OtherProfiles();
        ShowView(fContainers, !others.empty());
        fContainers->SetLabel(("A container for each profile after the first (" + std::to_string(others.size()) + ")").c_str());
        fContainers->SetEnabled(!fBusy && !(fFile && fFile->import));
        fChoose->SetEnabled(!fBusy);
        fUndo->SetEnabled(!fBusy);
        const bool any = Ticked(0) || Ticked(1) || Ticked(2);
        // What was imported is there: Import again has something else to bring.
        if (read && !fFile->import && !fBusy) {
            const auto mine = fShared->Read([](const Profile& profile) { return profile.spaces; });
            const auto text = importing::ListSidebar(importing::ChooseSidebar(*fFile->sidebar, Choice()), mine).Text();
            Say((text.empty() ? "Nothing is chosen." : text) + (list ? std::string("\n") + importing::kListNote : std::string()));
        }
        fImport->SetEnabled(any && !fBusy && !fFile->import);
        fImport->SetLabel(fBusy && read && !fUndoing ? "Importing…" : "Import");
        // Return does what comes next.
        auto* next = !read ? fChoose : fFile->import ? fClose : fImport;
        if (DefaultButton() != next) next->MakeDefault(true);
    }
    void ChooseFile()
    {
        if (fBusy) return;
        if (!fPanel) {
            BMessenger target(this);
            BMessage chosen(kFileChosen);
            fPanel = std::make_unique<BFilePanel>(B_OPEN_PANEL, &target, nullptr, B_FILE_NODE, false, &chosen);
            fPanel->Window()->SetTitle("Choose Arc’s StorableSidebar.json or Arc Data Export.md");
        }
        fPanel->Show();
    }
    // Once, to read; neither its name nor what is in it is logged.
    void ReadFile(const entry_ref& ref)
    {
        BPath path;
        if (BEntry entry(&ref, true); entry.InitCheck() != B_OK || entry.GetPath(&path) != B_OK) return;
        fFile = std::make_shared<File>();
        ShowFile();
        fBusy = true;
        ShowParts();
        Say("Reading the file…");
        fWorker = std::thread([file = fFile, path = std::string(path.Path()), target = BMessenger(this)] {
            file->sidebar = importing::ReadSidebarFile(path, &file->error);
            target.SendMessage(kFileRead);
        });
    }
    void FileRead()
    {
        const auto contents = fFile->sidebar ? importing::ListSidebar(*fFile->sidebar, {}) : importing::SidebarContents();
        if (contents.parts.empty()) {
            fFile->sidebar.reset();
            ShowFile();
            const std::string said = (fFile->error.empty() ? "There is nothing in this file." : fFile->error) + " Nothing was changed.";
            Say(said + "\n\n" + importing::kSidebarPlaceOnMac + ".\n" + importing::kSidebarPlaceOnWindows + ".");
            AnnounceText(said);
            return;
        }
        const size_t most = std::size(fProfiles);
        for (size_t i = 0; i < contents.parts.size() && i < most; ++i) {
            const bool rest = i + 1 == most && contents.parts.size() > most;
            fFile->profiles.push_back(rest ? "The other " + std::to_string(contents.parts.size() - i) + " profiles" : "Profile “" + contents.parts[i].profile + "”");
            fProfiles[i]->SetLabel(fFile->profiles.back().c_str());
            fProfiles[i]->SetValue(B_CONTROL_ON);
        }
        for (auto* box : fParts) {
            box->SetEnabled(true);
            box->SetValue(B_CONTROL_ON);
        }
        ShowFile();
        AnnounceText("The file was read. " + contents.SpacesText() + ".");
        fImport->MakeFocus();
    }
    void Store()
    {
        if (fBusy || !fFile || !fFile->sidebar || fFile->import) return;
        const auto chosen = importing::ChooseSidebar(*fFile->sidebar, Choice());
        fBusy = true;
        // The browser window that gets the tabs; the worker is not through yet.
        fWindowsLeft = 1;
        fAsked = false;
        ShowParts();
        Say("Importing…");
        const auto others = fContainers->Value() == B_CONTROL_ON ? OtherProfiles() : std::vector<std::string>();
        fWorker = std::thread([file = fFile, chosen, others, shared = fShared, target = BMessenger(this)] {
            // The application makes them, and their contexts before it answers.
            for (const auto& profile : others) {
                BMessage make(kManageContainers), made;
                make.AddString("action", "create");
                make.AddString("name", ("Arc: " + profile).c_str());
                if (be_app_messenger.SendMessage(&make, &made, 2000000, 20000000) == B_OK && made.GetUInt32("container", 0))
                    file->made[profile] = made.GetUInt32("container", 0);
            }
            // The space on show, for open tabs without theirs, and how many
            // tabs the window still takes.
            std::string shown;
            size_t room = importing::kMaxSidebarTabs;
            BMessage ask(kImportPlace), reply, place;
            BMessenger window;
            ask.AddBool("open", importing::ListSidebar(chosen, {}).Open() > 0);
            if (be_app_messenger.SendMessage(&ask, &reply, 2000000, 10000000) == B_OK && reply.FindMessenger("window", &window) == B_OK
                && window.IsValid() && window.SendMessage(&ask, &place, 2000000, 10000000) == B_OK) {
                file->opened = reply.GetBool("opened", false);
                shown = place.GetString("space", "");
                room = size_t(std::max<int32>(0, place.GetInt32("room", int32(room))));
            }
            shared->Change([&](Profile& profile) -> uint32 {
                file->failed = !profile.pinsKept;
                file->stored = importing::StoreSidebar(profile, chosen, importing::TabsOpenIn(profile), shown, room, file->made);
                return file->stored.spaces.empty() && file->stored.pins.empty() ? 0 : uint32(SharedProfile::kSettingsChanged);
            });
            file->import = system_time();
            if (!file->stored.tabs.empty()) {
                BMessage open(kImportedTabs);
                open.AddInt64("import", file->import);
                open.AddMessenger("done", target);
                for (const auto& tab : file->stored.tabs) {
                    open.AddString("url", tab.url.c_str());
                    open.AddString("title", tab.title.c_str());
                    open.AddString("space", tab.space.c_str());
                }
                be_app_messenger.SendMessage(&open);
            }
            target.SendMessage(kStored);
        });
    }
    // Busy until the browser's windows have the tabs, or have closed them.
    void WindowsDone()
    {
        if (!fAsked || fWindowsLeft > 0) {
            // One that closes meanwhile does not answer.
            BMessage late(kImportedTabsDone);
            late.AddInt64("import", fFile->import);
            late.AddBool("late", true);
            if (!fLate) fLate = std::make_unique<BMessageRunner>(BMessenger(this), &late, 60000000, 1);
            return;
        }
        fLate.reset();
        fBusy = false;
        if (std::exchange(fUndoing, false)) {
            Undone();
            return;
        }
        Stored();
        // The new window came to the front.
        if (fFile->opened) Activate();
    }
    void Stored()
    {
        const auto summary = fFile->stored.Summary();
        std::string text = fFile->failed ? "Summit could not keep pinned tabs. Nothing was changed."
            : summary.empty() ? "There was nothing new to bring over." : "Brought over " + summary + ".";
        AnnounceText(text);
        for (const auto& note : fFile->stored.notes) text += "\n" + note;
        fFile->said = text;
        ShowFile();
        fClose->MakeFocus();
    }
    void UndoImport()
    {
        if (fBusy || !fFile || !fFile->import) return;
        fBusy = fUndoing = true;
        fWindowsLeft = 0;
        fAsked = fFile->stored.tabs.empty();
        ShowParts();
        Say("Undoing…");
        AnnounceText("Undoing…");
        UpdateIfNeeded();
        if (!fAsked) {
            BMessage close(kImportedTabs);
            close.AddInt64("import", fFile->import);
            close.AddMessenger("done", BMessenger(this));
            be_app_messenger.SendMessage(&close);
        }
        bool kept = false;
        fShared->Change([&](Profile& profile) -> uint32 {
            const bool changed = importing::UndoSidebar(profile, fFile->stored);
            for (const auto& [id, pin] : fFile->stored.pins) kept = kept || profile.pins.contains(id);
            return changed ? uint32(SharedProfile::kSettingsChanged) : 0;
        });
        fKept = kept;
        WindowsDone();
    }
    void Undone()
    {
        const std::string said = fKept ? "The import was undone, except for what you changed or used since."
            : fFile->stored.tabs.empty() ? "The import was undone." : "The import was undone. Its open tabs were closed, except any that you selected since.";
        // The containers it made, unless a space or a tab has one still.
        const auto held = Containers::Shared().Held();
        for (const auto& [profile, container] : fFile->made) {
            const bool used = fShared->Read([&](const Profile& now) {
                return std::any_of(now.spaceContainers.begin(), now.spaceContainers.end(), [&](const auto& space) { return space.second == container; });
            }) || std::any_of(held.begin(), held.end(), [&](const auto& one) { return one.contains(container); });
            if (used) continue;
            BMessage remove(kManageContainers);
            remove.AddString("action", "remove");
            remove.AddUInt32("container", container);
            be_app_messenger.SendMessage(&remove);
        }
        fFile->made.clear();
        // The file can be imported again.
        fFile->import = 0;
        fFile->stored = {};
        ShowFile();
        Say(said);
        AnnounceText(said);
        fClose->MakeFocus();
    }
    const importing::Source* Chosen() const
    {
        const int32 index = fList->CurrentSelection();
        return index >= 0 && size_t(index) < fSources.size() ? &fSources[index] : nullptr;
    }
    // reset: a source was chosen, everything it has is ticked but cookies
    // and passwords, which the person asks for.
    void ShowKinds(bool reset)
    {
        if (FromFile()) return;
        ShowView(fUndo, false);
        if (DefaultButton() != fImport) fImport->MakeDefault(true);
        const auto* source = Chosen();
        bool any = false;
        for (size_t i = 0; i < std::size(kKinds); ++i) {
            const bool has = source && (source->kinds & kKinds[i]);
            if (reset) fKinds[i]->SetValue(has && kKinds[i] != importing::Passwords && kKinds[i] != importing::Cookies ? B_CONTROL_ON : B_CONTROL_OFF);
            fKinds[i]->SetEnabled(has && !fBusy);
            any = any || (has && fKinds[i]->Value() == B_CONTROL_ON);
        }
        fReplace->SetEnabled(!fBusy && fKinds[0]->IsEnabled() && fKinds[0]->Value() == B_CONTROL_ON);
        fImport->SetEnabled(any && !fBusy);
        fImport->SetLabel(fBusy ? "Importing…" : "Import");
    }
    static void ShowView(BView* view, bool show)
    {
        if (show != view->IsHidden(view)) return;
        if (show) view->Show();
        else view->Hide();
    }
    // By name, and nothing changes without the button.
    void OfferEngine(importing::FoundEngine engine, const std::string& text)
    {
        fEngine = std::move(engine);
        fEngineText->SetText(text.c_str());
        // A name of any length: the window stays as wide as it is.
        BString label(("Use " + fEngine.name).c_str());
        be_plain_font->TruncateString(&label, B_TRUNCATE_END, 14 * be_plain_font->Size());
        fUseEngine->SetLabel(label.String());
        ShowView(fEngineText, !text.empty());
        ShowView(fUseEngine, !fEngine.name.empty());
    }
    void UseEngine()
    {
        std::string wrong;
        fShared->Change([&](Profile& profile) -> uint32 {
            wrong = importing::UseSearchEngine(profile, fEngine);
            return wrong.empty() ? SharedProfile::kSettingsChanged : 0;
        });
        const auto said = !wrong.empty() ? wrong : "Summit searches with " + fEngine.name + " now. Private windows keep their search engine.";
        AnnounceText(said);
        OfferEngine({}, said);
        fClose->MakeFocus();
    }
    void Say(const std::string& text) { fResult->SetText(text.c_str()); }
    void Start()
    {
        const auto* source = Chosen();
        if (!source || fBusy) return;
        uint32 kinds = 0;
        for (size_t i = 0; i < std::size(kKinds); ++i)
            if (fKinds[i]->IsEnabled() && fKinds[i]->Value() == B_CONTROL_ON) kinds |= kKinds[i];
        if (!kinds) return;
        fBusy = true;
        ShowKinds(false);
        Say("Reading " + source->Label() + "…");
        OfferEngine({}, {});
        const bool replace = fReplace->Value() == B_CONTROL_ON;
        fWorker = std::thread([source = *source, kinds, replace, shared = fShared, withStore = fWithStore, cancelled = fCancelled,
                                  target = BMessenger(this)] {
            std::string text;
            auto line = [&](const std::string& what) { if (!what.empty()) text += what + "\n"; };
            if (kinds & importing::BookmarksAndHistory) line(ImportBookmarksFrom(*shared, source).message);
            if (kinds & ~uint32(importing::BookmarksAndHistory)) {
                importing::Helpers helpers;
                helpers.cancelled = [cancelled] { return cancelled->load(); };
                helpers.primaryPassword = [cancelled, browser = source.browser](bool again) -> std::optional<std::string> {
                    auto question = std::make_shared<Question>();
                    (new SecretWindow(browser, again, question))->Show();
                    while (acquire_sem_etc(question->answered, 1, B_RELATIVE_TIMEOUT, 500000) == B_TIMED_OUT)
                        if (*cancelled) return std::nullopt;
                    std::lock_guard lock(question->lock);
                    return std::exchange(question->answer, std::nullopt);
                };
                auto imported = importing::Read(source, kinds & ~uint32(importing::BookmarksAndHistory), helpers);
                if (!*cancelled) {
                    if (kinds & importing::Passwords) line(PutPasswords(imported.logins, replace));
                    if (kinds & importing::Cookies) line(PutCookies(imported.cookies, withStore));
                    if (kinds & importing::OpenTabs) line(OpenWindows(imported.windows, target));
                    for (const auto& note : imported.notes) line(note);
                    // Nothing asked for goes without a word: a kind that
                    // brought nothing and that no note speaks of.
                    for (const auto& [kind, none, name] : {std::tuple{importing::Passwords, imported.logins.empty(), std::string("password")},
                             {importing::Cookies, imported.cookies.empty(), std::string("cookie")},
                             {importing::OpenTabs, imported.windows.empty(), std::string("tab")}}) {
                        const bool said = std::any_of(imported.notes.begin(), imported.notes.end(),
                            [&name](const std::string& note) { return note.find(name) != std::string::npos; });
                        if ((kinds & kind) && none && !said) line("No " + std::string(kind == importing::OpenTabs ? "open " : "") + name + "s were found.");
                    }
                }
            }
            BMessage done(kDone);
            if (!*cancelled) {
                const auto answer = importing::ReadSearchEngine(source);
                line(answer.note);
                if (answer.engine && !shared->Read([&](const Profile& profile) { return importing::UsesSearchEngine(profile, *answer.engine); })) {
                    done.AddString("engine", answer.engine->name.c_str());
                    done.AddString("engine_id", answer.engine->id.c_str());
                    done.AddString("engine_address", answer.engine->address.c_str());
                    done.AddString("engine_text", (source.browser + " searches with " + answer.engine->name + ", Summit with "
                        + CurrentSearchEngine().name + ".").c_str());
                }
            }
            if (text.empty()) text = "There was nothing new to bring over.";
            done.AddString("text", text.c_str());
            target.SendMessage(&done);
        });
    }

    std::shared_ptr<SharedProfile> fShared;
    WithOrdinaryStore fWithStore;
    std::vector<importing::Source> fSources;
    BListView* fList;
    BCheckBox* fKinds[std::size(kKinds)];
    BCheckBox* fReplace;
    BTextView* fResult;
    BScrollView* fResultScroll;
    BButton *fClose, *fImport, *fUseEngine, *fChoose, *fUndo;
    BCardLayout* fWhat;
    BCheckBox* fProfiles[5];
    BCheckBox* fParts[3];
    BCheckBox *fAsOpen, *fContainers;
    std::shared_ptr<File> fFile;
    std::unique_ptr<BFilePanel> fPanel;
    BStringView* fEngineText;
    importing::FoundEngine fEngine;
    std::thread fWorker;
    std::shared_ptr<std::atomic<bool>> fCancelled = std::make_shared<std::atomic<bool>>(false);
    bool fBusy = false;
    // Browser windows that are still at the tabs; whether their number is known.
    int32 fWindowsLeft = 0;
    bool fAsked = false, fUndoing = false, fKept = false;
    std::unique_ptr<BMessageRunner> fLate;
};

std::mutex sWindowLock;
BMessenger sWindow;
}

void ShowBrowserImportWindow(std::shared_ptr<SharedProfile> shared, BRect owner, WithOrdinaryStore withStore)
{
    std::lock_guard lock(sWindowLock);
    if (sWindow.IsValid()) {
        BMessage activate(B_SET_PROPERTY);
        activate.AddBool("data", true);
        activate.AddSpecifier("Active");
        if (sWindow.SendMessage(&activate) == B_OK) return;
    }
    auto* window = new ImportWindow(std::move(shared), owner, std::move(withStore));
    sWindow = BMessenger(window);
    window->Show();
}
}
#endif
