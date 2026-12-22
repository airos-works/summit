#include "CommandLine.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>

namespace summit::cli {

namespace {

std::string Text(const Json& object, const char* key)
{
    const auto item = object.find(key);
    if (item == object.end()) return {};
    return item->is_string() ? item->get<std::string>() : item->is_null() ? std::string() : item->dump();
}

bool Flag(const Json& object, const char* key)
{
    const auto item = object.find(key);
    return item != object.end() && item->is_boolean() && item->get<bool>();
}

// "3", "1.2": how tabs lists them.
bool TabName(const std::string& text)
{
    return !text.empty() && text.find_first_not_of("0123456789.") == std::string::npos;
}

bool ParseNumber(const std::string& text, double& value)
{
    char* end = nullptr;
    value = std::strtod(text.c_str(), &end);
    return !text.empty() && end && !*end && std::isfinite(value) && value >= 0;
}

const Json* FindTool(const Json& tools, const std::string& name)
{
    for (const auto& tool : tools)
        if (Text(tool, "name") == name) return &tool;
    return nullptr;
}

const Json* Property(const Json& tool, const char* name)
{
    const auto schema = tool.find("inputSchema");
    if (schema == tool.end()) return nullptr;
    const auto properties = schema->find("properties");
    if (properties == schema->end()) return nullptr;
    const auto property = properties->find(name);
    return property == properties->end() ? nullptr : &*property;
}

bool Offers(const Json& tool, const char* property, const std::string& value)
{
    const auto* found = Property(tool, property);
    if (!found) return false;
    const auto values = found->find("enum");
    return values == found->end() || std::find(values->begin(), values->end(), value) != values->end();
}

// A `tabs` answer's windows: the list itself (Linux) or under "windows".
Json Windows(const Json& answer)
{
    if (answer.is_array()) return answer;
    const auto windows = answer.is_object() ? answer.find("windows") : answer.end();
    return answer.is_object() && windows != answer.end() && windows->is_array() ? *windows : Json::array();
}

constexpr const char* kPageText = "document.body ? document.body.innerText : ''";

} // namespace

std::string HelpText()
{
    return R"(Usage: summit-cli [--profile FOLDER] [--json] COMMAND

Drives the running Summit through its debugging server. Turn it on first in
Preferences > Developer (Let debugging tools connect to Summit). Summit asks
before a new command may act; Allow for 30 Minutes or Always Allow keeps it
from asking each time.

Tabs (TAB is a name such as 1.2 from "tabs"; without one, the selected tab)
  tabs                       list windows and tabs
  open URL [--background] [--window N]
  window [URL] [--private]   open a window
  select | close TAB
  mute | unmute | pin | unpin TAB
Pages
  go [TAB] URL               load an address
  back | forward | reload | stop [TAB]
  read [TAB]                 the page's text
  snapshot [TAB]             its links, buttons and fields, with refs
  click [TAB] (--ref R | --text T | --label L | --selector CSS)
  type [TAB] TEXT            into the focused field
  key [TAB] KEY              Enter, Tab, Escape, ArrowDown...
  eval [TAB] SCRIPT          the value of a JavaScript expression
  screenshot [TAB] FILE      a PNG
Waiting
  wait [TAB] [--url PART] [--title PART] [--script JS] [--timeout SECONDS]
                             until loaded and all conditions hold (30 s)
  watch [--interval SECONDS] a JSON line per tab event, until stopped
Anything else the server can do
  tools                      list its tools
  call TOOL [JSON]           call one with its arguments

Exit status: 0 done, 1 failed, 2 wrong usage, 3 Summit not reachable,
4 not allowed, 5 wait timed out.
)";
}

