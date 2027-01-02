#include "Browser.h"
#include "Bookmarks.h"
#include "GroupPanel.h"
#include "LiveFolders.h"
#include "MainThread.h"
#include <oleacc.h>
#include <uiautomation.h>
#include <atomic>

// What screen readers and other assistive tools see of the painted chrome
// (UI Automation), and the keyboard focus in it. The address field, the page
// and the dialogs are windows of their own and answer for themselves.
//
// uiautomationcore.dll is loaded only when a client asks for the window: it
// is not worth a start-up's time to anybody else.
namespace summit::win {
namespace {
struct Automation {
    LRESULT(WINAPI* returnProvider)(HWND, WPARAM, LPARAM, IRawElementProviderSimple*) = nullptr;
    HRESULT(WINAPI* hostProvider)(HWND, IRawElementProviderSimple**) = nullptr;
    HRESULT(WINAPI* raiseEvent)(IRawElementProviderSimple*, EVENTID) = nullptr;
    HRESULT(WINAPI* raiseStructure)(IRawElementProviderSimple*, StructureChangeType, int*, int) = nullptr;
    HRESULT(WINAPI* raiseProperty)(IRawElementProviderSimple*, PROPERTYID, VARIANT, VARIANT) = nullptr;
    HRESULT(WINAPI* raiseNotification)(IRawElementProviderSimple*, NotificationKind, NotificationProcessing, BSTR, BSTR) = nullptr;
    HRESULT(WINAPI* disconnect)(IRawElementProviderSimple*) = nullptr;
    bool load()
    {
        if (hostProvider) return true;
        auto library = LoadLibraryExW(L"uiautomationcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!library) return false;
        auto get = [&](auto& function, const char* name) { function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(GetProcAddress(library, name)); };
        get(returnProvider, "UiaReturnRawElementProvider");
        get(raiseEvent, "UiaRaiseAutomationEvent");
        get(raiseStructure, "UiaRaiseStructureChangedEvent");
        get(raiseProperty, "UiaRaiseAutomationPropertyChangedEvent");
        get(raiseNotification, "UiaRaiseNotificationEvent"); // Windows 10 1709
        get(hostProvider, "UiaHostProviderFromHwnd");
        return hostProvider && returnProvider;
    }
} automation;

Window* windowOf(HWND hwnd)
{
    return IsWindow(hwnd) ? reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA)) : nullptr;
}

// Everything is one class that looks the window's state up at each call:
// an element of a closed tab answers "not available".
class Node final : public IRawElementProviderSimple, public IRawElementProviderFragment, public IRawElementProviderFragmentRoot,
    public IInvokeProvider, public ISelectionProvider, public ISelectionItemProvider, public IExpandCollapseProvider {
public:
    enum Kind { Root, Strip, Item, Command, Message };
    Node(HWND hwnd, Kind kind, int64_t key = 0) : fWindow(hwnd), fKind(kind), fKey(key) { }

    IFACEMETHODIMP QueryInterface(REFIID id, void** out) override
    {
        *out = nullptr;
        const bool group = fKind == Item && fKey < 0, tab = fKind == Item && fKey > 0;
        if (id == __uuidof(IUnknown) || id == __uuidof(IRawElementProviderSimple)) *out = static_cast<IRawElementProviderSimple*>(this);
        else if (id == __uuidof(IRawElementProviderFragment)) *out = static_cast<IRawElementProviderFragment*>(this);
        else if (id == __uuidof(IRawElementProviderFragmentRoot) && fKind == Root) *out = static_cast<IRawElementProviderFragmentRoot*>(this);
        else if (id == __uuidof(IInvokeProvider) && fKind == Command) *out = static_cast<IInvokeProvider*>(this);
        else if (id == __uuidof(ISelectionProvider) && fKind == Strip) *out = static_cast<ISelectionProvider*>(this);
        else if (id == __uuidof(ISelectionItemProvider) && tab) *out = static_cast<ISelectionItemProvider*>(this);
        else if (id == __uuidof(IExpandCollapseProvider) && group) *out = static_cast<IExpandCollapseProvider*>(this);
        else return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return ULONG(InterlockedIncrement(&fCount)); }
    IFACEMETHODIMP_(ULONG) Release() override
    {
        const auto left = InterlockedDecrement(&fCount);
        if (!left) delete this;
        return ULONG(left);
    }

    // IRawElementProviderSimple
    IFACEMETHODIMP get_ProviderOptions(ProviderOptions* out) override
    {
        *out = ProviderOptions(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
        return S_OK;
    }
    IFACEMETHODIMP GetPatternProvider(PATTERNID pattern, IUnknown** out) override
    {
        *out = nullptr;
        if (!available()) return UIA_E_ELEMENTNOTAVAILABLE;
        IID wanted {};
        if (pattern == UIA_InvokePatternId) wanted = __uuidof(IInvokeProvider);
        else if (pattern == UIA_SelectionPatternId) wanted = __uuidof(ISelectionProvider);
        else if (pattern == UIA_SelectionItemPatternId) wanted = __uuidof(ISelectionItemProvider);
        else if (pattern == UIA_ExpandCollapsePatternId) wanted = __uuidof(IExpandCollapseProvider);
        else return S_OK;
        QueryInterface(wanted, reinterpret_cast<void**>(out));
        return S_OK;
    }
    IFACEMETHODIMP GetPropertyValue(PROPERTYID property, VARIANT* out) override
    {
        VariantInit(out);
        auto* window = windowOf(fWindow);
        if (!window || !available()) return UIA_E_ELEMENTNOTAVAILABLE;
        auto text = [out](const std::wstring& value) { out->vt = VT_BSTR; out->bstrVal = SysAllocStringLen(value.data(), UINT(value.size())); };
        auto number = [out](int value) { out->vt = VT_I4; out->lVal = value; };
        auto flag = [out](bool value) { out->vt = VT_BOOL; out->boolVal = value ? VARIANT_TRUE : VARIANT_FALSE; };
        switch (property) {
        case UIA_ControlTypePropertyId:
            if (fKind == Strip) number(UIA_TabControlTypeId);
            else if (fKind == Item) number(fKey > 0 ? UIA_TabItemControlTypeId : UIA_GroupControlTypeId);
            else if (fKind == Command) number(UIA_ButtonControlTypeId);
            else if (fKind == Message) number(UIA_TextControlTypeId);
            break;
        case UIA_NamePropertyId:
            // The window's own provider names the root.
            if (fKind != Root) text(name(*window));
            break;
        case UIA_AutomationIdPropertyId:
            if (fKind == Strip) text(L"Tabs");
            else if (fKind == Command) text(L"Command" + std::to_wstring(fKey));
            break;
        case UIA_AcceleratorKeyPropertyId:
            if (const auto* button = this->button(*window)) {
                const std::wstring help = button->help;
                const auto at = help.rfind(L" (");
                if (at != help.npos && help.ends_with(L')')) text(help.substr(at + 2, help.size() - at - 3));
            }
            break;
        case UIA_HelpTextPropertyId:
            if (fKind == Item && fKey > 0) text(wide(window->listed(fKey).url));
            else if (fKind == Command && (fKey == Back || fKey == Forward)) text(L"The menu key lists the pages.");
            break;
        case UIA_IsEnabledPropertyId: {
            const auto* button = this->button(*window);
            flag(!button || button->enabled);
            break;
        }
        case UIA_IsKeyboardFocusablePropertyId: flag(fKind == Item || fKind == Command); break;
        case UIA_HasKeyboardFocusPropertyId: flag(focused(*window)); break;
        case UIA_IsControlElementPropertyId: case UIA_IsContentElementPropertyId: flag(true); break;
        case UIA_IsOffscreenPropertyId: {
            const auto area = this->area(*window);
            // The bars are out of the window while the page is scrolled (#732).
            flag(fKind != Root && (IsRectEmpty(&area) || area.bottom <= 0));
            break;
        }
        case UIA_OrientationPropertyId:
            if (fKind == Strip) number(window->vertical() ? OrientationType_Vertical : OrientationType_Horizontal);
            break;
        case UIA_PositionInSetPropertyId: case UIA_SizeOfSetPropertyId:
            if (fKind == Item && fKey > 0) {
                const auto shown = tabKeys(*window);
                const auto at = std::ranges::find(shown, fKey);
                if (at != shown.end()) number(property == UIA_SizeOfSetPropertyId ? int(shown.size()) : int(at - shown.begin()) + 1);
            }
            break;
        case UIA_LevelPropertyId:
            // Tabs and groups inside groups.
            if (fKind == Item && window->vertical())
                for (const auto& item : window->stripItems) if (item.key == fKey) number(item.depth + 1);
            break;
        case UIA_LiveSettingPropertyId:
            if (fKind == Message) number(Polite);
            break;
        }
        return S_OK;
    }
    IFACEMETHODIMP get_HostRawElementProvider(IRawElementProviderSimple** out) override
    {
        *out = nullptr;
        return fKind == Root ? automation.hostProvider(fWindow, out) : S_OK;
    }

    // IRawElementProviderFragment
    IFACEMETHODIMP Navigate(NavigateDirection direction, IRawElementProviderFragment** out) override
    {
        *out = nullptr;
        auto* window = windowOf(fWindow);
        if (!window || !available()) return UIA_E_ELEMENTNOTAVAILABLE;
        if (direction == NavigateDirection_Parent) {
            if (fKind == Item) *out = new Node(fWindow, Strip);
            else if (fKind != Root) *out = new Node(fWindow, Root);
            return S_OK;
        }
        const bool down = direction == NavigateDirection_FirstChild || direction == NavigateDirection_LastChild;
        if (down && fKind != Root && fKind != Strip) return S_OK;
        if (!down && fKind == Root) return S_OK;
        const auto parent = down ? fKind : fKind == Item ? Strip : Root;
        const auto list = children(*window, parent);
        if (list.empty()) return S_OK;
        std::pair<Kind, int64_t> chosen;
        if (direction == NavigateDirection_FirstChild) chosen = list.front();
        else if (direction == NavigateDirection_LastChild) chosen = list.back();
        else {
            auto at = std::ranges::find(list, std::pair(fKind, fKey));
            if (at == list.end()) return S_OK;
            if (direction == NavigateDirection_NextSibling) {
                if (++at == list.end()) return S_OK;
            } else {
                if (at == list.begin()) return S_OK;
                --at;
            }
            chosen = *at;
        }
        *out = new Node(fWindow, chosen.first, chosen.second);
        return S_OK;
    }
    IFACEMETHODIMP GetRuntimeId(SAFEARRAY** out) override
    {
        *out = nullptr;
        if (fKind == Root) return S_OK;
        int id[] = { UiaAppendRuntimeId, int(fKind), int(fKey) };
        auto array = SafeArrayCreateVector(VT_I4, 0, 3);
        if (!array) return E_OUTOFMEMORY;
        for (LONG i = 0; i < 3; ++i) SafeArrayPutElement(array, &i, &id[i]);
        *out = array;
        return S_OK;
    }
    IFACEMETHODIMP get_BoundingRectangle(UiaRect* out) override
    {
        *out = {};
        auto* window = windowOf(fWindow);
        if (!window || !available()) return UIA_E_ELEMENTNOTAVAILABLE;
        if (fKind == Root) return S_OK;
        auto rect = area(*window);
        if (IsRectEmpty(&rect)) return S_OK;
        MapWindowPoints(fWindow, nullptr, reinterpret_cast<POINT*>(&rect), 2);
        *out = { double(rect.left), double(rect.top), double(rect.right - rect.left), double(rect.bottom - rect.top) };
        return S_OK;
    }
    IFACEMETHODIMP GetEmbeddedFragmentRoots(SAFEARRAY** out) override { *out = nullptr; return S_OK; }
    IFACEMETHODIMP SetFocus() override
    {
        auto* window = windowOf(fWindow);
        if (!window || !available()) return UIA_E_ELEMENTNOTAVAILABLE;
        if (fKind == Item || fKind == Command) window->focusChrome(fKind == Item, fKey);
        return S_OK;
    }
    IFACEMETHODIMP get_FragmentRoot(IRawElementProviderFragmentRoot** out) override
    {
        *out = new Node(fWindow, Root);
        return S_OK;
    }

    // IRawElementProviderFragmentRoot
    IFACEMETHODIMP ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** out) override
    {
        *out = nullptr;
        auto* window = windowOf(fWindow);
        if (!window) return UIA_E_ELEMENTNOTAVAILABLE;
        POINT point { LONG(x), LONG(y) };
        ScreenToClient(fWindow, &point);
        for (const auto& [kind, key] : children(*window, Root)) {
            const Node probe(fWindow, kind, key);
            const auto rect = probe.area(*window);
            if (!PtInRect(&rect, point)) continue;
            if (kind == Strip)
                if (const auto* item = window->stripHit(point)) {
                    *out = new Node(fWindow, Item, item->key);
                    return S_OK;
                }
            *out = new Node(fWindow, kind, key);
            return S_OK;
        }
        return S_OK;
    }
    IFACEMETHODIMP GetFocus(IRawElementProviderFragment** out) override
    {
        *out = nullptr;
        auto* window = windowOf(fWindow);
        if (window && window->focusKey) *out = new Node(fWindow, window->focusInStrip ? Item : Command, window->focusKey);
        return S_OK;
    }

    // Patterns. The action runs from the window's queue: it may open a menu
    // or a dialog, and the caller waits for this call.
    IFACEMETHODIMP Invoke() override
    {
        auto* window = windowOf(fWindow);
        if (!window || !available()) return UIA_E_ELEMENTNOTAVAILABLE;
        const auto* button = this->button(*window);
        if (!button || !button->enabled) return UIA_E_ELEMENTNOTENABLED;
        PostMessageW(fWindow, WM_COMMAND, window->commandOf(unsigned(fKey)), 0);
        return S_OK;
    }
    IFACEMETHODIMP GetSelection(SAFEARRAY** out) override
    {
        *out = SafeArrayCreateVector(VT_UNKNOWN, 0, 1);
        auto* window = windowOf(fWindow);
        if (!window || !window->tab()) return UIA_E_ELEMENTNOTAVAILABLE;
        auto* node = new Node(fWindow, Item, window->tab()->id);
        LONG index = 0;
        SafeArrayPutElement(*out, &index, static_cast<IRawElementProviderSimple*>(node));
        node->Release();
        return S_OK;
    }
    IFACEMETHODIMP get_CanSelectMultiple(BOOL* out) override { *out = FALSE; return S_OK; }
    IFACEMETHODIMP get_IsSelectionRequired(BOOL* out) override { *out = TRUE; return S_OK; }
    IFACEMETHODIMP Select() override
    {
        auto* window = windowOf(fWindow);
        if (!window || !available()) return UIA_E_ELEMENTNOTAVAILABLE;
        window->selectTab(fKey);
        return S_OK;
    }
    IFACEMETHODIMP AddToSelection() override { return UIA_E_INVALIDOPERATION; }
    IFACEMETHODIMP RemoveFromSelection() override { return UIA_E_INVALIDOPERATION; }
    IFACEMETHODIMP get_IsSelected(BOOL* out) override
    {
        auto* window = windowOf(fWindow);
        *out = window && window->tab() && window->tab()->id == fKey;
        return S_OK;
    }
    IFACEMETHODIMP get_SelectionContainer(IRawElementProviderSimple** out) override
    {
        *out = new Node(fWindow, Strip);
        return S_OK;
    }
    IFACEMETHODIMP Expand() override { return expand(true); }
    IFACEMETHODIMP Collapse() override { return expand(false); }
    IFACEMETHODIMP get_ExpandCollapseState(ExpandCollapseState* out) override
    {
        auto* window = windowOf(fWindow);
        const auto* group = window ? window->strip.FindGroup(-fKey) : nullptr;
        if (const auto* row = window ? window->pinRowAt(fKey) : nullptr; row && !window->pinPanel(fKey)) {
            *out = row->closed ? ExpandCollapseState_Collapsed : ExpandCollapseState_Expanded;
            return S_OK;
        }
        if (window && window->hasPanel(fKey)) {
            *out = window->panel && window->panel->item() == fKey ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed;
            return S_OK;
        }
        if (!group) return UIA_E_ELEMENTNOTAVAILABLE;
        *out = group->collapsed ? ExpandCollapseState_Collapsed : ExpandCollapseState_Expanded;
        return S_OK;
    }

private:
    ~Node() = default;
    friend struct std::default_delete<Node>;
    HRESULT expand(bool on)
    {
        auto* window = windowOf(fWindow);
        if (!window || !available()) return UIA_E_ELEMENTNOTAVAILABLE;
        if (const auto* row = window->pinRowAt(fKey); row && window->vertical() && row->space != kFavorites) window->closePinFolder(std::string(row->id), !on);
        else if (window->hasPanel(fKey)) {
            // A folder's tabs are in its panel. Not inside the client's call.
            onMain([hwnd = fWindow, key = fKey, on] {
                auto* window = windowOf(hwnd);
                if (window && on) window->openPanel(key, true);
                else if (window) window->closePanel();
            });
        } else window->collapse(-fKey, !on);
        return S_OK;
    }
    const Button* button(Window& window) const
    {
        if (fKind != Command) return nullptr;
        for (const auto& button : window.buttons) if (button.id == unsigned(fKey)) return &button;
        return nullptr;
    }
    static std::vector<int64_t> tabKeys(Window& window)
    {
        std::vector<int64_t> keys;
        for (const auto& item : window.stripItems) if (item.key > 0) keys.push_back(item.key);
        return keys;
    }
    static std::vector<std::pair<Kind, int64_t>> children(Window& window, Kind parent)
    {
        std::vector<std::pair<Kind, int64_t>> list;
        if (parent == Strip) {
            for (const auto& item : window.stripItems) list.push_back({ Item, item.key });
            return list;
        }
        if (!window.stripItems.empty()) list.push_back({ Strip, 0 });
        for (const auto& button : window.buttons) list.push_back({ Command, button.id });
        if (!IsRectEmpty(&window.noticeRect)) list.push_back({ Message, 1 });
        if (!IsRectEmpty(&window.toastRect)) list.push_back({ Message, 2 });
        if (window.tab() && window.tab()->failed) list.push_back({ Message, 3 });
        return list;
    }
    bool available() const
    {
        auto* window = windowOf(fWindow);
        if (!window || window->closing || !window->tab()) return false;
        if (fKind == Item && window->pinRowAt(fKey)) return true;
        if (fKind == Item) return fKey > 0 ? window->findTab(fKey) != nullptr : window->strip.FindGroup(-fKey) || window->strip.FindFolder(-fKey);
        if (fKind == Command) return button(*window) != nullptr;
        return true;
    }
    bool focused(Window& window) const
    {
        return window.focusKey == fKey && ::GetFocus() == fWindow && fKind == (window.focusInStrip ? Item : Command);
    }
    std::wstring name(Window& window) const
    {
        if (fKind == Strip) return L"Tabs";
        if (fKind == Message) return fKey == 1 ? window.notice() : fKey == 2 ? window.toast : window.tab()->failed ? window.tab()->failureText() : std::wstring();
        if (const auto* button = this->button(window)) {
            std::wstring help = button->help;
            if (button->id >= SpaceButton && button->id < MoreSpaces) return help;
            if (button->id >= BarEntry && button->id < BarEntryEnd) return help.substr(0, help.find(L'\n'));
            if (const auto at = help.rfind(L" ("); at != help.npos && help.ends_with(L')')) help.resize(at);
            return help;
        }
        if (fKind != Item) return {};
        if (const auto* row = window.pinRowAt(fKey)) {
            if (fKey == Window::morePins) return row->title + L", " + std::to_wstring(row->pages) + (row->pages == 1 ? L" tab" : L" tabs");
            auto text = row->folder ? wide(PinFolderSays(utf8(row->title), row->pages)) : row->title;
            text += row->space == kFavorites ? L", favorite" : row->folder ? L"" : L", pinned";
            if (const auto words = row->tab ? containerWords(*row->tab) : containerWords(row->container); !words.empty()) text += L", in the " + words;
            if (const auto* folder = window.app.placeOfPin(row->parent)) text += L", in the folder " + wide(PinLabel(folder->pin));
            if (row->folder) return row->unread ? text + L", something unread" : text;
            if (const auto* tab = row->tab) {
                if (window.leftPin(*tab)) text += L", at another page";
                if (window.app.profile.tabPreferences.unreadBadges)
                    if (const auto unread = ParseUnreadTitle(tab->record.title).count; unread) text += L", " + wide(UnreadBadgeText(unread)) + L" unread";
                if (tab->captureKinds()) text += L", capturing";
                else if (tab->muted) text += L", muted";
                else if (tab->audible) text += L", playing sound";
                if (window.tilingOf(tab->id)) text += L", in a split view";
            }
            return !row->tab || row->tab->unloaded() ? text + L", not loaded" : text;
        }
        if (fKey < 0) {
            const auto* group = window.strip.FindGroup(-fKey);
            const auto count = window.shownMembers(-fKey).size();
            const auto tabs = L", " + std::to_wstring(count) + (count == 1 ? L" tab" : L" tabs");
            if (!group) return window.folderName(-fKey) + (window.strip.FindFolder(-fKey)->title.empty() ? L"" : L" folder") + L" of pinned tabs" + tabs;
            auto text = (group->title.empty() ? std::wstring(L"Unnamed group") : wide(group->title) + L" group") + tabs;
            if (group->parent) text += L", in group " + window.groupName(group->parent);
            return text;
        }
        // The state a glance at the strip shows.
        auto* tab = window.findTab(fKey);
        const auto* entry = window.strip.Find(fKey);
        auto text = label(*tab);
        if (entry->pinned) {
            text += L", pinned";
            if (window.leftPin(*tab)) text += L", at another page";
            if (window.app.profile.tabPreferences.unreadBadges)
                if (const auto unread = ParseUnreadTitle(tab->record.title).count; unread) text += L", " + wide(UnreadBadgeText(unread)) + L" unread";
        }
        if (entry->group) text += L", in " + (window.strip.FullTitle(entry->group).empty() ? std::wstring(L"a group") : L"group " + window.groupName(entry->group));
        if (const auto words = containerWords(*tab); !words.empty()) text += L", in the " + words;
        if (tab->captureKinds()) text += L", capturing";
        else if (tab->muted) text += L", muted";
        else if (tab->audible) text += L", playing sound";
        if (window.tilingOf(tab->id)) text += L", in a split view";
        if (tab->unloaded()) text += L", not loaded";
        return text;
    }
    RECT area(Window& window) const
    {
        if (fKind == Strip) return window.stripRect;
        if (fKind == Message) return fKey == 1 ? window.noticeRect : fKey == 2 ? window.toastRect : window.failureRect;
        if (const auto* button = this->button(window)) return button->rect;
        RECT visible {};
        for (const auto& item : window.stripItems)
            if (fKind == Item && item.key == fKey) IntersectRect(&visible, &item.rect, &window.stripRect);
        return visible;
    }
    HWND fWindow;
    Kind fKind;
    int64_t fKey;
    LONG fCount = 1;
};

void raise(Node* node, EVENTID event)
{
    if (automation.raiseEvent) automation.raiseEvent(node, event);
    node->Release();
}
}

