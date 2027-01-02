// summit-cli (#738): command lines, fitting them to a front end's tools,
// answers, events and waiting; and the program itself against a server.
#include "core/CommandLine.h"
#include "core/McpClients.h"
#include "core/McpHttp.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>
#ifdef __APPLE__
#include <TargetConditionals.h>
#endif
#ifndef _WIN32
#include <sys/wait.h>
#endif
#include "TestPosix.h"

using namespace summit::cli;

namespace {
int failures = 0;
void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}
Command Line(std::vector<std::string> words)
{
    std::string error;
    auto command = Parse(words, error);
    Expect(command.has_value(), words.empty() ? "empty" : words[0] + ": " + error);
    return command.value_or(Command());
}
bool Wrong(std::vector<std::string> words)
{
    std::string error;
    return !Parse(words, error) && !error.empty();
}
Json Tool(const char* name, Json properties) { return { { "name", name }, { "inputSchema", { { "type", "object" }, { "properties", std::move(properties) } } } }; }
// A list of one is spelled out: older Clang reads Json { x } as a copy of x.
Json Answer(const std::vector<Json>& tabs, bool active = true)
{
    const Json window = { { "id", 1 }, { "active", active }, { "tabs", tabs } };
    return { { "windows", Json::array({ window }) } };
}
Json Tab(const char* id, const char* url, const char* title, bool loading = false, bool selected = false)
{
    return { { "id", id }, { "url", url }, { "title", title }, { "loading", loading }, { "selected", selected } };
}
std::string Events(const std::vector<Json>& events)
{
    std::string text;
    for (const auto& event : events) text += event["event"].get<std::string>() + ":" + event["tab"].get<std::string>() + " ";
    return text;
}
int RunProgram(const std::string& command, std::string& output)
{
    output.clear();
#ifdef _WIN32
    // cmd takes the first and the last quote of the line away.
    FILE* pipe = popen(("\"" + command + " 2>&1\"").c_str(), "r");
#else
    FILE* pipe = popen((command + " 2>&1").c_str(), "r");
#endif
    if (!pipe) return -1;
    char buffer[4096];
    while (size_t count = fread(buffer, 1, sizeof(buffer), pipe)) output.append(buffer, count);
    const int status = pclose(pipe);
#ifdef _WIN32
    return status;
#else
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}
std::string Quote(const std::string& text)
{
#ifdef _WIN32
    return '"' + text + '"';
#else
    return "'" + text + "'";
#endif
}
}