std::optional<Command> Parse(const std::vector<std::string>& arguments, std::string& error)
{
    Command command;
    std::vector<std::string> words;
    std::map<std::string, std::string> options;
    bool plain = false;
    static const std::map<std::string, bool> kOptions = { { "--profile", true }, { "--json", false }, { "--background", false }, { "--window", true },
        { "--private", false }, { "--ref", true }, { "--text", true }, { "--label", true }, { "--selector", true }, { "--url", true },
        { "--title", true }, { "--script", true }, { "--timeout", true }, { "--interval", true }, { "--help", false }, { "-h", false }, { "--version", false } };
    for (size_t i = 0; i < arguments.size(); ++i) {
        const auto& word = arguments[i];
        if (plain || word.size() < 2 || word[0] != '-') { words.push_back(word); continue; }
        if (word == "--") { plain = true; continue; }
        const size_t equals = word.find('=');
        const auto name = word.substr(0, equals);
        const auto known = kOptions.find(name);
        if (known == kOptions.end()) { error = "Unknown option " + name + "."; return std::nullopt; }
        if (!known->second) {
            if (equals != std::string::npos) { error = name + " takes no value."; return std::nullopt; }
            options[name] = "1";
        } else if (equals != std::string::npos) options[name] = word.substr(equals + 1);
        else if (i + 1 < arguments.size()) options[name] = arguments[++i];
        else { error = name + " needs a value."; return std::nullopt; }
    }
    const auto take = [&](const char* name) {
        std::string value;
        if (const auto item = options.find(name); item != options.end()) { value = item->second; options.erase(item); }
        return value;
    };
    command.profile = take("--profile");
    command.json = !take("--json").empty();
    const bool longHelp = !take("--help").empty(), shortHelp = !take("-h").empty(), help = longHelp || shortHelp;
    if (!take("--version").empty()) { command.kind = Command::Kind::Version; return command; }
    if (help || words.empty() || words[0] == "help") return command;
    command.verb = words[0];
    words.erase(words.begin());
    const auto& verb = command.verb;
    command.kind = Command::Kind::Call;
    auto& call = command.arguments;
    // A first word that is a tab's name, when more has to follow or nothing.
    const auto tab = [&](size_t following) {
        if (words.size() > following && TabName(words[0])) { call["tab"] = words[0]; words.erase(words.begin()); }
    };
    const auto one = [&](const char* key, const char* what) {
        if (words.empty()) { error = verb + " needs " + what + "."; return false; }
        call[key] = words[0];
        words.erase(words.begin());
        return true;
    };
    if (verb == "tabs") command.tool = "tabs";
    else if (verb == "tools") command.kind = Command::Kind::Tools;
    else if (verb == "open") {
        command.tool = "open_tab";
        if (!one("url", "an address")) return std::nullopt;
        call["background"] = !take("--background").empty();
        if (const auto window = take("--window"); !window.empty()) {
            if (window.size() > 9 || window.find_first_not_of("0123456789") != std::string::npos) { error = "--window needs a window's number."; return std::nullopt; }
            call["window"] = std::stoi(window);
        }
    } else if (verb == "window") {
        command.tool = "open_window";
        if (!words.empty() && !one("url", "")) return std::nullopt;
        if (!take("--private").empty()) call["private"] = true;
    } else if (verb == "select" || verb == "close" || verb == "mute" || verb == "unmute" || verb == "pin" || verb == "unpin") {
        command.tool = "tab_control";
        call["action"] = verb;
        if (words.empty() || !TabName(words[0])) { error = verb + " needs a tab, such as 1.2 (see summit-cli tabs)."; return std::nullopt; }
        tab(0);
    } else if (verb == "go") {
        command.tool = "navigate";
        tab(1);
        if (!one("url", "an address")) return std::nullopt;
    } else if (verb == "back" || verb == "forward" || verb == "reload" || verb == "stop") {
        command.tool = "navigate";
        call["action"] = verb;
        tab(0);
    } else if (verb == "read") {
        command.tool = "evaluate";
        call["script"] = kPageText;
        tab(0);
    } else if (verb == "snapshot") {
        command.tool = "snapshot";
        tab(0);
    } else if (verb == "click") {
        command.tool = "click";
        tab(0);
        size_t targets = 0;
        for (const char* name : { "--ref", "--text", "--label", "--selector" })
            if (const auto value = take(name); !value.empty()) { call[name + 2] = value; ++targets; }
        if (targets != 1) { error = "click needs one of --ref, --text, --label and --selector."; return std::nullopt; }
    } else if (verb == "type") {
        command.tool = "type_text";
        tab(1);
        if (!one("text", "the text")) return std::nullopt;
    } else if (verb == "key") {
        command.tool = "press_key";
        tab(1);
        if (!one("key", "a key's name")) return std::nullopt;
    } else if (verb == "eval") {
        command.tool = "evaluate";
        tab(1);
        if (!one("script", "a script")) return std::nullopt;
    } else if (verb == "screenshot") {
        command.tool = "screenshot";
        tab(1);
        if (words.empty()) { error = "screenshot needs a file."; return std::nullopt; }
        command.output = words[0];
        words.erase(words.begin());
    } else if (verb == "call") {
        if (words.empty()) { error = "call needs a tool (see summit-cli tools)."; return std::nullopt; }
        command.tool = words[0];
        words.erase(words.begin());
        if (!words.empty()) {
            call = Json::parse(words[0], nullptr, false);
            if (!call.is_object()) { error = "The arguments must be a JSON object, such as '{\"tab\": \"1.2\"}'."; return std::nullopt; }
            words.erase(words.begin());
        }
    } else if (verb == "wait") {
        command.kind = Command::Kind::Wait;
        if (!words.empty() && TabName(words[0])) { command.tab = words[0]; words.erase(words.begin()); }
        command.url = take("--url");
        command.title = take("--title");
        command.script = take("--script");
        if (const auto text = take("--timeout"); !text.empty() && !ParseNumber(text, command.timeout)) { error = "--timeout needs seconds."; return std::nullopt; }
    } else if (verb == "watch") {
        command.kind = Command::Kind::Watch;
        if (const auto text = take("--interval"); !text.empty() && (!ParseNumber(text, command.interval) || command.interval < 0.1)) {
            error = "--interval needs seconds, 0.1 or more.";
            return std::nullopt;
        }
    } else {
        error = "Unknown command " + verb + ". See summit-cli --help.";
        return std::nullopt;
    }
    if (!words.empty()) { error = "Unexpected \"" + words[0] + "\" after " + verb + "."; return std::nullopt; }
    if (!options.empty()) { error = options.begin()->first + " does not go with " + verb + "."; return std::nullopt; }
    return command;
}

