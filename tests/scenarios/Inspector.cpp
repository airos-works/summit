// Drive Summit's inspector with a small Web Inspector Protocol document.
// Commands may return late, including after a different node is selected.
#include "Scenario.h"
#include "core/DevToolsElements.h"
#include <algorithm>
#include <nlohmann/json.hpp>

namespace {
using namespace summit::devtools;
using nlohmann::json;

json Element(int id, const std::string& name, json children = json::array())
{
    return {{"nodeId", id}, {"nodeType", 1}, {"nodeName", name}, {"localName", name},
        {"attributes", json::array()}, {"childNodeCount", children.size()}, {"children", children}};
}

struct Page {
    DOMModel dom;
    using Command = DOMModel::Command;

    void Reply(uint64_t tag, const json& result)
    {
        dom.Answered(tag, json{{"id", 1}, {"result", result}}.dump());
    }
    void Event(const std::string& method, const json& params)
    {
        dom.Event(json{{"method", method}, {"params", params}}.dump());
    }
    static Command Find(const std::vector<Command>& commands, const std::string& name)
    {
        for (const auto& command : commands) if (command.method == name) return command;
        throw std::runtime_error("Expected inspector command " + name);
    }
    uint64_t Take(const std::string& name) { return Find(dom.TakeCommands(), name).tag; }

    Page()
    {
        dom.Enable();
        const auto initial = dom.TakeCommands();
        Reply(Find(initial, "CSS.getSupportedCSSProperties").tag,
            {{"cssProperties", json::array({{{"name", "color"}, {"inherited", true}}, {{"name", "display"}}})}});
        const json text = {{"nodeId", 5}, {"nodeType", 3}, {"nodeName", "#text"}, {"nodeValue", "Buy"}};
        auto button = Element(4, "button", json::array({text}));
        button["attributes"] = {"id", "buy", "class", "highlight"};
        auto body = Element(3, "body", json::array({button, Element(6, "img")}));
        auto root = Element(1, "#document", json::array({Element(2, "html", json::array({body}))}));
        root["nodeType"] = 9;
        Reply(Find(initial, "DOM.getDocument").tag, {{"root", root}});
        REQUIRE(dom.Loaded() && dom.Find(3) && dom.Find(4) && dom.Find(5));
        dom.Select(4);
        dom.TakeCommands();
        dom.TakeChanges();
    }

