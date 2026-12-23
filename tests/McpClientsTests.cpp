// MCP sessions, approval, driven tabs and agent tabs (#648).
#include "core/McpAgent.h"
#include "core/McpClients.h"
#include "core/McpHttp.h"
#include "core/Profile.h"
#include "TestPosix.h"
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace summit::mcp;

namespace {
int failures = 0;
void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}
std::string Header(const std::string& response, const std::string& name)
{
    const auto at = response.find(name + ": ");
    if (at == std::string::npos) return {};
    return response.substr(at + name.size() + 2, response.find("\r\n", at) - at - name.size() - 2);
}
}

int main()
{
    auto& clients = Clients::Shared();
    std::vector<std::string> closed;
    int changes = 0;
    clients.SetListeners([&] { ++changes; }, [&](const std::vector<std::string>& tabs) { closed.insert(closed.end(), tabs.begin(), tabs.end()); });

    // Sessions and approval.
    const auto local = clients.Begin("Claude Code", "127.0.0.1", 100);
    const auto remote = clients.Begin("Claude Code", "192.168.1.5", 100);
    Expect(local != remote && clients.Exists(local), "two sessions");
    Expect(!clients.NeedsApproval(local, false, 100), "local clients are not asked by default");
    Expect(clients.NeedsApproval(local, true, 100), "asked when new local clients are asked about");
    Expect(clients.NeedsApproval(remote, false, 100), "other computers are asked");
    clients.Approve(remote, Approval::Once, 100);
    Expect(!clients.NeedsApproval(remote, false, 100), "allowed once: this session");
    const auto remote2 = clients.Begin("Claude Code", "192.168.1.5", 110);
    Expect(clients.NeedsApproval(remote2, false, 110), "once is one session");
    clients.Approve(remote2, Approval::ThirtyMinutes, 110);
    const auto remote3 = clients.Begin("Claude Code", "192.168.1.5", 120);
    Expect(!clients.NeedsApproval(remote3, false, 120), "30 minutes: new sessions too");
    const auto remote4 = clients.Begin("Claude Code", "192.168.1.5", 110 + 1801);
    Expect(clients.NeedsApproval(remote4, false, 110 + 1801), "30 minutes lapse");
    clients.Approve(remote4, Approval::Always, 2000);
    Expect(clients.AlwaysApproved().contains("Claude Code@192.168.1.5"), "always is kept by key");
    const auto other = clients.Begin("Other", "192.168.1.5", 2000);
    Expect(clients.NeedsApproval(other, false, 2000), "another client name is asked");

    // Driving and Stop.
    clients.Acted(local, "1.2", 200);
    auto driven = clients.DrivenTabs(205);
    Expect(driven.size() == 1 && driven[0].tab == "1.2" && driven[0].client == "Claude Code", "driven tab");
    Expect(clients.DrivenTabs(200 + Clients::kDrivingSeconds).empty(), "no longer driven after 20 s");
    clients.AddAgentTab(local, "1.3", true);
    std::string owner;
    bool lean = false;
    Expect(clients.AgentTab("1.3", &owner, &lean) && owner == local && lean, "agent tab");
    clients.End(local, true);
    Expect(closed == std::vector<std::string>({"1.3"}), "Stop closes its agent tabs");
    Expect(clients.Denied(local) && clients.NeedsApproval(local, false, 210), "stopped: refused");
    closed.clear();
    // Stop in a tab ends every session driving it.
    const auto first = clients.Begin("A", "127.0.0.1", 250), second = clients.Begin("A", "127.0.0.1", 250);
    clients.Acted(first, "1.1", 250);
    clients.Acted(second, "1.1", 251);
    clients.AddAgentTab(second, "1.9", false);
    Expect(clients.StopTab("1.1", 255) == 2 && clients.Denied(first) && clients.Denied(second), "Stop ends both sessions");
    Expect(closed == std::vector<std::string>({"1.9"}), "and closes their tabs");
    closed.clear();
    const auto idle = clients.Begin("idle", "127.0.0.1", 300);
    clients.AddAgentTab(idle, "2.1", false);
    clients.Expire(300 + Clients::kIdleSeconds);
    Expect(!clients.Exists(idle) && closed == std::vector<std::string>({"2.1"}), "idle sessions end with their tabs");
    Expect(LocalAddress("127.0.0.1") && LocalAddress("::1") && !LocalAddress("10.0.2.2"), "local addresses");

    // In use: from a tool call until kDrivingSeconds after it finished.
    clients.Reset();
    const auto worker = clients.Begin("Claude Code", "127.0.0.1", 400);
    Expect(!clients.Active(400), "connected only: not in use");
    changes = 0;
    clients.ToolStarted({worker, "Claude Code", "127.0.0.1"}, 400);
    Expect(changes == 1 && clients.Active(400).client == "Claude Code", "a tool call: in use, told once");
    Expect(bool(clients.Active(500)), "a long call stays in use");
    clients.ToolFinished(worker, 500);
    Expect(clients.Active(505).seconds == Clients::kDrivingSeconds - 5, "seconds left");
    clients.ToolStarted({worker, "Claude Code", "127.0.0.1"}, 510);
    clients.ToolFinished(worker, 510);
    Expect(changes == 1, "still in use: not told again");
    Expect(!clients.Active(510 + Clients::kDrivingSeconds), "then no longer in use");
    clients.ToolStarted({worker, "Claude Code", "127.0.0.1"}, 600);
    clients.End(worker, true);
    Expect(!clients.Active(600), "Stop ends it at once");
    clients.ToolFinished(worker, 601);
    clients.ToolStarted({worker, "Claude Code", "127.0.0.1"}, 601);
    Expect(!clients.Active(601), "a stopped session does not count");
    clients.ToolStarted({}, 700);
    clients.ToolFinished({}, 700);
    Expect(clients.Active(701) && clients.Active(701).client.empty(), "a client without a session counts");

    // Through the transport: initialize gives a session id; approval is asked.
    clients.Reset();
    Server server("Summit", "1", "");
    HttpOptions options;
    options.token = "t";
    int asked = 0;
    options.approve = [&](const Caller& caller) {
        ++asked;
        Clients::Shared().Approve(caller.session, caller.client == "denied" ? Approval::Denied : Approval::Once, 0);
        return caller.client != "denied";
    };
    HttpRequest request;
    request.method = "POST";
    request.path = "/mcp";
    request.headers["authorization"] = "Bearer t";
    request.peer = "10.0.2.2";
    request.body = R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"clientInfo":{"name":"mcp.py"}}})";
    bool keepAlive = true;
    std::string response = RespondHttp(server, options, request, keepAlive);
    const std::string session = Header(response, "Mcp-Session-Id");
    Expect(response.starts_with("HTTP/1.1 200") && session.starts_with("summit-") && asked == 1, "initialize: session, asked once");
    request.headers["mcp-session-id"] = session;
    request.body = R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})";
    response = RespondHttp(server, options, request, keepAlive);
    Expect(response.starts_with("HTTP/1.1 200") && asked == 1, "then not asked again");
    Expect(!clients.Active(SteadySeconds()), "initialize and tools/list are not use");
    bool during = false;
    server.Add({"probe", "", Schema(), [&](const Json&) {
        during = bool(clients.Active(SteadySeconds()));
        return ToolResult::Text("ok");
    }});
    request.body = R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"probe"}})";
    RespondHttp(server, options, request, keepAlive);
    Expect(during && clients.Active(SteadySeconds()).client == "mcp.py", "tools/call is use");
    request.headers["mcp-session-id"] = "summit-bogus";
    Expect(RespondHttp(server, options, request, keepAlive).starts_with("HTTP/1.1 404"), "unknown session: 404");
    request.headers.erase("mcp-session-id");
    request.body = R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"clientInfo":{"name":"denied"}}})";
    Expect(RespondHttp(server, options, request, keepAlive).starts_with("HTTP/1.1 403"), "denied client: 403");
    request.method = "DELETE";
    request.headers["mcp-session-id"] = session;
    RespondHttp(server, options, request, keepAlive);
    Expect(!clients.Exists(session), "DELETE ends the session");

    // Profile: new profiles ask; profiles saved before #648 do not; always-allowed clients are kept.
    {
        const auto path = std::filesystem::temp_directory_path() / ("summit-mcp-clients-" + std::to_string(getpid()) + ".json");
        summit::Profile fresh;
        Expect(fresh.mcpAskClients, "new profile asks");
        fresh.mcpApprovedClients.insert("Claude Code@192.168.1.5");
        std::string error;
        Expect(fresh.Save(path, error, 1000, false), "save: " + error);
        auto loaded = summit::Profile::Load(path, error);
        Expect(loaded.mcpAskClients && loaded.mcpApprovedClients.contains("Claude Code@192.168.1.5"), "ask and allowed survive load");
        nlohmann::json j;
        std::ifstream(path) >> j;
        j["mcp"].erase("askClients");
        std::ofstream(path) << j.dump();
        Expect(!summit::Profile::Load(path, error).mcpAskClients, "older profile: not asked");
        std::filesystem::remove(path);
    }

    // Agent scripts: targets from arguments, values passed as JSON (never
    // spliced into the script as code).
    {
        const nlohmann::json arguments = {{"ref", "e3"}, {"text", ""}, {"tab", "1.2"}};
        Expect(HasTarget(arguments) && Target(arguments) == nlohmann::json({{"ref", "e3"}}), "target: ref only");
        Expect(!HasTarget({{"tab", "1.2"}, {"text", ""}}), "no target");
        // How it is clicked goes with a named element too.
        std::string error;
        Expect(ClickFrom(arguments, error).Plain() && error.empty(), "a plain click by default");
        Expect(ClickFrom({{"ref", "e3"}, {"button", "left"}, {"count", 1}}, error).Plain(), "plain when said");
        const auto right = ClickFrom({{"ref", "e3"}, {"button", "right"}}, error);
        Expect(right.button == ClickKind::Right && right.count == 1 && !right.Plain(), "right click");
        const auto twice = ClickFrom({{"text", "Save"}, {"count", 2}, {"modifiers", "Ctrl+Shift"}}, error);
        Expect(twice.button == ClickKind::Left && twice.count == 2 && twice.control && twice.shift && !twice.alt && !twice.Plain(), "double click with keys");
        Expect(ClickFrom({{"count", 99}}, error).count == 3 && ClickFrom({{"count", -1}}, error).count == 1, "count kept in bounds");
        Expect(ClickFrom({{"button", "side"}}, error).Plain() && !error.empty(), "unknown button");
        Expect(ClickFrom({{"modifiers", "Hyper"}}, error).Plain() && !error.empty(), "unknown modifier");
        const std::string script = ActScript({{"name", "x'); alert(1); ('"}}, "click");
        Expect(script.find("\"name\":\"x'); alert(1); ('\"") != std::string::npos, "name passed as a JSON string");
        Expect(SnapshotScript(5).find("const limit = 5;") != std::string::npos, "snapshot limit");
    }

    if (failures) {
        std::cerr << failures << " failures\n";
        return 1;
    }
    std::cout << "mcp clients: all passed\n";
    return 0;
}
