#pragma once
// What a screen reader sees of a view that draws its own items (the tab strip,
// the bookmarks bar, the downloads list): one node an item, with its name,
// state and place (#1049). Built on air/OS's private Accessible.h; nothing
// where the system has none.
#include <Rect.h>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class BView;
namespace summit {
enum class AccessRole { Tab, Button, ToggleButton, MenuButton, ListItem, Link, TextField };
struct AccessItem {
    // Names the item for as long as the view shows it.
    std::string key;
    AccessRole role = AccessRole::Button;
    std::string name, description, value;
    // On the screen; invalid when it is scrolled out of sight.
    BRect frame;
    bool selected = false, focused = false, disabled = false;
    // Opens and closes (a group's label), and whether it is open.
    bool expandable = false, expanded = false;
    // Has a menu of its own (the secondary mouse button's).
    bool menu = false;
};
enum class AccessAction { Press, Focus, ShowMenu };
// The view: asked with its window locked.
class ItemSource {
public:
    virtual ~ItemSource() = default;
    virtual std::vector<AccessItem> AccessItems() = 0;
    virtual bool AccessAct(const std::string& key, AccessAction action) = 0;
};
class ItemAccess {
public:
    enum class List { Tabs, ToolBar, List };
    ItemAccess(BView& view, ItemSource& source, List list, const char* name);
    ~ItemAccess();
    // In the view's AttachedToWindow and DetachedFromWindow.
    void Attached();
    void Detached();
    // The items, or what they say, changed.
    void Changed();
    // The keyboard is on this item now.
    void Focused(const std::string& key);
private:
    struct Tree;
    std::unique_ptr<Tree> fTree;
};
}