LRESULT Window::accessible(WPARAM w, LPARAM l)
{
    if (LONG(l) != UiaRootObjectId || closing || !automation.load()) return 0;
    auto* root = new Node(hwnd, Node::Root);
    const auto result = automation.returnProvider(hwnd, w, l, root);
    root->Release();
    if (!std::exchange(accessNamed, true)) {
        // The fields' cue banners go once something is typed.
        IAccPropServices* names = nullptr;
        if (SUCCEEDED(CoCreateInstance(__uuidof(CAccPropServices), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IAccPropServices), reinterpret_cast<void**>(&names)))) {
            static const GUID nameProperty = { 0x608d3df8, 0x8128, 0x4aa7, { 0xa4, 0x28, 0xf5, 0x5e, 0x49, 0x26, 0x72, 0x91 } };
            names->SetHwndPropStr(address, DWORD(OBJID_CLIENT), CHILDID_SELF, nameProperty, L"Address and search");
            names->SetHwndPropStr(this->find, DWORD(OBJID_CLIENT), CHILDID_SELF, nameProperty, L"Find on page");
            names->Release();
        }
    }
    return result;
}

// Tells a screen reader about another selected tab, and about a new list.
void Window::accessChanged(int64_t selected)
{
    if (!automation.raiseEvent || !accessNamed || closing) return;
    auto* root = new Node(hwnd, Node::Strip);
    if (automation.raiseStructure) automation.raiseStructure(root, StructureChangeType_ChildrenInvalidated, nullptr, 0);
    root->Release();
    raise(new Node(hwnd, Node::Item, selected), UIA_SelectionItem_ElementSelectedEventId);
}