    void Search()
    {
        dom.Search("item");
        Reply(Take("DOM.performSearch"), {{"searchId", "items"}, {"resultCount", 3}});
        Reply(Take("DOM.getSearchResults"), {{"nodeIds", {4, 99, 6}}});
    }
};

SCENARIO(inspector_read_text_update)
{
    Page page;
    page.Event("DOM.characterDataModified", {{"nodeId", 5}, {"characterData", "Sold"}});
    std::string text;
    REQUIRE(page.dom.InlineText(4, &text) && text == "Sold");
    REQUIRE(page.dom.TakeChanges().nodes && !page.dom.HasChanges());
}

SCENARIO(inspector_attribute_lifecycle)
{
    Page page;
    page.Event("DOM.attributeModified", {{"nodeId", 4}, {"name", "title"}, {"value", "First"}});
    page.Event("DOM.attributeModified", {{"nodeId", 4}, {"name", "title"}, {"value", "Second"}});
    REQUIRE(page.dom.Find(4)->attributes.size() == 3);
    REQUIRE(page.dom.AttributesText(4).find("Second") != std::string::npos);
    page.Event("DOM.attributeRemoved", {{"nodeId", 4}, {"name", "title"}});
    REQUIRE(!page.dom.Find(4)->FindAttribute("title"));
}

SCENARIO(inspector_inline_style_refresh)
{
    Page page;
    page.Event("DOM.inlineStyleInvalidated", {{"nodeIds", {999, 4}}});
    const auto commands = page.dom.TakeCommands();
    REQUIRE(commands.size() == 1);
    page.Reply(Page::Find(commands, "DOM.getAttributes").tag, {{"attributes", {"style", "color:red"}}});
    REQUIRE(!page.dom.Find(4)->FindAttribute("id") && page.dom.Find(4)->FindAttribute("style"));
}

SCENARIO(inspector_insert_between_siblings)
{
    Page page;
    page.Event("DOM.childNodeInserted", {{"parentNodeId", 3}, {"previousNodeId", 4}, {"node", Element(7, "label")}});
    REQUIRE(page.dom.ShownChildren(3) == std::vector<int>{4, 7, 6});
    REQUIRE(page.dom.TakeChanges().tree && page.dom.Find(7)->parent == 3);
}

SCENARIO(inspector_remove_subtree)
{
    Page page;
    page.Event("DOM.childNodeRemoved", {{"parentNodeId", 3}, {"nodeId", 4}});
    REQUIRE(!page.dom.Find(4) && !page.dom.Find(5));
    REQUIRE(page.dom.ShownChildren(3) == std::vector<int>{6});
    REQUIRE(page.dom.Selected() != 4);
}

SCENARIO(inspector_child_count_refresh)
{
    Page page;
    page.dom.SetExpanded(3, true);
    page.Event("DOM.childNodeCountUpdated", {{"nodeId", 3}, {"childNodeCount", 7}});
    REQUIRE(!page.dom.Find(5) && !page.dom.Find(3)->childrenKnown);
    auto request = Page::Find(page.dom.TakeCommands(), "DOM.requestChildNodes");
    REQUIRE(json::parse(request.parameters).at("nodeId") == 3);
}

SCENARIO(inspector_shadow_attach_detach)
{
    Page page;
    json root = {{"nodeId", 8}, {"nodeType", 11}, {"nodeName", "#document-fragment"}, {"shadowRootType", "open"}};
    page.Event("DOM.shadowRootPushed", {{"hostId", 4}, {"root", root}});
    REQUIRE(page.dom.Find(4)->shadowRoots == std::vector<int>{8});
    page.Event("DOM.shadowRootPopped", {{"hostId", 4}, {"rootId", 8}});
    REQUIRE(page.dom.Find(4)->shadowRoots.empty() && !page.dom.Find(8));
}

SCENARIO(inspector_pseudo_order)
{
    Page page;
    for (const auto& [id, name] : std::map<int, std::string>{{7, "after"}, {8, "before"}}) {
        auto node = Element(id, "pseudo");
        node["pseudoType"] = name;
        page.Event("DOM.pseudoElementAdded", {{"parentId", 4}, {"pseudoElement", node}});
    }
    REQUIRE(page.dom.ShownChildren(4) == std::vector<int>{8, 5, 7});
    page.Event("DOM.pseudoElementRemoved", {{"pseudoElementId", 7}});
    REQUIRE(!page.dom.Find(7) && page.dom.Find(4)->pseudoElements.size() == 1);
}

SCENARIO(inspector_ignore_unknown_node)
{
    Page page;
    const auto count = page.dom.NodeCount();
    page.Event("DOM.shadowRootPushed", {{"hostId", 999}, {"root", Element(8, "span")}});
    page.Event("DOM.attributeRemoved", {{"nodeId", 999}, {"name", "class"}});
    REQUIRE(!page.dom.HasChanges() && page.dom.NodeCount() == count);
}

SCENARIO(inspector_drop_inside)
{
    Page page;
    int parent = 0, before = 0;
    REQUIRE(page.dom.DropTarget({4, 2, true}, -1, &parent, &before));
    REQUIRE(parent == 4 && before == 0);
    REQUIRE(!page.dom.DropTarget({6, 2, false}, 0, &parent, &before));
}

SCENARIO(inspector_drop_after)
{
    Page page;
    int parent = 0, before = 0;
    REQUIRE(page.dom.DropTarget({4, 2, false}, 1, &parent, &before));
    REQUIRE(parent == 3 && before == 6);
    REQUIRE(!page.dom.Move(3, 4, 0));
}

SCENARIO(inspector_edit_text_escape)
{
    Page page;
    const std::string text = "Blue \"bird\"\nNext";
    page.dom.SetNodeText(5, text);
    const auto commands = page.dom.TakeCommands();
    REQUIRE(json::parse(Page::Find(commands, "DOM.setNodeValue").parameters).at("value") == text);
    REQUIRE(commands.back().method == "DOM.markUndoableState");
}

SCENARIO(inspector_tag_rename)
{
    Page page;
    page.dom.SetTagName(4, "button");
    REQUIRE(page.dom.TakeCommands().empty());
    page.dom.SetTagName(4, "  label  ");
    auto rename = Page::Find(page.dom.TakeCommands(), "DOM.setNodeName");
    REQUIRE(json::parse(rename.parameters).at("name") == "label");
    page.Reply(rename.tag, {{"nodeId", 6}});
    REQUIRE(page.dom.Selected() == 6);
}

SCENARIO(inspector_edit_rejected)
{
    Page page;
    page.dom.AddAttributes(5, "title='text'");
    REQUIRE(page.dom.TakeCommands().empty());
    page.dom.AddAttributes(4, "title='offer'");
    page.dom.Failed(page.Take("DOM.setAttributesAsText"), "Node is gone");
    REQUIRE(page.dom.TakeChanges().notice == "Node is gone");
    REQUIRE(!page.dom.Find(4)->FindAttribute("title"));
}

SCENARIO(inspector_copy_after_selection)
{
    Page page;
    page.dom.RequestOuterHTML(4, 17);
    const auto tag = page.Take("DOM.getOuterHTML");
    page.dom.Select(6);
    page.Reply(tag, {{"outerHTML", "<button>Buy</button>"}});
    const auto& result = page.dom.OuterHTML();
    REQUIRE(result.node == 4 && result.purpose == 17 && result.html == "<button>Buy</button>");
    REQUIRE(page.dom.Selected() == 6 && page.dom.TakeChanges().outerHTML);
}

SCENARIO(inspector_outer_html_failure)
{
    Page page;
    page.dom.RequestOuterHTML(6, 3);
    page.dom.Failed(page.Take("DOM.getOuterHTML"), "Detached");
    REQUIRE(page.dom.OuterHTML().error == "Detached" && page.dom.OuterHTML().html.empty());
}

SCENARIO(inspector_pick_node)
{
    Page page;
    page.dom.SetPicking(true);
    page.Event("DOM.inspect", {{"nodeId", 6}});
    REQUIRE(!page.dom.Picking() && page.dom.Selected() == 6);
    REQUIRE(page.dom.TakeChanges().picked);
}

SCENARIO(inspector_pick_empty_space)
{
    Page page;
    page.dom.InspectAt(15, 10);
    page.Reply(page.Take("Runtime.evaluate"), {{"result", {{"subtype", "null"}}}});
    REQUIRE(page.dom.Selected() == 4 && !page.dom.TakeChanges().notice.empty());
}

SCENARIO(inspector_resolve_pick)
{
    Page page;
    page.dom.InspectAt(40, 20);
    page.Reply(page.Take("Runtime.evaluate"), {{"result", {{"subtype", "node"}, {"objectId", "item"}}}});
    const auto commands = page.dom.TakeCommands();
    REQUIRE(commands.back().method == "Runtime.releaseObjectGroup");
    page.Reply(Page::Find(commands, "DOM.requestNode").tag, {{"nodeId", 6}});
    REQUIRE(page.dom.Selected() == 6 && page.dom.TakeChanges().picked);
}

SCENARIO(inspector_search_ignores_missing_results)
{
    Page page;
    page.Search();
    REQUIRE(!page.dom.Searching() && page.dom.SearchCount() == 2);
    page.dom.SearchStep(1);
    REQUIRE(page.dom.SearchIndex() == 1 && page.dom.Selected() == 6);
}

SCENARIO(inspector_search_wrap)
{
    Page page;
    page.Search();
    page.dom.SearchStep(-1);
    REQUIRE(page.dom.Selected() == 6);
    page.dom.SearchStep(1);
    REQUIRE(page.dom.Selected() == 4);
}

SCENARIO(inspector_search_superseded)
{
    Page page;
    page.dom.Search("old");
    auto stale = page.Take("DOM.performSearch");
    page.dom.Search("new");
    auto current = page.Take("DOM.performSearch");
    page.Reply(stale, {{"searchId", "old-id"}, {"resultCount", 2}});
    auto discard = Page::Find(page.dom.TakeCommands(), "DOM.discardSearchResults");
    REQUIRE(json::parse(discard.parameters).at("searchId") == "old-id" && page.dom.Searching());
    page.Reply(current, {{"searchId", "new-id"}, {"resultCount", 0}});
    REQUIRE(!page.dom.Searching() && page.dom.SearchCount() == 0);
}

SCENARIO(inspector_search_failure)
{
    Page page;
    page.dom.Search("item");
    page.dom.Failed(page.Take("DOM.performSearch"), "No document");
    REQUIRE(!page.dom.Searching() && page.dom.SearchCount() == 0);
    REQUIRE(page.dom.TakeChanges().notice == "No document");
}

SCENARIO(inspector_accessibility_summary)
{
    Page page;
    page.dom.RequestAccessibility();
    page.Reply(page.Take("DOM.getAccessibilityPropertiesForNode"),
        {{"properties", {{"checked", false}, {"label", "Buy"}, {"role", "button"}, {"controls", {5, 6}}}}});
    const auto& info = page.dom.Accessibility();
    REQUIRE(info.node == 4 && info.properties.size() == 4);
    REQUIRE(info.properties[0].first == "role" && info.properties[1].second == "Buy");
    REQUIRE(info.properties[2].second == "false" && info.properties[3].second == "2 nodes");
}

SCENARIO(inspector_late_accessibility)
{
    Page page;
    page.dom.RequestAccessibility();
    const auto tag = page.Take("DOM.getAccessibilityPropertiesForNode");
    page.dom.Select(6);
    page.dom.RequestAccessibility();
    page.Reply(tag, {{"properties", {{"label", "Stale"}}}});
    REQUIRE(page.dom.Accessibility().node == 6 && page.dom.Accessibility().properties.empty());
}

SCENARIO(inspector_listener_owner)
{
    Page page;
    page.dom.RequestListeners();
    page.Reply(page.Take("DOM.getEventListenersForNode"), {{"listeners", json::array({
        {{"type", "click"}, {"nodeId", 4}, {"useCapture", true}, {"once", true}},
        {{"type", "scroll"}, {"onWindow", true}, {"passive", true}}})}});
    const auto& list = page.dom.Listeners().listeners;
    REQUIRE(list.size() == 2);
    REQUIRE(list[0].own && list[0].capture && list[0].once);
    REQUIRE(!list[1].own && list[1].node == "window" && list[1].passive);
}

SCENARIO(inspector_listener_location)
{
    Page page;
    page.dom.RequestListeners();
    const json handler = {{"type", "input"}, {"nodeId", 42}, {"location", {{"scriptId", "app"}, {"lineNumber", 0}}}};
    page.Reply(page.Take("DOM.getEventListenersForNode"), {{"listeners", json::array({handler})}});
    const auto& listener = page.dom.Listeners().listeners.at(0);
    REQUIRE(listener.location == "script app, line 1" && listener.handler == "(anonymous)");
    REQUIRE(listener.node == "node 42");
}

SCENARIO(inspector_new_rule_sheet)
{
    Page page;
    page.dom.AddRule("  .card ");
    page.Reply(page.Take("Page.getResourceTree"), {{"frameTree", {{"frame", {{"id", "main"}}}}}});
    const auto sheet = Page::Find(page.dom.TakeCommands(), "CSS.createStyleSheet");
    REQUIRE(json::parse(sheet.parameters).at("frameId") == "main");
    page.Reply(sheet.tag, {{"styleSheetId", "custom"}});
    const auto add = Page::Find(page.dom.TakeCommands(), "CSS.addRule");
    REQUIRE(json::parse(add.parameters).at("selector") == ".card");
    page.dom.AddRule(".second");
    REQUIRE(json::parse(Page::Find(page.dom.TakeCommands(), "CSS.addRule").parameters).at("styleSheetId") == "custom");
}

SCENARIO(inspector_missing_frame)
{
    Page page;
    page.dom.AddRule(".row");
    page.Reply(page.Take("Page.getResourceTree"), json::object());
    REQUIRE(page.dom.TakeChanges().notice.find("no frame") != std::string::npos);
    REQUIRE(page.dom.TakeCommands().empty());
}

SCENARIO(inspector_stylesheet_failure)
{
    Page page;
    page.dom.AddRule(".note");
    page.Reply(page.Take("Page.getResourceTree"), {{"frameTree", {{"frame", {{"id", "frame"}}}}}});
    page.dom.Failed(page.Take("CSS.createStyleSheet"), "Page closed");
    REQUIRE(page.dom.TakeChanges().notice.ends_with("Page closed"));
}

SCENARIO(inspector_rule_editability)
{
    StyleBlock block;
    block.styleSheetId = "theme";
    block.ordinal = 0;
    REQUIRE(block.Editable() && !block.SelectorEditable());
    block.ruleOrdinal = 2;
    REQUIRE(block.SelectorEditable());
    block.kind = StyleBlock::Inline;
    REQUIRE(!block.SelectorEditable() && block.Editable());
}

SCENARIO(inspector_highlight_deduplicated)
{
    Page page;
    page.dom.Highlight(4);
    page.dom.Highlight(4);
    auto commands = page.dom.TakeCommands();
    REQUIRE(commands.size() == 1 && commands.front().method == "DOM.highlightNode");
    page.dom.HideHighlight();
    page.dom.HideHighlight();
    REQUIRE(page.dom.TakeCommands().size() == 1);
}

SCENARIO(inspector_navigation_discards_old_commands)
{
    Page page;
    page.dom.RequestOuterHTML(4, 1);
    const auto old = page.Take("DOM.getOuterHTML");
    page.dom.TargetChanged();
    page.Reply(old, {{"outerHTML", "Old page"}});
    REQUIRE(!page.dom.Loaded() && !page.dom.Find(4));
    REQUIRE(page.dom.OuterHTML().html.empty());
    page.Take("DOM.getDocument");
}
}