int main(int argc, char** argv)
{
    auto open = Line({ "open", "https://a.test/", "--background", "--window=2" });
    Expect(open.tool == "open_tab" && open.arguments == Json({ { "url", "https://a.test/" }, { "background", true }, { "window", 2 } }), "open");
    Expect(Line({ "go", "1.2", "a.test" }).arguments == Json({ { "tab", "1.2" }, { "url", "a.test" } }), "go with a tab");
    Expect(Line({ "go", "127.0.0.1" }).arguments == Json({ { "url", "127.0.0.1" } }), "an address of digits is no tab");
    Expect(Line({ "type", "42" }).arguments == Json({ { "text", "42" } }), "one word is the text");
    Expect(Line({ "type", "1.2", "--", "--json" }).arguments == Json({ { "tab", "1.2" }, { "text", "--json" } }), "words after --");
    Expect(Line({ "click", "1.1", "--text", "Sign in" }).arguments == Json({ { "tab", "1.1" }, { "text", "Sign in" } }), "click");
    Expect(Line({ "call", "tabs", "{\"a\":1}" }).arguments == Json({ { "a", 1 } }), "call");
    Expect(Line({}).kind == Command::Kind::Help && Line({ "open", "--help" }).kind == Command::Kind::Help, "help");
    for (auto words : std::vector<std::vector<std::string>> { { "open" }, { "close" }, { "close", "abc" }, { "nope" }, { "--nope" }, { "tabs", "x" }, { "tabs", "--ref", "e1" }, { "click" },
             { "click", "--ref", "e1", "--text", "x" }, { "call", "x", "[1]" }, { "wait", "--timeout", "soon" }, { "watch", "--interval", "0" }, { "open", "x", "--window", "one" }, { "eval", "--window" } })
        Expect(Wrong(words), "wrong: " + words[0]);

    // Two front ends' names for the same thing.
    const Json linuxTools = { Tool("evaluate", { { "tab", {} }, { "script", {} } }), Tool("open_tab", { { "url", {} }, { "background", {} } }), Tool("tab_control", { { "tab", {} }, { "action", { { "enum", { "close", "mute" } } } } }) };
    const Json airTools = { Tool("evaluate", { { "tab", {} }, { "expression", {} } }), Tool("open_tab", { { "url", {} }, { "select", {} } }), Tool("open_window", { { "url", {} }, { "kind", {} } }), Tool("tab_control", { { "tab", {} }, { "action", { { "enum", { "close" } } } } }) };
    auto eval = Line({ "eval", "1+1" });
    Expect(Adapt(eval, linuxTools).empty() && eval.arguments.contains("script") && Adapt(eval, airTools).empty() && eval.arguments == Json({ { "expression", "1+1" } }), "evaluate");
    open = Line({ "open", "x", "--background" });
    Expect(Adapt(open, airTools).empty() && open.arguments == Json({ { "url", "x" }, { "select", false } }), "background");
    auto window = Line({ "window", "--private" });
    Expect(Adapt(window, airTools).empty() && window.arguments == Json({ { "kind", "private" } }), "private window");
    auto mute = Line({ "mute", "1.1" });
    Expect(Adapt(mute, linuxTools).empty() && !Adapt(mute, airTools).empty(), "a verb this front end lacks");
    window = Line({ "window" });
    Expect(!Adapt(window, linuxTools).empty(), "a tool this front end lacks");

    Expect(AnswerText(Line({ "tabs" }), Answer({ Tab("1.1", "https://a.test/", "A", false, true) })) == "1.1\t*\thttps://a.test/\tA\n", "tabs as text");
    Expect(Tabs(Answer({ Tab("1.1", "", "") })["windows"]).size() == 1 && Tabs("text").empty() && Tabs(Json()).empty(), "a bare list of windows, and no list");
    Expect(AnswerText(eval, { { "value", 2 } }) == "2\n" && AnswerText(eval, "text") == "text\n", "values");
    Expect(AnswerData({ { "content", { { { "type", "text" }, { "text", "{\"a\":1}" } } } } }) == Json({ { "a", 1 } }), "text that is data");

    Watcher watcher;
    Expect(watcher.Update(Answer({ Tab("1.1", "https://a.test/", "A", false, true) })).empty(), "the first look reports nothing");
    Expect(Events(watcher.Update(Answer({ Tab("1.1", "https://a.test/", "A"), Tab("1.2", "https://b.test/", "", true, true) }))) == "opened:1.2 selected:1.2 ", "opened");
    Expect(Events(watcher.Update(Answer({ Tab("1.1", "https://a.test/", "A"), Tab("1.2", "https://b.test/", "B", false, true) }))) == "titled:1.2 loaded:1.2 ", "loaded");
    Expect(Events(watcher.Update(Answer({ Tab("1.2", "https://b.test/2", "B", true, true) }))) == "closed:1.1 navigated:1.2 ", "navigated");

    auto wait = Line({ "wait", "1.2", "--url", "b.test" });
    Expect(Reached(wait, Answer({ Tab("1.2", "https://b.test/", "B", true) })) == false && Reached(wait, Answer({ Tab("1.2", "https://b.test/", "B") })) == true
        && !Reached(wait, Answer({ Tab("1.1", "https://b.test/", "B") })), "wait");
    Expect(Reached(Line({ "wait" }), Answer({ Tab("1.1", "", ""), Tab("1.2", "", "", true, true) })) == false, "the selected tab");

    // The program, against the real transport.
    if (argc > 1) {
        namespace mcp = summit::mcp;
        auto server = std::make_shared<mcp::Server>("Summit", "1.0", "");
        server->Add({ "tabs", "", mcp::Schema(), [](const mcp::Json&) { return mcp::ToolResult::Data(Answer({ Tab("1.1", "https://a.test/", "A", false, true) })); } });
        server->Add({ "evaluate", "", mcp::Schema().String("tab", "").String("script", "", true),
            [](const mcp::Json& arguments) { return mcp::ToolResult::Text(mcp::StringArgument(arguments, "script")); } });
        server->Add({ "screenshot", "", mcp::Schema().String("tab", ""), [](const mcp::Json&) { return mcp::ToolResult::Image("aGk=", "image/png"); } });
        mcp::HttpOptions options;
        options.address = "127.0.0.1";
        options.port = 0;
        options.token = "secret";
        options.askLocalClients = true;
        bool allow = true;
        std::string client;
        options.approve = [&](const mcp::Caller& caller) {
            client = caller.client;
            if (allow) mcp::Clients::Shared().Approve(caller.session, mcp::Approval::Once, mcp::SteadySeconds());
            return allow;
        };
        // A fork() (popen) while a program's first thread starts can stop it on
        // Haiku R1/beta6, whose heap counts its locks too early: start one now.
        std::thread([] { }).join();
        mcp::HttpServer http(server, options);
        Expect(http.Start().empty(), "the test server starts");
        const std::string profile = summit::MakeTestFolder("summit-cli-test");
        const auto save = [&](bool enabled, const std::string& token) {
            std::ofstream(profile + "/profile.json") << Json({ { "mcp", { { "enabled", enabled }, { "port", http.BoundPort() }, { "token", token } } } });
        };
        std::string program = Quote(argv[1]) + " --profile " + Quote(profile) + " ";
#if defined(__APPLE__) && TARGET_OS_SIMULATOR
        // popen starts the Mac's /bin/sh, which drops dyld variables.
        // Restore the simulator runtime for the iOS CLI it launches.
        if (const char* root = std::getenv("DYLD_ROOT_PATH"))
            program = "DYLD_ROOT_PATH=" + Quote(root) + " " + program;
#endif
        std::string output;
        save(true, "secret");
        Expect(RunProgram(program + "tabs", output) == kOk && output == "1.1\t*\thttps://a.test/\tA\n" && client == "summit-cli", "tabs: " + output);
        Expect(RunProgram(program + "--json tabs", output) == kOk && Tabs(Json::parse(output)).size() == 1, "tabs as JSON");
        Expect(RunProgram(program + "eval " + Quote("a b"), output) == kOk && output == "a b\n", "eval: " + output);
        Expect(RunProgram(program + "screenshot " + Quote(profile + "/shot"), output) == kOk && std::filesystem::file_size(profile + "/shot") == 2, "screenshot: " + output);
        Expect(RunProgram(program + "wait --url a.test --timeout 1", output) == kOk, "wait: " + output);
        Expect(RunProgram(program + "wait --url z.test --timeout 0.3", output) == kTimeout, "wait times out");
        Expect(RunProgram(program + "wait 9.9", output) == kFailed, "no such tab");
        Expect(RunProgram(program + "pin 1.1", output) == kFailed, "no such tool: " + output);
        Expect(RunProgram(program + "nope", output) == kUsage, "usage");
        allow = false;
        Expect(RunProgram(program + "tabs", output) == kRefused, "not allowed: " + output);
        save(true, "wrong");
        Expect(RunProgram(program + "tabs", output) == kRefused, "wrong token: " + output);
        save(false, "secret");
        Expect(RunProgram(program + "tabs", output) == kUnreachable, "server off: " + output);
        http.Stop();
        std::filesystem::remove_all(profile);
    }
    if (!failures) std::cout << "Command line tests passed\n";
    return failures != 0;
}
