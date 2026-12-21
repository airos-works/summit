#pragma once
// summit-cli (#738): a command for scripts and agents that drives the running
// browser through its MCP server, with the same token, approval and private
// window rules (docs/mcp.md, "The summit-cli command"). What a command line
// means and what the answers mean is here, without sockets, so that it is
// tested on the host; tools/cli/summit-cli.cpp has the connection.
#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <vector>

namespace summit::cli {

using Json = nlohmann::json;

enum Exit : int {
    kOk = 0,
    kFailed = 1,      // the browser could not do it
    kUsage = 2,       // the command line is wrong
    kUnreachable = 3, // Summit is not running, or its server is off
    kRefused = 4,     // not allowed by the person or the token
    kTimeout = 5,     // wait's time is up
};

struct Command {
    enum class Kind { Call, Tools, Watch, Wait, Help, Version } kind = Kind::Help;
    std::string tool;     // Call: the server's tool
    Json arguments = Json::object();
    std::string verb;     // as typed ("read"), for how the answer is shown
    std::string output;   // screenshot: the file
    std::string profile;  // --profile: a folder; empty for the default one
    bool json = false;    // --json: the answer's data, whole
    // Wait: until the tab has loaded, its address contains url, its title
    // contains title, or script is true in the page.
    std::string tab, url, title, script;
    double timeout = 30;
    double interval = 1;  // Watch
};
// The command line after the program's name; nullopt with error in words.
std::optional<Command> Parse(const std::vector<std::string>& arguments, std::string& error);
std::string HelpText();

// The front ends' tools differ in a few argument names. Fits a call to the
// server's tools/list; an error in words when this Summit cannot do it.
std::string Adapt(Command&, const Json& tools);

// A tool's answer: its data (structuredContent, else the text parsed or as a
// string), and what a person reads.
Json AnswerData(const Json& result);
std::string AnswerText(const Command&, const Json& data);

// Watch: what changed since the last `tabs` answer, one object each:
// {"event": "opened" | "closed" | "navigated" | "titled" | "loaded" |
// "selected", "tab", "url", "title"}. The first answer reports nothing.
class Watcher {
public:
    std::vector<Json> Update(const Json& tabs);

private:
    std::optional<std::vector<Json>> fTabs;
};
// Every tab of a `tabs` answer, in order.
std::vector<Json> Tabs(const Json& answer);
// Wait: whether the tab (empty: the front window's selected one) is there
// and meets the command's conditions other than script; nullopt: gone.
std::optional<bool> Reached(const Command&, const Json& tabs);

} // namespace summit::cli
