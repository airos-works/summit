#include "ItemAccess.h"
#include "core/BuildTarget.h"
#include <OS.h>
#include <View.h>
#include <algorithm>
#if SUMMIT_AIROS && __has_include(<private/interface/Accessible.h>)
#include <private/interface/Accessible.h>
#define SUMMIT_HAVE_ACCESSIBLE 1
#endif

namespace summit {
#if SUMMIT_HAVE_ACCESSIBLE
struct ItemAccess::Tree {
    struct Node final : BAccessible {
        Node(Tree& owner, AccessItem shown) : tree(owner), item(std::move(shown)) { }
        accessible_role Role() const override
        {
            switch (item.role) {
            case AccessRole::Tab: return B_ACCESSIBLE_ROLE_TAB;
            case AccessRole::ToggleButton: return B_ACCESSIBLE_ROLE_TOGGLE_BUTTON;
            case AccessRole::MenuButton: return B_ACCESSIBLE_ROLE_POP_UP_BUTTON;
            case AccessRole::ListItem: return B_ACCESSIBLE_ROLE_LIST_ITEM;
            case AccessRole::Link: return B_ACCESSIBLE_ROLE_LINK;
            case AccessRole::TextField: return B_ACCESSIBLE_ROLE_TEXT_FIELD;
            case AccessRole::Button: break;
            }
            return B_ACCESSIBLE_ROLE_BUTTON;
        }
        BString Name() const override { return item.name.c_str(); }
        BString Description() const override { return item.description.c_str(); }
        BString Value() const override { return item.value.c_str(); }
        uint64 States() const override
        {
            uint64 states = B_ACCESSIBLE_STATE_FOCUSABLE;
            if (item.role == AccessRole::Tab || item.role == AccessRole::ListItem) states |= B_ACCESSIBLE_STATE_SELECTABLE;
            if (item.selected) states |= item.role == AccessRole::ToggleButton ? B_ACCESSIBLE_STATE_PRESSED : B_ACCESSIBLE_STATE_SELECTED;
            if (item.focused) states |= B_ACCESSIBLE_STATE_FOCUSED;
            if (item.disabled) states |= B_ACCESSIBLE_STATE_DISABLED;
            if (item.expandable) states |= B_ACCESSIBLE_STATE_EXPANDABLE;
            if (item.expanded) states |= B_ACCESSIBLE_STATE_EXPANDED;
            if (item.role == AccessRole::MenuButton) states |= B_ACCESSIBLE_STATE_HAS_POPUP;
            if (item.role == AccessRole::TextField) states |= B_ACCESSIBLE_STATE_EDITABLE;
            if (!item.frame.IsValid()) states |= B_ACCESSIBLE_STATE_OFFSCREEN;
            return states;
        }
        BRect Frame() const override { return item.frame; }
        BAccessible* Parent() const override { return &tree.root; }
        uint32 Actions() const override
        {
            return B_ACCESSIBLE_ACTION_PRESS | B_ACCESSIBLE_ACTION_FOCUS | (item.menu ? B_ACCESSIBLE_ACTION_SHOW_MENU : 0)
                | (item.expandable ? item.expanded ? B_ACCESSIBLE_ACTION_COLLAPSE : B_ACCESSIBLE_ACTION_EXPAND : 0);
        }
        status_t PerformAction(accessible_action action) override
        {
            if (!(Actions() & action)) return B_NOT_SUPPORTED;
            const auto what = action == B_ACCESSIBLE_ACTION_FOCUS ? AccessAction::Focus
                : action == B_ACCESSIBLE_ACTION_SHOW_MENU ? AccessAction::ShowMenu : AccessAction::Press;
            // (The action may take the node away.)
            const std::string key = item.key;
            return tree.source.AccessAct(key, what) ? B_OK : B_ERROR;
        }
        Tree& tree;
        AccessItem item;
    };
    struct Root final : BAccessible {
        explicit Root(Tree& owner) : tree(owner) { }
        accessible_role Role() const override
        {
            return tree.list == List::Tabs ? B_ACCESSIBLE_ROLE_TAB_LIST : tree.list == List::ToolBar ? B_ACCESSIBLE_ROLE_TOOL_BAR
                : B_ACCESSIBLE_ROLE_LIST;
        }
        BString Name() const override { return tree.name; }
        uint64 States() const override
        {
            return B_ACCESSIBLE_STATE_FOCUSABLE | (tree.view.IsFocus() ? B_ACCESSIBLE_STATE_FOCUSED : 0);
        }
        BRect Frame() const override { return tree.view.ConvertToScreen(tree.view.Bounds()); }
        int32 CountChildren() const override { tree.Update(); return int32(tree.nodes.size()); }
        BAccessible* ChildAt(int32 index) const override
        {
            return index >= 0 && size_t(index) < tree.nodes.size() ? tree.nodes[index].get() : nullptr;
        }
        Tree& tree;
    };

    Tree(BView& of, ItemSource& from, List kind, const char* title) : view(of), source(from), list(kind), name(title), root(*this) { }
    // The nodes follow the items; one that stays keeps its node, so that its
    // ID stays too.
    void Update()
    {
        if (system_time() - updated < 50000) return;
        auto items = source.AccessItems();
        std::vector<std::unique_ptr<Node>> now;
        for (auto& item : items) {
            const auto known = std::find_if(nodes.begin(), nodes.end(), [&](const auto& node) { return node && node->item.key == item.key; });
            if (known == nodes.end()) now.push_back(std::make_unique<Node>(*this, std::move(item)));
            else {
                (*known)->item = std::move(item);
                now.push_back(std::move(*known));
            }
        }
        nodes = std::move(now);
        updated = system_time();
    }
    BView& view;
    ItemSource& source;
    List list;
    BString name;
    bigtime_t updated = -1000000;
    std::vector<std::unique_ptr<Node>> nodes;
    Root root;
};
ItemAccess::ItemAccess(BView& view, ItemSource& source, List list, const char* name)
    : fTree(std::make_unique<Tree>(view, source, list, name)) { }
ItemAccess::~ItemAccess() = default;
void ItemAccess::Attached() { BAccessible::Attach(&fTree->view, &fTree->root); }
void ItemAccess::Detached()
{
    BAccessible::Detach(&fTree->view);
    fTree->nodes.clear();
    fTree->updated = -1000000;
}
void ItemAccess::Changed()
{
    if (!BAccessible::IsEnabled()) return;
    fTree->updated = -1000000;
    fTree->root.NotifyEvent(B_ACCESSIBLE_EVENT_CHILDREN_CHANGED);
}
void ItemAccess::Focused(const std::string& key)
{
    if (!BAccessible::IsEnabled()) return;
    fTree->updated = -1000000;
    fTree->Update();
    for (const auto& node : fTree->nodes)
        if (node->item.key == key) node->NotifyEvent(B_ACCESSIBLE_EVENT_FOCUS_CHANGED);
}
#else
struct ItemAccess::Tree { };
ItemAccess::ItemAccess(BView&, ItemSource&, List, const char*) { }
ItemAccess::~ItemAccess() = default;
void ItemAccess::Attached() { }
void ItemAccess::Detached() { }
void ItemAccess::Changed() { }
void ItemAccess::Focused(const std::string&) { }
#endif
}