// A group was collapsed or expanded.
void Window::accessCollapsed(int64_t group, bool on)
{
    if (!automation.raiseProperty || !accessNamed || closing) return;
    VARIANT before, now;
    before.vt = now.vt = VT_I4;
    before.lVal = on ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed;
    now.lVal = on ? ExpandCollapseState_Collapsed : ExpandCollapseState_Expanded;
    auto* node = new Node(hwnd, Node::Item, -group);
    automation.raiseProperty(node, UIA_ExpandCollapseExpandCollapseStatePropertyId, before, now);
    node->Release();
}

void Window::announce(const std::wstring& text)
{
    if (!automation.raiseNotification || !accessNamed || closing) return;
    auto* root = new Node(hwnd, Node::Root);
    auto words = SysAllocString(text.c_str()), id = SysAllocString(L"SummitMessage");
    automation.raiseNotification(root, NotificationKind_ActionCompleted, NotificationProcessing_ImportantMostRecent, words, id);
    SysFreeString(words);
    SysFreeString(id);
    root->Release();
}

// A sentence that appeared beside a field, on the control that shows it
// (#839). Its plain text has no provider of its own, whose notifications a
// screen reader would say, and its alert is passed over.
namespace {
class Sentence final : public IRawElementProviderSimple {
public:
    Sentence(HWND control, const std::wstring& text) : fControl(control), fText(text) { }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override
    {
        if (id != __uuidof(IUnknown) && id != __uuidof(IRawElementProviderSimple)) return *out = nullptr, E_NOINTERFACE;
        *out = static_cast<IRawElementProviderSimple*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++fReferences; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const auto left = --fReferences;
        if (!left) delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* out) override
    {
        *out = ProviderOptions(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID, IUnknown** out) override { return *out = nullptr, S_OK; }
    HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID id, VARIANT* out) override
    {
        VariantInit(out);
        if (id == UIA_ControlTypePropertyId) out->vt = VT_I4, out->lVal = UIA_TextControlTypeId;
        else if (id == UIA_NamePropertyId) out->vt = VT_BSTR, out->bstrVal = SysAllocString(fText.c_str());
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** out) override { return automation.hostProvider(fControl, out); }

private:
    std::atomic<ULONG> fReferences = 1;
    HWND fControl;
    std::wstring fText;
};
}

