// "Notify me when this page changes…" (#1376): the question in the page's
// window. PageWatcher looks at the pages, core/PageWatch has the rules.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "FeatureMessages.h"
#include "Messages.h"
#include "SharedProfile.h"
#include "core/OwnConnections.h"
#include "core/PageWatch.h"
#include "core/Profile.h"
#include <Application.h>
#include <Button.h>
#include <LayoutBuilder.h>
#include <LayoutItem.h>
#include <MenuBar.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <StringView.h>
#include <TextControl.h>
#include <ctime>
#include <thread>

namespace summit {
namespace {
constexpr uint64 kWatchQuery = 0x70777171'00000001ULL;
// The default space is saved as "home" once it is changed.
std::string SavedSpace(const std::string& id) { return id.empty() ? kDefaultSpaceID : id; }

constexpr uint32 kKindChosen = 'pwkd', kStart = 'pwok', kStop = 'pwno';

class PageWatchWindow final : public BWindow {
public:
    PageWatchWindow(BWindow* owner, int64 tab, uint64 generation, const std::optional<pagewatch::Watch>& watch)
        : BWindow(BRect(0, 0, 420, 100), "Notify me when this page changes", B_MODAL_WINDOW_LOOK, B_MODAL_SUBSET_WINDOW_FEEL,
            B_NOT_RESIZABLE | B_NOT_ZOOMABLE | B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
          fOwner(owner), fTab(tab), fGeneration(generation)
    {
        AddToSubset(owner);
        const auto wanted = watch ? watch->condition : pagewatch::Condition {};
        const int hours = watch ? watch->hours : 24;
        auto* kinds = new BPopUpMenu("kinds");
        for (const char* label : { "Anything changes", "A text appears", "A text disappears", "The price is below" })
            kinds->AddItem(new BMenuItem(label, new BMessage(kKindChosen)));
        kinds->ItemAt(int32(wanted.kind))->SetMarked(true);
        fKind = new BMenuField("kind", "Notify me when:", kinds);
        auto* often = new BPopUpMenu("hours");
        for (const int choice : pagewatch::kHours) {
            auto* item = new BMenuItem(pagewatch::HoursLabel(choice).c_str(), nullptr);
            item->SetMarked(choice == hours);
            often->AddItem(item);
        }
        fHours = new BMenuField("hours", "Check:", often);
        char amount[40] = "";
        if (wanted.kind == pagewatch::Kind::Below) std::snprintf(amount, sizeof amount, "%.2f", wanted.amount);
        fText = new BTextControl("text", "Text:", *amount ? amount : wanted.words.c_str(), nullptr);
        fProblem = new BStringView("problem", "");
        fProblem->SetHighUIColor(B_FAILURE_COLOR);
        auto hint = [](const char* name, const char* text) {
            auto* view = new BStringView(name, text);
            view->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
            return view;
        };
        auto* done = new BButton("done", watch ? "Save" : "Notify me", new BMessage(kStart));
        auto* stop = new BButton("stop", "Stop watching", new BMessage(kStop));
        BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
            .SetInsets(B_USE_WINDOW_SPACING)
            .AddGrid(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING)
                .AddMenuField(fKind, 0, 0)
                .AddTextControl(fText, 0, 1)
                .AddMenuField(fHours, 0, 2)
            .End()
            .Add(fProblem)
            .AddGroup(B_VERTICAL, 0)
                .Add(hint("hint", "While it runs, Summit loads the page out of sight, signed in as you are now."))
                .Add(hint("hint2", "The website sees a visit. Settings › General lists the pages."))
            .End()
            .AddGroup(B_HORIZONTAL)
                .Add(stop)
                .AddGlue()
                .Add(new BButton("cancel", "Cancel", new BMessage(B_QUIT_REQUESTED)))
                .Add(done)
            .End();
        if (!watch) stop->Hide();
        fText->CreateTextViewLayoutItem()->SetExplicitMinSize(BSize(be_plain_font->StringWidth("m") * 24, B_SIZE_UNSET));
        fText->TextView()->SetMaxBytes(200);
        SetDefaultButton(done);
        ShowKind();
        fKind->MenuBar()->MakeFocus();
        CenterIn(owner->Frame());
    }
    void MessageReceived(BMessage* message) override
    {
        if (message->what == kKindChosen) {
            ShowKind();
            if (fText->IsEnabled()) fText->MakeFocus();
            return;
        }
        if (message->what != kStart && message->what != kStop) { BWindow::MessageReceived(message); return; }
        BMessage answer(kPageWatch);
        answer.AddString("action", message->what == kStop ? "stop" : "read");
        answer.AddInt64("tab", fTab);
        answer.AddUInt64("generation", fGeneration);
        if (message->what == kStart) {
            const auto kind = Kind();
            const auto words = Trim(fText->Text());
            const auto amount = pagewatch::ParseAmount(words);
            const bool price = kind == pagewatch::Kind::Below;
            if (kind != pagewatch::Kind::Change && (price ? !amount || *amount <= 0 : words.empty())) {
                fProblem->SetText(price ? "Enter an amount, for example 49.90." : "Enter the text to look for.");
                fText->MakeFocus();
                return;
            }
            answer.AddInt32("kind", int32(kind));
            answer.AddString("words", words.c_str());
            answer.AddDouble("amount", amount.value_or(0));
            answer.AddInt32("hours", pagewatch::kHours[fHours->Menu()->FindMarkedIndex()]);
        }
        BMessenger(fOwner).SendMessage(&answer);
        Quit();
    }

private:
    pagewatch::Kind Kind() const { return pagewatch::Kind(fKind->Menu()->FindMarkedIndex()); }
    void ShowKind()
    {
        fText->SetLabel(Kind() == pagewatch::Kind::Below ? "Amount:" : "Text:");
        fText->SetEnabled(Kind() != pagewatch::Kind::Change);
        fProblem->SetText("");
    }
    BWindow* fOwner;
    int64 fTab;
    uint64 fGeneration;
    BMenuField* fKind;
    BMenuField* fHours;
    BTextControl* fText;
    BStringView* fProblem;
};
}

bool BrowserWindow::CanWatchPage(const Tab& tab) const
{
    return tab.view && !tab.readerActive && !tab.errorView && !tab.safetyView && tab.hasPage
        && pagewatch::CanWatch(fTracking, tab.PageOnShow(), Unrecorded(tab));
}

void BrowserWindow::PageWatchAction(const BMessage& message)
{
    const std::string action = message.GetString("action", "");
    if (action == "open") {
        // From a notification. Its space first, when that is locked.
        const std::string space = message.GetString("space", "");
        if (!space.empty() && SpaceShut(space)) { AskForSpace(space, message); return; }
        const std::string url = message.GetString("url", "");
        const uint32 container = ContainerContext(message.GetUInt32("container", 0)) ? message.GetUInt32("container", 0) : 0;
        if (GoToOpenTab(url, container)) {
            // What is there may be from before the change.
            if (auto* tab = ActiveTab(); tab && tab->view && tab->PageOnShow() == url) tab->view->Reload();
            return;
        }
        BMessage open(kNewTab);
        open.AddString("url", url.c_str());
        open.AddUInt32("container", container);
        if (std::any_of(fSpaceList.begin(), fSpaceList.end(), [&](const SpaceEntry& entry) { return SavedSpace(entry.id) == space; }))
            open.AddString("space", ResolveSpace(fSpaceList, space).id.c_str());
        PostMessage(&open);
        return;
    }
    auto* tab = FindTabByID(message.GetInt64("tab", fSelected));
    if (!tab) return;
    if (!CanWatchPage(*tab)) {
        fStatus->SetText("Summit can watch web pages, outside private windows, off-the-record visits and the local network.");
        return;
    }
    pagewatch::Watches watches(fShared->SinceLastVisit());
    const auto watch = watches.Find(tab->PageOnShow(), tab->container);
    if (action == "ask") {
        if (!watch && !OwnConnectionAllowed(pagewatch::kConnection)) { fStatus->SetText(OwnConnectionOffText(pagewatch::kConnection).c_str()); return; }
        (new PageWatchWindow(this, tab->id, tab->loadGeneration, watch))->Show();
        return;
    }
    if (message.GetUInt64("generation", 0) != tab->loadGeneration) {
        fStatus->SetText("The page changed meanwhile. Choose the command again.");
        return;
    }
    if (action == "stop") {
        if (watch && watches.Stop(watch->key)) fStatus->SetText("Summit no longer watches this page.");
        be_app->PostMessage(kPageWatch);
        return;
    }
    if (action != "read") return;
    fPageWatch = message;
    const pagewatch::Condition condition { pagewatch::Kind(message.GetInt32("kind", 0)), message.GetString("words", ""), message.GetDouble("amount", 0) };
    tab->view->EvaluateJavaScriptIsolated(pagewatch::WatchScript(condition).c_str(), BMessenger(this), kWatchQuery, tab->loadGeneration);
}

bool BrowserWindow::PageWatchResult(const BMessage& message)
{
    if (message.GetUInt64("identifier", 0) != kWatchQuery) return false;
    auto* tab = FindTabByID(fPageWatch.GetInt64("tab", 0));
    BMessenger view;
    if (!tab || !tab->view || message.FindMessenger("view", &view) != B_OK || BMessenger(tab->view) != view
        || message.GetUInt64("generation", 0) != tab->loadGeneration) return true;
    const pagewatch::Condition condition { pagewatch::Kind(fPageWatch.GetInt32("kind", 0)), fPageWatch.GetString("words", ""), fPageWatch.GetDouble("amount", 0) };
    const auto preferences = fShared->Read([](const Profile& profile) { return profile.sinceLastVisit; });
    std::thread([shared = fShared, preferences, condition, url = tab->PageOnShow(), container = tab->container, space = SavedSpace(tab->space),
                    hours = int(fPageWatch.GetInt32("hours", 24)), value = std::string(message.GetString("result", "")), unrecorded = Unrecorded(*tab),
                    window = BMessenger(this)] {
        pagewatch::Watches watches(shared->SinceLastVisit());
        const auto started = watches.Start(preferences, url, container, space, hours, condition, value, std::time(nullptr), unrecorded);
        BMessage status(kSinceLastVisitStatus);
        status.AddString("text", started == pagewatch::Started::Yes ? "Summit watches this page and notifies you."
            : started == pagewatch::Started::AlreadySo ? "It is so already. Summit notifies you when it is so again."
            : started == pagewatch::Started::NoPrice ? "Summit found no price on this page, so it is not watched."
            : "Summit could not watch this page.");
        window.SendMessage(&status);
        be_app->PostMessage(kPageWatch);
    }).detach();
    return true;
}
}
#endif
