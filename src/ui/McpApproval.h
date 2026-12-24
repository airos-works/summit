#pragma once
// Asks whether an MCP client may act in Summit (#648, McpClients.h): Deny,
// Allow Once, Allow for 30 Minutes or Always Allow. The answer goes to
// target as kMcpApprovalAnswer with "session" and "approval" (an
// mcp::Approval as int32). It closes without an answer when the client is gone
// (#838) and before its request gives up.
#include <Messenger.h>
#include <Window.h>
#include <functional>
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
    // The client's request gives up after two minutes (McpAsk).
    bigtime_t fUntil;
    std::unique_ptr<BMessageRunner> fLook;
};
// A request that waits for the answer, on the server's thread (its
// mcp::Caller::gone). A session can have several: one question is for all.
class McpWaiting {
public:
    McpWaiting(const std::string& session, std::function<bool()> gone);
    ~McpWaiting();
    // Whether none of the session's waits any more. Any thread.
    static bool Gone(const std::string& session);

private:
    std::string fSession;
    std::function<bool()> fGone;
};
}
