// Built by tools/test-engine-workspace-visibility.py against the engine patch.
#include <Application.h>
#include <Message.h>
#include <MessageFilter.h>
#include <Messenger.h>
#include <View.h>
#include <Window.h>

#include <cstdio>
#include <initializer_list>

#include "WindowVisibilityFilterHaiku.h"

namespace {

constexpr uint32 kBarrier = 'vbar';

class TestWindow final : public BWindow {
public:
    TestWindow()
        : BWindow(BRect(48, 64, 300, 154), "Visibility", B_TITLED_WINDOW, B_AVOID_FOCUS)
    {
    }

    void MessageReceived(BMessage* message) override
    {
        if (message->what == kBarrier) {
            message->SendReply(B_REPLY);
            return;
        }
        BWindow::MessageReceived(message);
    }

    bool Drain()
    {
        // Each level can post another message behind the barrier. Wait for
        // the window, container, tabs and finally the filters' messages.
        BMessenger target(this);
        for (int i = 0; i < 4; ++i) {
            BMessage request(kBarrier), reply;
            if (target.SendMessage(&request, &reply, 2000000, 2000000) != B_OK || reply.what != B_REPLY)
                return false;
        }
        return true;
    }
};

class Tab final : public BView {
public:
    Tab()
        : BView(BRect(0, 0, 1, 1), "tab", 0, 0)
    {
    }

    void MessageReceived(BMessage* message) override
    {
        if (message->what == viewWindowVisibilityHaiku) {
            ++checks;
            return;
        }
        if (message->what == B_WORKSPACE_ACTIVATED || message->what == B_WORKSPACES_CHANGED)
            ++notices;
        BView::MessageReceived(message);
    }

    int checks = 0;
    int notices = 0;
};

} // namespace

int main()
{
    BApplication app("application/x-vnd.Summit-WorkspaceVisibilityTest");
    auto* window = new TestWindow;
    auto* container = new BView(window->Bounds(), "container", 0, 0);
    window->AddChild(container);
    Tab* tabs[48];
    for (auto& tab : tabs) {
        tab = new Tab;
        container->AddChild(tab);
        window->AddCommonFilter(new WindowVisibilityFilterHaiku(BMessenger(tab)));
    }
    window->Show();
    if (!window->Drain() || !window->Lock())
        return 2;

    bool passed = true;
    auto check = [&](BMessage& message, const char* name, bool workspace = false) {
        for (auto* tab : tabs)
            tab->checks = tab->notices = 0;
        if (window->PostMessage(&message, window) != B_OK)
            return false;
        window->Unlock();
        if (!window->Drain() || !window->Lock())
            return false;
        int checks = 0, notices = 0;
        bool ok = true;
        for (auto* tab : tabs) {
            checks += tab->checks;
            notices += tab->notices;
            if (tab->checks != 1 || tab->notices != int(workspace))
                ok = false;
        }
        if (message.what == B_MINIMIZE && window->IsMinimized() != message.GetBool("minimize", false))
            ok = false;
        std::printf("%s %s, %d checks and %d forwarded notices for 48 tabs\n",
            ok ? "PASS" : "FAIL", name, checks, notices);
        passed &= ok;
        return true;
    };

    // Inject the messages locally. The test leaves the desktop on its original workspace.
    BMessage activate(B_WORKSPACE_ACTIVATED);
    activate.AddInt32("workspace", current_workspace());
    activate.AddBool("active", true);
    BMessage changed(B_WORKSPACES_CHANGED);
    changed.AddInt32("old", window->Workspaces());
    changed.AddInt32("new", window->Workspaces());
    BMessage move(B_WINDOW_MOVED);
    move.AddPoint("where", window->Frame().LeftTop());
    BMessage resize(B_WINDOW_RESIZED);
    resize.AddInt32("width", window->Bounds().IntegerWidth());
    resize.AddInt32("height", window->Bounds().IntegerHeight());
    if (!check(activate, "workspace activation", true) || !check(changed, "workspace membership", true)
        || !check(move, "move") || !check(resize, "resize"))
        return 2;
    for (bool hidden : {true, false}) {
        BMessage minimize(B_MINIMIZE);
        minimize.AddBool("minimize", hidden);
        if (!check(minimize, hidden ? "minimize" : "restore"))
            return 2;
    }
    window->Quit();
    return passed ? 0 : 1;
}
