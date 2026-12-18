#pragma once
// Asks whether an MCP client may act in Summit (#648, McpClients.h): Deny,
// Allow Once, Allow for 30 Minutes or Always Allow. The answer goes to
// target as kMcpApprovalAnswer with "session" and "approval" (an
// mcp::Approval as int32).
#include <Messenger.h>
#include <Window.h>
#include <memory>
#include <string>

class BMessageRunner;

namespace summit {
constexpr uint32 kMcpApprovalAnswer = 'mcaa';

class McpApprovalWindow : public BWindow {
public:
    McpApprovalWindow(const std::string& session, const std::string& client, const std::string& address, BMessenger target);
    void MessageReceived(BMessage* message) override;
    ~McpApprovalWindow() override;
    bool QuitRequested() override;

private:
    void Answer(int32 approval);
    std::string fSession;
    BMessenger fTarget;
    bool fAnswered = false;
    // Unanswered when the client stops waiting (McpAsk's 2 minutes): closed.
    std::unique_ptr<BMessageRunner> fTimeout;
};
}