std::string Adapt(Command& command, const Json& tools)
{
    if (command.kind != Command::Kind::Call) return {};
    const auto* tool = FindTool(tools, command.tool);
    if (!tool) return "This Summit has no " + command.tool + " tool.";
    auto& call = command.arguments;
    if (command.verb == "call") return {};
    // What the front ends name differently.
    const auto rename = [&](const char* from, const char* to) {
        if (call.contains(from) && !Property(*tool, from) && Property(*tool, to)) { call[to] = call[from]; call.erase(from); }
    };
    rename("script", "expression");
    if (command.tool == "open_tab" && !Property(*tool, "background") && Property(*tool, "select")) {
        call["select"] = !Flag(call, "background");
        call.erase("background");
    }
    if (command.tool == "open_window" && Flag(call, "private") && !Property(*tool, "private")) {
        call.erase("private");
        call["kind"] = "private";
    }
    if (call.contains("action") && !Offers(*tool, "action", call["action"].get<std::string>())) return "This Summit can't " + command.verb + " a tab.";
    for (const auto& [name, value] : call.items())
        if (!Property(*tool, name.c_str())) return "This Summit's " + command.tool + " has no \"" + name + "\".";
    return {};
}

Json AnswerData(const Json& result)
{
    if (const auto data = result.find("structuredContent"); data != result.end() && !data->is_null()) return *data;
    std::string text;
    if (const auto content = result.find("content"); content != result.end() && content->is_array())
        for (const auto& block : *content)
            if (Text(block, "type") == "text") text += (text.empty() ? "" : "\n") + Text(block, "text");
    auto parsed = Json::parse(text, nullptr, false);
    return parsed.is_discarded() ? Json(text) : parsed;
}

