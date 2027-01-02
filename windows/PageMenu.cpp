#include "Browser.h"
#include "OwnPages.h"
#include "Containers.h"
#include "core/ContainerRules.h"
#include "DeviceTabs.h"
#include "ExtensionCommands.h"
#include "Extensions.h"
#include "MainThread.h"
#include "PictureInPicture.h"
#include "Script.h"
#include "SinceLastVisit.h"
#include "Sync.h"
#include "core/CloudSync.h"
#include "PageWatches.h"
#include <WebKit/WKArray.h>
#include <WebKit/WKContextMenuItem.h>
#include <WebKit/WKHitTestResultRef.h>
#include <WebKit/WKPageContextMenuClient.h>
#include <WebKit/WKMutableArray.h>

// What Summit adds to a page's menu. An item is a name and what it does;
// the engine shows them in its own menu and reports the chosen one's tag.
namespace summit::win {
namespace {
Tab& from(const void* info) { return *static_cast<Tab*>(const_cast<void*>(info)); }

struct Items {
    Tab& tab;
    std::vector<WKTypeRef> list;
    void add(const wchar_t* name, std::function<void(Tab&)> action, bool enabled = true)
    {
        const auto tag = kWKContextMenuItemBaseApplicationTag + uint32_t(tab.menuActions.size());
        tab.menuActions.push_back(std::move(action));
        list.push_back(WKContextMenuItemCreateAsAction(WKContextMenuItemTag(tag), wkString(name).get(), enabled));
    }
    // Send to Device (#725): a submenu with the other devices.
    void send(const std::string& url, const std::string& title)
    {
        auto& window = tab.window;
        if (!canSendToDevice(window, url)) return;
        auto sub = adopt(WKMutableArrayCreate());
        for (const auto& device : window.app.sync->service().Devices()) {
            Items one { tab, {} };
            one.add(wide(DisplayText(device.name, 60)).c_str(), [id = device.id, url, title](Tab& tab) { sendTab(tab.window, id, url, title); });
            WKArrayAppendItem(sub.get(), one.list[0]);
            WKRelease(one.list[0]);
        }
        list.push_back(WKContextMenuItemCreateAsSubmenu(wkString(L"Send to Device").get(), true, sub.get()));
    }
    // An extension's items (#946), each with its own ones below.
    WKTypeRef extension(const nlohmann::json& item)
    {
        if (item.value("separator", false)) return WKRetain(WKContextMenuItemSeparatorItem());
        const auto name = wkString(wide(DisplayText(item.value("title", std::string()), 200)));
        const bool enabled = item.value("enabled", true);
        if (const auto below = item.find("items"); below != item.end() && below->is_array()) {
            auto sub = adopt(WKMutableArrayCreate());
            for (const auto& one : *below) if (one.is_object()) {
                const auto made = extension(one);
                WKArrayAppendItem(sub.get(), made);
                WKRelease(made);
            }
            return WKContextMenuItemCreateAsSubmenu(name.get(), enabled, sub.get());
        }
        const auto tag = WKContextMenuItemTag(kWKContextMenuItemBaseApplicationTag + uint32_t(tab.menuActions.size()));
        const auto token = uint64_t(item.value("token", 0.));
        tab.menuActions.push_back([token](Tab& tab) {
            if (auto* commands = tab.window.app.extensions ? tab.window.app.extensions->commands() : nullptr) commands->chooseMenuItem(token);
        });
        return item.value("checkable", false) ? WKContextMenuItemCreateAsCheckableAction(tag, name.get(), enabled, item.value("checked", false))
            : WKContextMenuItemCreateAsAction(tag, name.get(), enabled);
    }
    // Open Link in (#1032): the containers.
    void containers(const std::string& link)
    {
        auto* self = tab.window.app.containers.get();
        if (!self || tab.window.privateMode) return;
        auto sub = adopt(WKMutableArrayCreate());
        auto item = [&](const std::wstring& name, int64_t choice) {
            Items one { tab, {} };
            one.add(name.c_str(), [link, choice](Tab& tab) {
                if (auto& own = tab.window.app.containers) if (auto* opened = own->open(tab.window, choice, link, &tab, false)) opened->placed = true;
            });
            WKArrayAppendItem(sub.get(), one.list[0]);
            WKRelease(one.list[0]);
        };
        if (tab.container) item(L"No Container", kNewTabsNoContainer);
        item(L"New Temporary Container", kNewTabsTemporary);
        for (const auto& one : self->all()) if (one.id != tab.container) item(wide(DisplayText(one.name, 60)), one.id);
        list.push_back(WKContextMenuItemCreateAsSubmenu(wkString(L"Open Link in").get(), true, sub.get()));
    }
    void separator() { list.push_back(WKRetain(WKContextMenuItemSeparatorItem())); }
};

// What a Download item of the engine fetches.
std::string fileAddress(WKContextMenuItemTag tag, WKHitTestResultRef hit)
{
    if (tag == kWKContextMenuItemTagDownloadLinkToDisk) return urlString(adopt(WKHitTestResultCopyAbsoluteLinkURL(hit)).get());
    if (tag == kWKContextMenuItemTagDownloadImageToDisk) return urlString(adopt(WKHitTestResultCopyAbsoluteImageURL(hit)).get());
    if (tag == kWKContextMenuItemTagDownloadMediaToDisk) return urlString(adopt(WKHitTestResultCopyAbsoluteMediaURL(hit)).get());
    return {};
}

void linkItems(Items& items, const std::string& link, const std::string& text)
{
    auto& window = items.tab.window;
    if (!link.starts_with("http:") && !link.starts_with("https:")) return;
    const bool inPreview = window.preview.tab.get() == &items.tab;
    if (inPreview) return;
    if (!window.compact) items.add(L"Open Link in Split View", [link](Tab& tab) { tab.window.openBeside(tab, link); });
    if (!window.tor) items.add(L"Open Link in Small Window", [link](Tab& tab) { tab.window.app.openSmall(tab.window.privateMode, link, nullptr, &tab, tab.container); });
    if (!items.tab.unrecorded()) items.containers(link);
    if (!items.tab.unrecorded()) items.add(L"Add Link to Reading List", [link, text](Tab& tab) { tab.window.app.readingList->add(tab.window, link, text); });
    if (!items.tab.unrecorded()) items.send(link, text);
    items.add(L"Share Link…", [link, text](Tab& tab) { tab.window.shareLink(link, text); });
    if (!window.compact) items.add(L"Preview Link", [link](Tab& tab) { tab.window.previewLink(tab, link); }, !window.preview.tab);
}
}

void Tab::configureMenu()
{
    WKPageContextMenuClientV3 client {};
    client.base = { 3, this };
    client.getContextMenuFromProposedMenu = [](WKPageRef, WKArrayRef proposed, WKArrayRef* result, WKHitTestResultRef hit, WKTypeRef, const void* info) {
        auto& tab = from(info);
        tab.menuActions.clear();
        Items link { tab, {} };
        const auto address = urlString(adopt(WKHitTestResultCopyAbsoluteLinkURL(hit)).get());
        if (!address.empty()) {
            const auto label = adopt(WKHitTestResultCopyLinkLabel(hit));
            linkItems(link, address, label ? utf8(string(label.get())) : "");
        }
        Items page { tab, {} };
        if (tab.window.app.pip && tab.window.app.pip->contextVideo(tab)) {
            page.add(L"Picture in Picture", [](Tab& tab) { tab.window.app.pip->enterContext(tab); });
            page.separator();
        }
        auto menu = adopt(WKMutableArrayCreate());
        auto append = [&](std::vector<WKTypeRef>& list) {
            for (auto item : list) {
                WKArrayAppendItem(menu.get(), item);
                WKRelease(item);
            }
            list.clear();
        };
        append(page.list);
        const auto count = WKArrayGetSize(proposed);
        // Under the engine's own ways to open a link.
        size_t after = count;
        for (size_t i = 0; i < count; ++i) {
            const auto tag = WKContextMenuItemGetTag(static_cast<WKContextMenuItemRef>(WKArrayGetItemAtIndex(proposed, i)));
            if (tag == kWKContextMenuItemTagOpenLinkInNewWindow || (tag == kWKContextMenuItemTagOpenLink && after == count)) after = i;
        }
        if (after == count) append(link.list);
        for (size_t i = 0; i < count; ++i) {
            const auto item = static_cast<WKContextMenuItemRef>(WKArrayGetItemAtIndex(proposed, i));
            const auto tag = WKContextMenuItemGetTag(item);
            // Since Last Visit: only the page's own menu has these, not the
            // menu of a link, a picture or a selection.
            if (tag == kWKContextMenuItemTagReload || tag == kWKContextMenuItemTagStop) {
                auto* visits = tab.window.app.sinceLastVisit.get();
                if (const auto tracked = visits ? visits->tracks(tab) : std::nullopt) {
                    Items changes { tab, {} };
                    changes.add(*tracked ? L"Stop Tracking Changes" : L"Track Changes", [tracked = *tracked](Tab& tab) {
                        tab.window.app.sinceLastVisit->command(tracked ? SinceLastVisitUntrack : SinceLastVisitTrack, &tab);
                    });
                    if (auto* watches = tab.window.app.pageWatches.get(); watches && watches->can(tab))
                        changes.add(L"Notify Me When This Page Changes…", [](Tab& tab) { tab.window.command(WatchPage); });
                    append(changes.list);
                }
            }
            // Only the page's own menu has Reload.
            if (tag == kWKContextMenuItemTagReload && !tab.window.privateMode && tab.window.preview.tab.get() != &tab && (tab.offTheRecord || tab.canGoOffTheRecord())) {
                WKArrayAppendItem(menu.get(), item);
                Items visit { tab, {} };
                if (tab.offTheRecord) visit.add(L"End Off-the-Record Visit", [](Tab& tab) { onMain([id = tab.id] { if (auto* one = tabWithID(id)) one->endVisit(); }); });
                else visit.add(L"Reload Off the Record", [](Tab& tab) { onMain([id = tab.id] { if (auto* one = tabWithID(id); one && one->canGoOffTheRecord()) one->visitOffTheRecord(one->record.url); }); });
                append(visit.list);
                if (i == after) append(link.list);
                continue;
            }
            // The engine's Copy Link gives the address as it is (#822).
            if (tag == kWKContextMenuItemTagCopyLinkToClipboard && (address.starts_with("http:") || address.starts_with("https:"))) {
                Items copies { tab, {} };
                const auto text = tab.window.copied(address);
                auto copy = [&](const wchar_t* name, const std::string& what) {
                    copies.add(name, [what = wide(what)](Tab& tab) { copyText(tab.window.hwnd, what); });
                };
                if (text == address) WKArrayAppendItem(menu.get(), item);
                else {
                    copy(L"Copy Link", text);
                    copy(L"Copy Original Link", address);
                }
                if (const auto clean = linkRules().CleanForSharing(address); clean != text) copy(L"Copy Clean Link", clean);
                append(copies.list);
            } else if (const auto file = fileAddress(tag, hit); !file.empty() && !tab.overHttps(file).empty()) {
                // The engine's own goes over http at once.
                Items files { tab, {} };
                files.add(string(adopt(WKContextMenuItemCopyTitle(item)).get()).c_str(), [file](Tab& tab) { tab.startFile(file); });
                append(files.list);
            } else if (tag == kWKContextMenuItemTagSearchWeb) {
                // The engine's own goes to Google, whatever was chosen.
                Items search { tab, {} };
                search.add((L"Search with " + tab.window.searchEngineName()).c_str(), [](Tab& tab) { tab.window.searchSelection(); });
                if (!tab.window.tor) search.add(L"Translate Selection", [](Tab& tab) { tab.window.translateSelection(); });
                if (tab.window.webPage() && !tab.readerActive && !tab.record.url.starts_with("file:"))
                    search.add(L"Copy Link with Highlight", [](Tab& tab) { tab.window.copyHighlightLink(); });
                search.add(readsAloud() ? L"Stop Reading" : L"Read Aloud", [](Tab& tab) { tab.window.readAloud(); });
                search.add(L"Share Selection…", [](Tab& tab) { tab.window.shareSelection(); });
                append(search.list);
            } else WKArrayAppendItem(menu.get(), item);
            if (i == after) append(link.list);
        }
        if (!WKHitTestResultIsContentEditable(hit) && canBlockElement(tab)) {
            // From the pointer, or the element the menu key was pressed on.
            POINT at {};
            GetCursorPos(&at);
            ScreenToClient(tab.child, &at);
            const auto box = WKHitTestResultGetElementBoundingBox(hit);
            const RECT element { LONG(box.origin.x), LONG(box.origin.y), LONG(box.origin.x + box.size.width), LONG(box.origin.y + box.size.height) };
            if (!IsRectEmpty(&element) && !PtInRect(&element, at)) at = { (element.left + element.right) / 2, (element.top + element.bottom) / 2 };
            Items block { tab, {} };
            block.separator();
            block.add(L"Block Element…", [at](Tab& tab) { blockElement(tab, at); });
            append(block.list);
        }
        if (auto* commands = tab.window.app.extensions && !tab.unrecorded() ? tab.window.app.extensions->commands() : nullptr) {
            // An extension with several items has them in a menu of its name.
            Items more { tab, {} };
            for (const auto& one : commands->menus()) {
                const auto items = one.is_object() ? one.value("items", nlohmann::json::array()) : nlohmann::json::array();
                if (!items.is_array() || items.empty()) continue;
                if (more.list.empty()) more.separator();
                more.list.push_back(items.size() == 1 && items[0].is_object() ? more.extension(items[0])
                    : more.extension({ { "title", one.value("name", std::string()) }, { "items", items } }));
            }
            append(more.list);
        }
        *result = menu.release();
    };
    client.customContextMenuItemSelected = [](WKPageRef, WKContextMenuItemRef item, const void* info) {
        auto& tab = from(info);
        const auto index = size_t(WKContextMenuItemGetTag(item)) - kWKContextMenuItemBaseApplicationTag;
        if (index >= tab.menuActions.size()) return;
        const auto action = tab.menuActions[index];
        action(tab);
    };
    WKPageSetPageContextMenuClient(page, &client.base);
}
}
