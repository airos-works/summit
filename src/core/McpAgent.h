#pragma once
// Agent browsing over MCP (#648, after Ardia's `ardia browse`): a page's
// interactive elements as short lines with role, accessible name, state and
// a ref ("- button \"Save\" [ref=e30]"), and actions on an element named by
// ref, role and name, visible text or field label. The scripts run in
// Summit's own isolated world of the tab (BWebKitView::
// EvaluateJavaScriptIsolated with keepWorld; WebKitGTK's script world on
// Linux): pages cannot see them or change the built-ins they use. Refs live
// in that world, so they last for one document and go stale on navigation.
#include <nlohmann/json.hpp>
#include <string>

namespace summit::mcp {
// Returns the snapshot as text (the script's result is a string).
// limit: most elements listed; the rest are counted.
std::string SnapshotScript(int limit = 400);
// The element named by target ({"ref"} or {"role", "name"} or {"text"} or
// {"label"}) and, by action: "locate" (scrolled into view; its centre in
// CSS pixels and the viewport's size, for a real click), "click",
// "focus" (with "clear": its text selected), "type" ("text"; "submit"
// presses Enter's form submission after), "select" ("value": an option's
// value or label). Returns JSON text: {"ok": true, ...} or {"error": "..."}.
std::string ActScript(const nlohmann::json& target, const std::string& action, const nlohmann::json& options = nlohmann::json::object());
// Whether the arguments name an element (ref, role, text or label).
bool HasTarget(const nlohmann::json& arguments);
nlohmann::json Target(const nlohmann::json& arguments);

// How click clicks, from its arguments: "button" (left, middle, right),
// "count" (1 to 3) and "modifiers" ("Ctrl+Shift").
struct ClickKind {
    enum Button { Left, Middle, Right };
    Button button = Left;
    int count = 1;
    bool control = false, shift = false, alt = false, meta = false;
    // An element's own click(), used where no real input reaches it, is this
    // one only.
    bool Plain() const { return button == Left && count == 1 && !control && !shift && !alt && !meta; }
};
// error: which value is unknown (then the answer is a plain click).
ClickKind ClickFrom(const nlohmann::json& arguments, std::string& error);
}
