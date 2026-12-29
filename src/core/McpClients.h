#pragma once
// The MCP server's clients (#648): each initialize starts a session
// (Mcp-Session-Id) with the client's name and address; tools learn which
// session calls them (CurrentCaller), so the browser can show who drives a
// tab ("Claude Code is in control" with Stop), close a session's own tabs
// when it ends, and ask before a new client may act (Allow Once, Allow for
// 30 Minutes, Always Allow). No Haiku here: tests/McpTests.cpp covers it.
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace summit::mcp {
// The request this thread answers.
struct Caller {
    std::string session;
    std::string client;
    std::string address;
    // While the user is asked about it (HttpOptions::approve): whether nobody
    // waits for the answer any more, as the program ended its connection or
    // was answered already. Any thread, also afterwards. Not set in tools.
    std::function<bool()> gone {};
};
const Caller& CurrentCaller();
void SetCurrentCaller(Caller);
// Whether an address is this computer's (127.x, ::1, "localhost").
bool LocalAddress(const std::string& address);
// The clock sessions are kept by (seconds, monotonic).
int64_t SteadySeconds();

enum class Approval { None, Once, ThirtyMinutes, Always, Denied };
const char* ApprovalName(Approval);

class Clients {
public:
    static Clients& Shared();
    // Sessions without a request for this long end (their agent tabs close).
    static constexpr int64_t kIdleSeconds = 15 * 60;
    // A tab counts as driven for this long after a client's last action in it.
    static constexpr int64_t kDrivingSeconds = 20;
    static constexpr int64_t kApprovalSeconds = 30 * 60;

    // A new session for an initialize; its id.
    std::string Begin(const std::string& client, const std::string& address, int64_t now);
    // DELETE, Stop or idle: the session's agent tabs are handed to onEnded.
    void End(const std::string& session, bool stopped = false);
    bool Exists(const std::string& session) const;
    std::optional<Caller> Find(const std::string& session) const;
    // A request of the session (keeps it alive); false for unknown ones.
    bool Touch(const std::string& session, int64_t now);
    // Ends the sessions idle for kIdleSeconds.
    void Expire(int64_t now);

    // Approval: whether the session may use the tools now. ask says whether
    // new local clients are asked too (clients from other computers are
    // always asked unless approved). Always-approved clients are the
    // profile's ("name@address"), given by SetAlwaysApproved.
    bool NeedsApproval(const std::string& session, bool askLocal, int64_t now) const;
    void Approve(const std::string& session, Approval, int64_t now);
    bool Denied(const std::string& session) const;
    void SetAlwaysApproved(std::set<std::string>);
    std::set<std::string> AlwaysApproved() const;
    static std::string ClientKey(const Caller&);

    // A tool acted in a tab ("WINDOW.TAB"): the tab is driven by the session.
    void Acted(const std::string& session, const std::string& tab, int64_t now);
    struct Driving {
        std::string session, client, tab;
        int64_t when = 0;
    };
    std::vector<Driving> DrivenTabs(int64_t now) const;
    // Tool calls, in a tab or not and with a session or not: while one runs
    // and for kDrivingSeconds after the last, a client is using the browser
    // (the address bar's robot and stripes). Connecting, listing the tools
    // and pings do not count. Server::HandleMessage reports them.
    void ToolStarted(const Caller&, int64_t now);
    void ToolFinished(const std::string& session, int64_t now);
    struct Activity {
        // Seconds until it lapses if nothing more happens; 0: not in use.
        int64_t seconds = 0;
        // The client that acted last; empty when it gave no name.
        std::string client;
        explicit operator bool() const { return seconds > 0; }
    };
    Activity Active(int64_t now) const;
    // Agent-owned tabs: opened by a session, closed when it ends.
    void AddAgentTab(const std::string& session, const std::string& tab, bool lean);
    bool AgentTab(const std::string& tab, std::string* session = nullptr, bool* lean = nullptr) const;
    std::vector<std::string> AgentTabs(const std::string& session) const;
    // Stop in a tab: every session driving it (or owning it) ends as
    // stopped. How many.
    int StopTab(const std::string& tab, int64_t now);

    // Called (without the lock) when sessions, approvals or driven tabs
    // change; onEnded with a session's agent tabs when it ends.
    void SetListeners(std::function<void()> changed, std::function<void(const std::vector<std::string>& tabs)> ended);
    void Reset();

private:
    struct Session {
        Caller caller;
        int64_t started = 0, lastSeen = 0;
        Approval approval = Approval::None;
        std::map<std::string, int64_t> acted;
        std::map<std::string, bool> agentTabs;
    };
    struct ToolUse {
        std::string client;
        int64_t last = 0;
        int running = 0;
    };
    Activity ActiveLocked(int64_t now) const;
    void Changed();
    mutable std::mutex fLock;
    std::map<std::string, Session> fSessions;
    // By session; "" for clients that send none.
    std::map<std::string, ToolUse> fToolUse;
    // Allowed for 30 minutes, by ClientKey: until when.
    std::map<std::string, int64_t> fAllowedUntil;
    std::set<std::string> fAlways;
    uint64_t fNext = 1;
    std::function<void()> fChanged;
    std::function<void(const std::vector<std::string>&)> fEnded;
};
}