void sayProblem(HWND control, const std::wstring& text)
{
    if (!control) return;
    if (!automation.load() || !automation.raiseNotification) return NotifyWinEvent(EVENT_SYSTEM_ALERT, control, OBJID_CLIENT, CHILDID_SELF);
    // Once the focus is where it stays: what is said about it cuts this off.
    static std::wstring next;
    next = text;
    SetTimer(control, 839, 300, [](HWND shown, UINT, UINT_PTR timer, DWORD) {
        KillTimer(shown, timer);
        auto* sentence = new Sentence(shown, next);
        auto words = SysAllocString(next.c_str()), id = SysAllocString(L"SummitProblem");
        automation.raiseNotification(sentence, NotificationKind_ActionAborted, NotificationProcessing_ImportantMostRecent, words, id);
        SysFreeString(words);
        SysFreeString(id);
        sentence->Release();
    });
}

// ---- The keyboard in the chrome ----

void Window::revealRow(int64_t key)
{
    for (const auto& item : stripItems) {
        if (item.key != key) continue;
        const bool side = vertical();
        const int start = side ? item.rect.top : item.rect.left, end = side ? item.rect.bottom : item.rect.right;
        const int low = side ? stripRect.top : stripRect.left, high = side ? stripRect.bottom : stripRect.right;
        const int by = start < low ? start - low : end > high ? end - high : 0;
        if (by) {
            stripScroll += by;
            layoutStrip();
        }
        break;
    }
}

