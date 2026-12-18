#if SUMMIT_MODERN_WEBKIT
#include "McpApproval.h"
#include "core/McpClients.h"
#include <Button.h>
#include <LayoutBuilder.h>
#include <MessageRunner.h>
#include <StringView.h>
#include <TextView.h>

namespace summit {
namespace {
constexpr uint32 kChoice = 'mcch';
constexpr uint32 kTimedOut = 'mcto';
}

McpApprovalWindow::McpApprovalWindow(const std::string& session, const std::string& client, const std::string& address,
    BMessenger target)
    : BWindow(BRect(0, 0, 460, 150), "Allow MCP Client?", B_TITLED_WINDOW_LOOK, B_FLOATING_ALL_WINDOW_FEEL,
        B_NOT_RESIZABLE | B_NOT_ZOOMABLE | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE)
    , fSession(session)
    , fTarget(target)
{
    const std::string name = client.empty() ? std::string("A program") : "“" + client + "”";
    const std::string where = mcp::LocalAddress(address) ? std::string("on this computer") : "at " + address;
    auto* title = new BStringView("title", (name + " wants to control Summit").c_str());
    BFont bold(be_bold_font);
    title->SetFont(&bold);
    auto* text = new BTextView("text");
    text->SetText((name + " " + where + " connected to Summit's debugging server (MCP). If you allow it, it can read "
        "your pages and click, type and open tabs in them; the toolbar shows when it is in control, with Stop.").c_str());
    text->MakeEditable(false);
    text->MakeSelectable(false);
    text->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
    text->SetWordWrap(true);
    text->SetExplicitMinSize(BSize(420, 52));
    auto button = [](const char* label, mcp::Approval approval) {
        BMessage* message = new BMessage(kChoice);
        message->AddInt32("approval", int32(approval));
        return new BButton(label, label, message);
    };
    BButton* once = button("Allow Once", mcp::Approval::Once);
    BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
        .SetInsets(B_USE_WINDOW_SPACING)
        .Add(title)
        .Add(text)
        .AddGroup(B_HORIZONTAL)
            .Add(button("Deny", mcp::Approval::Denied))
            .AddGlue()
            .Add(button("Always Allow", mcp::Approval::Always))
            .Add(button("Allow for 30 Minutes", mcp::Approval::ThirtyMinutes))
            .Add(once)
        .End();
    SetDefaultButton(once);
    CenterOnScreen();
    BMessage timedOut(kTimedOut);
    fTimeout = std::make_unique<BMessageRunner>(BMessenger(this), &timedOut, bigtime_t(115) * 1000000, 1);
}

McpApprovalWindow::~McpApprovalWindow() = default;

void McpApprovalWindow::MessageReceived(BMessage* message)
{
    if (message->what == kTimedOut) {
        Answer(int32(mcp::Approval::None));
        Quit();
        return;
    }
    if (message->what == kChoice) {
        Answer(message->GetInt32("approval", int32(mcp::Approval::Denied)));
        Quit();
        return;
    }
    BWindow::MessageReceived(message);
}

bool McpApprovalWindow::QuitRequested()
{
    // Closed without a choice: not allowed this time.
    Answer(int32(mcp::Approval::None));
    return true;
}

void McpApprovalWindow::Answer(int32 approval)
{
    if (fAnswered) return;
    fAnswered = true;
    BMessage answer(kMcpApprovalAnswer);
    answer.AddString("session", fSession.c_str());
    answer.AddInt32("approval", approval);
    fTarget.SendMessage(&answer);
}
}
#endif
