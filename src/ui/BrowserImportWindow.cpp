// Import from another browser (BrowserImportWindow.h, #726). No password,
// cookie or address is ever logged or written to a file here.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserImportWindow.h"
#include "BookmarkImport.h"
#include "EntryProblem.h"
#include "PasswordStore.h"
#include "SharedProfile.h"
#include "core/Address.h"
#include "core/BrowserImport.h"
#include <Application.h>
#include <Button.h>
#include <CheckBox.h>
#include <LayoutBuilder.h>
#include <ListView.h>
#include <Looper.h>
#include <OS.h>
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
constexpr uint32 kSourceChosen = 'bisc', kKindChanged = 'bikc', kImport = 'biim', kDone = 'bidn', kSecretGiven = 'bisg', kUseEngine = 'bise';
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
        : BWindow(BRect(0, 0, 380, 120), "Primary Password", B_TITLED_WINDOW_LOOK, B_MODAL_APP_WINDOW_FEEL,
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
                .Add(new BButton("import-primary-cancel", "Leave Passwords Out", new BMessage(B_QUIT_REQUESTED)))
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
    if (!ok && !asked) return "The cookies were left out: choose Import from Another Browser in an ordinary window that shows a page.";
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
        : BWindow(BRect(0, 0, 480, 420), "Import from Another Browser", B_TITLED_WINDOW,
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
        auto* scroll = new BScrollView("import-sources-scroll", fList, 0, false, true);
        fList->SetExplicitMinSize(BSize(28 * be_plain_font->Size(), 4 * 1.5f * be_plain_font->Size()));
        auto* kinds = new BGroupView(B_VERTICAL, B_USE_SMALL_SPACING);
        for (size_t i = 0; i < std::size(kKinds); ++i) {
            fKinds[i] = new BCheckBox(("import-kind-" + std::to_string(kKinds[i])).c_str(), importing::KindName(kKinds[i]), new BMessage(kKindChanged));
            kinds->AddChild(fKinds[i]);
        }
        fReplace = new BCheckBox("import-replace", "Replace the passwords of accounts that are saved already", nullptr);
        fResult = new BTextView("import-result");
        fResult->MakeEditable(false);
        fResult->SetViewUIColor(B_DOCUMENT_BACKGROUND_COLOR);
        fResult->SetInsets(5, 5, 5, 5);
        fResultScroll = new BScrollView("import-result-scroll", fResult, 0, false, true);
        fResult->SetExplicitMinSize(BSize(28 * be_plain_font->Size(), 7 * be_plain_font->Size()));
        // The search engine of the browser that was read (#827).
        fEngineText = new BStringView("import-engine-text", "");
        fEngineText->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
        fUseEngine = new BButton("import-engine-use", "Use", new BMessage(kUseEngine));
        fClose = new BButton("import-close", "Close", new BMessage(B_QUIT_REQUESTED));
        fImport = new BButton("import-start", "Import", new BMessage(kImport));
        BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
            .SetInsets(B_USE_WINDOW_SPACING)
            .Add(new BStringView("import-from", fSources.empty() ? "No other browser's profile was found on this computer."
                : "Import from:"))
            .Add(scroll, 1)
            .Add(new BStringView("import-what", "What to bring:"))
            .AddGroup(B_VERTICAL, B_USE_SMALL_SPACING)
                .SetInsets(B_USE_DEFAULT_SPACING, 0, 0, 0)
                .Add(kinds)
                .Add(fReplace)
            .End()
            .Add(fResultScroll, 2)
            .AddGroup(B_HORIZONTAL)
                .Add(fEngineText)
                .Add(fUseEngine)
            .End()
            .AddGroup(B_HORIZONTAL)
                .AddGlue()
                .Add(fClose)
                .Add(fImport)
            .End();
        fEngineText->Hide();
        fUseEngine->Hide();
        fImport->MakeDefault(true);
        if (!fSources.empty()) fList->Select(first);
        fList->MakeFocus();
        ShowKinds(true);
        Say(kIntroduction);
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
        case kSourceChosen:
            // What the last import said is not about this one.
            if (!fBusy) {
                Say(kIntroduction);
                OfferEngine({}, {});
            }
            ShowKinds(true);
            break;
        case kOpenImportedWindow: Activate(); break;
        case kKindChanged: ShowKinds(false); break;
        case kImport: Start(); break;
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
    const importing::Source* Chosen() const
    {
        const int32 index = fList->CurrentSelection();
        return index >= 0 && size_t(index) < fSources.size() ? &fSources[index] : nullptr;
    }
    // reset: a source was chosen, everything it has is ticked but cookies
    // and passwords, which the person asks for.
    void ShowKinds(bool reset)
    {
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
            if (kinds & importing::BookmarksAndHistory) line(ImportBookmarksFrom(*shared, source.bookmarks, true, source.browser).message);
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
    BButton *fClose, *fImport, *fUseEngine;
    BStringView* fEngineText;
    importing::FoundEngine fEngine;
    std::thread fWorker;
    std::shared_ptr<std::atomic<bool>> fCancelled = std::make_shared<std::atomic<bool>>(false);
    bool fBusy = false;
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