void Window::focusChrome(bool inStrip, int64_t key)
{
    if (fullscreen) return;
    dismiss();
    if (inStrip) key = stripKey(key);
    needBars();
    focusInStrip = inStrip;
    focusKey = key;
    if (GetFocus() != hwnd) SetFocus(hwnd);
    if (inStrip) revealRow(key);
    invalidate();
    if (accessNamed) raise(new Node(hwnd, inStrip ? Node::Item : Node::Command, key), UIA_AutomationFocusChangedEventId);
}

bool Window::chromeKey(unsigned key, bool shift)
{
    std::vector<int64_t> keys;
    if (focusInStrip) for (const auto& item : stripItems) keys.push_back(item.key);
    else for (const auto& button : buttons) if (button.enabled) keys.push_back(button.id);
    if (keys.empty()) return false;
    auto at = std::ranges::find(keys, focusKey);
    const int index = at == keys.end() ? 0 : int(at - keys.begin()), last = int(keys.size()) - 1;
    const auto* group = focusInStrip && focusKey < 0 ? strip.FindGroup(-focusKey) : nullptr;
    const bool folder = focusInStrip && focusKey < 0 && !group;
    const bool side = focusInStrip && vertical();
    if (const auto* row = folder && side ? pinRowAt(focusKey) : nullptr; row && row->space != kFavorites && (key == VK_LEFT || key == VK_RIGHT)) {
        closePinFolder(std::string(row->id), key == VK_LEFT);
        focusChrome(true, focusKey);
        return true;
    }
    if (group && side && (key == VK_LEFT || key == VK_RIGHT)) {
        const auto kept = focusKey;
        collapse(-kept, key == VK_LEFT);
        focusChrome(true, kept);
        return true;
    }
    switch (key) {
    case VK_LEFT: case VK_UP: focusChrome(focusInStrip, keys[size_t(index ? index - 1 : last)]); return true;
    case VK_RIGHT: case VK_DOWN: focusChrome(focusInStrip, keys[size_t(index < last ? index + 1 : 0)]); return true;
    case VK_HOME: focusChrome(focusInStrip, keys.front()); return true;
    case VK_END: focusChrome(focusInStrip, keys.back()); return true;
    case VK_TAB:
        if (focusInStrip == shift) {
            // Before the tabs, and after the last button, is the address field.
            focusKey = 0;
            focusAddress();
        } else if (focusInStrip && liveList && liveList->on()) {
            focusKey = 0;
            liveList->focus();
            invalidate();
        } else if (focusInStrip) {
            for (const auto& button : buttons)
                if (button.enabled) {
                    focusChrome(false, button.id);
                    break;
                }
        } else focusChrome(true, tab()->id);
        return true;
    case VK_RETURN: case VK_SPACE: {
        const auto chosen = focusKey;
        if (!focusInStrip) {
            command(commandOf(unsigned(chosen)));
        } else if (folder) {
            chooseFolder(chosen);
            if (!panel) focusChrome(true, chosen);
        } else if (group) {
            collapse(-chosen, !group->collapsed);
            focusChrome(true, chosen);
        } else {
            selectTab(chosen);
            if (key == VK_SPACE) focusChrome(true, chosen);
        }
        return true;
    }
    case VK_F2:
        if (!focusInStrip || nameRow(focusKey, true)) return true;
        if (group) nameGroup(-focusKey);
        else if (const auto pin = pinAt(focusKey); !pin.empty()) {
            if (folder) namePinFolder(pin);
            else if (auto* named = usePin(pin)) renameTab(*named);
            tidyPins();
        } else if (folder) nameFolder(-focusKey);
        else if (auto* named = findTab(focusKey)) renameTab(*named);
        return true;
    case VK_DELETE:
        if (const auto& all = app.profile.bookmarks.Bar().children; !focusInStrip && focusKey >= BarEntry && focusKey < BarEntryEnd && size_t(focusKey - BarEntry) < all.size())
            deleteBookmark(*this, all[size_t(focusKey - BarEntry)].id);
        if (!focusInStrip) return true;
        if (folder) return true;
        if (!pinAt(focusKey).empty() && !findTab(focusKey)) {
            announce(L"This pinned tab is not open.");
            return true;
        }
        if (group) closeGroup(-focusKey);
        else closeByUser(findTab(focusKey));
        if (!closing && tab()) focusChrome(true, tab()->id);
        return true;
    case VK_ESCAPE:
        focusKey = 0;
        if (tab()->child) tab()->focus();
        else focusAddress();
        invalidate();
        return true;
    }
    return false;
}

void Window::paintFocus(const Painter& paint, const Colors& color)
{
    if (!focusKey || GetFocus() != hwnd) return;
    RECT area {};
    if (focusInStrip) {
        for (const auto& item : stripItems) if (item.key == focusKey) IntersectRect(&area, &item.rect, &stripRect);
    } else for (const auto& button : buttons) if (button.id == unsigned(focusKey)) area = button.rect;
    if (!IsRectEmpty(&area)) paint.frame(area, color.ink, px(2));
}
}