std::vector<Json> Tabs(const Json& answer)
{
    std::vector<Json> tabs;
    for (const auto& window : Windows(answer))
        if (const auto list = window.find("tabs"); list != window.end() && list->is_array())
            for (const auto& tab : *list) if (tab.is_object()) tabs.push_back(tab);
    return tabs;
}

std::string AnswerText(const Command& command, const Json& data)
{
    if (command.tool == "tabs") {
        std::string text;
        for (const auto& tab : Tabs(data))
            text += Text(tab, "id") + (Flag(tab, "selected") ? "\t*\t" : "\t\t") + Text(tab, "url") + "\t" + Text(tab, "title") + "\n";
        return text;
    }
    // An evaluated script's value, without the server's wrapping.
    const Json* value = &data;
    if (command.tool == "evaluate" && data.is_object())
        for (const char* key : { "value", "result" })
            if (const auto item = data.find(key); item != data.end()) { value = &*item; break; }
    auto text = value->is_string() ? value->get<std::string>() : value->dump(2);
    if (!text.empty() && text.back() != '\n') text += '\n';
    return text;
}

std::vector<Json> Watcher::Update(const Json& answer)
{
    std::vector<Json> events;
    auto tabs = Tabs(answer);
    if (fTabs) {
        const auto find = [](const std::vector<Json>& list, const std::string& id) {
            return std::find_if(list.begin(), list.end(), [&](const Json& tab) { return Text(tab, "id") == id; });
        };
        const auto add = [&](const char* event, const Json& tab) {
            events.push_back({ { "event", event }, { "tab", Text(tab, "id") }, { "url", Text(tab, "url") }, { "title", Text(tab, "title") } });
        };
        for (const auto& tab : *fTabs) if (find(tabs, Text(tab, "id")) == tabs.end()) add("closed", tab);
        for (const auto& tab : tabs) {
            const auto before = find(*fTabs, Text(tab, "id"));
            if (before == fTabs->end()) {
                add("opened", tab);
                if (Flag(tab, "selected")) add("selected", tab);
                continue;
            }
            const bool navigated = Text(*before, "url") != Text(tab, "url");
            if (navigated) add("navigated", tab);
            if (Text(*before, "title") != Text(tab, "title")) add("titled", tab);
            if (!Flag(tab, "loading") && (Flag(*before, "loading") || navigated)) add("loaded", tab);
            if (Flag(tab, "selected") && !Flag(*before, "selected")) add("selected", tab);
        }
    }
    fTabs = std::move(tabs);
    return events;
}

std::optional<bool> Reached(const Command& command, const Json& answer)
{
    const auto tabs = Tabs(answer);
    const Json* found = nullptr;
    for (const auto& tab : tabs)
        if (command.tab.empty() ? Flag(tab, "selected") : Text(tab, "id") == command.tab) { found = &tab; break; }
    // Without a name: the active window's selected tab, where it is said.
    if (command.tab.empty())
        for (const auto& window : Windows(answer))
            if (Flag(window, "active"))
                for (const auto& tab : tabs)
                    if (Flag(tab, "selected") && Text(tab, "id").starts_with(Text(window, "id") + ".")) found = &tab;
    if (!found) return std::nullopt;
    return !Flag(*found, "loading") && Text(*found, "url").find(command.url) != std::string::npos && Text(*found, "title").find(command.title) != std::string::npos;
}

} // namespace summit::cli
