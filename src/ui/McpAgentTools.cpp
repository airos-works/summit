// Agent browsing over MCP (#648, core/McpAgent.h, docs/mcp.md "Agent
// browsing"): snapshot, actions on elements by ref, role and name, text or
// label, select_option.
#if SUMMIT_MODERN_WEBKIT
#include "McpService.h"
#include "core/McpAgent.h"
#include "core/McpClients.h"

namespace summit {
using mcp::Schema;
using mcp::ToolError;
using mcp::ToolResult;

namespace {
const char* const kTab = "Tab as WINDOW.TAB (from tabs); default the front window's selected tab";

Json Ask(const McpTabRef& ref, Json request, bigtime_t timeout = 3000000)
{
    if (ref.tab) request["tab"] = ref.tab;
    return McpAsk(ref.window, request, timeout, ("Window " + std::to_string(ref.windowKey)).c_str());
}

Json Parsed(const std::string& text)
{
    Json value = Json::parse(text, nullptr, false);
    if (!value.is_object()) throw ToolError("the page's answer was not understood: " + mcp::Truncate(text, 200));
    if (value.contains("error")) throw ToolError(value["error"].get<std::string>());
    return value;
}

Schema TargetSchema(Schema schema)
{
    return schema.String("ref", "An element's ref from snapshot (e12)")
        .String("role", "Its role (button, link, textbox, checkbox, combobox...), with name")
        .String("name", "Its accessible name (with role, or alone)")
        .String("text", "Its visible text").String("label", "A field's label or placeholder");
}
}

std::string McpRunIsolated(const McpTabRef& ref, const std::string& script, bigtime_t timeout)
{
    const Json answer = Ask(ref, {{"action", "isolated"}, {"script", script}}, timeout);
    if (answer.contains("error")) throw ToolError(answer["error"].get<std::string>());
    return answer.value("result", std::string());
}

Json McpAgentAct(const Json& arguments, const std::string& action)
{
    McpTabRef ref = McpResolveTab(arguments);
    // type_text's text is what to type, not a target.
    Json targetArguments = arguments;
    if (action == "type") targetArguments.erase("text");
    const Json target = mcp::Target(targetArguments);
    const Json summary = McpAsk(ref.window, {{"action", "summary"}}, 2000000, "The window");
    // On the tab on screen, real input (the page sees trusted events); in a
    // background tab, the element's own click() and value with input events.
    const bool onScreen = !ref.tab || summary.value("selected", int64(-1)) == ref.tab;
    Json result;
    const std::string button = mcp::StringArgument(arguments, "button", "left");
    const int clicks = static_cast<int>(mcp::IntegerArgument(arguments, mcp::HasArgument(arguments, "clicks") ? "clicks" : "count", 1, 1, 3));
    const Json modifiers = arguments.value("modifiers", Json::array());
    // Only real input can do more than the element's own click().
    const bool plain = button == "left" && clicks == 1 && modifiers.empty();
    if (action == "click" && !onScreen && !plain)
        throw ToolError("the tab is not on screen: only a plain click works in it (tab_control selects it)");
    if (action == "click" && onScreen) {
        result = Parsed(McpRunIsolated(ref, mcp::ActScript(target, "locate")));
    }
    if (action == "click" && !plain && result.value("covered", false))
        throw ToolError("something covers the element: only a plain click reaches it");
    if (action == "click" && onScreen && !result.value("covered", false)) {
        // CSS pixels to the view's (page zoom and the display's scale).
        const Json geometry = Ask(ref, {{"action", "geometry"}});
        const double viewWidth = geometry.contains("view") ? geometry["view"].value("width", 0.0) : 0.0;
        const double cssWidth = result.value("viewportWidth", 0.0);
        const double scale = viewWidth > 0 && cssWidth > 0 ? viewWidth / cssWidth : 1.0;
        const Json clicked = Ask(ref, {{"action", "input"}, {"kind", "click"}, {"button", button}, {"clicks", clicks},
            {"modifiers", modifiers}, {"x", result.value("x", 0.0) * scale}, {"y", result.value("y", 0.0) * scale}});
        if (clicked.contains("error")) throw ToolError(clicked["error"].get<std::string>());
        result["method"] = "input";
    } else if (action == "type" && onScreen) {
        result = Parsed(McpRunIsolated(ref, mcp::ActScript(target, "focus", {{"clear", arguments.value("clear", false)}})));
        if (!result.value("editable", false)) throw ToolError(result.value("role", std::string("it")) + " takes no text");
        const Json typed = Ask(ref, {{"action", "input"}, {"kind", "text"}, {"text", mcp::StringArgument(arguments, "text")}});
        if (typed.contains("error")) throw ToolError(typed["error"].get<std::string>());
        if (mcp::BooleanArgument(arguments, "submit", false)) Ask(ref, {{"action", "input"}, {"kind", "key"}, {"key", "enter"}});
        result["method"] = "input";
    } else {
        // Background tabs, lists, and elements something covers.
        Json options = Json::object();
        if (action == "type") {
            options["text"] = mcp::StringArgument(arguments, "text");
            options["clear"] = mcp::BooleanArgument(arguments, "clear", false);
            options["submit"] = mcp::BooleanArgument(arguments, "submit", false);
        }
        if (action == "select") options["value"] = mcp::StringArgument(arguments, "value");
        result = Parsed(McpRunIsolated(ref, mcp::ActScript(target, action, options)));
    }
    result.erase("x");
    result.erase("y");
    result.erase("viewportWidth");
    result.erase("viewportHeight");
    result["tab"] = ref.id;
    return result;
}

void RegisterMcpAgentTools(mcp::Server& server, const std::shared_ptr<McpContext>&)
{
    server.Add({"snapshot",
        "The page's interactive elements and headings as short lines: role, accessible name, state and a ref "
        "(- button \"Save\" [ref=e30]). Act on them with click, type_text and select_option by ref (or by role and "
        "name, text or label). Refs last for one page: after a navigation take a new snapshot. Much smaller than "
        "dom or a screenshot. Runs in Summit's own isolated world: the page cannot see it.",
        Schema().String("tab", kTab).Integer("limit", "Most elements listed (default 400)"),
        [](const Json& arguments) {
            McpTabRef ref = McpResolveTab(arguments);
            const std::string text = McpRunIsolated(ref, mcp::SnapshotScript(static_cast<int>(
                mcp::IntegerArgument(arguments, "limit", 400, 1, 5000))));
            return ToolResult::Text(text + "\n(tab " + ref.id + ", " + std::to_string(text.size()) + " bytes)");
        }});
    server.Add({"select_option",
        "Chooses an option of a list (a select element) named by ref, role and name, or label: by the option's "
        "value or its text.",
        TargetSchema(Schema().String("tab", kTab)).String("value", "The option's value or text", true),
        [](const Json& arguments) {
            if (!mcp::HasTarget(arguments)) throw ToolError("name the list: ref, role and name, or label");
            return ToolResult::Data(McpAgentAct(arguments, "select"));
        }, false});
}
}
#endif
