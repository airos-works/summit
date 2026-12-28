#include "PageDrops.h"
#include "WorldScripts.h"

#include "core/Address.h"
#include "core/TestingSwitches.h"
#include "core/UploadFolder.h"
#include "UploadFolders.h"

#include <dlfcn.h>
#include <thread>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

namespace summit::desktop {

namespace {

// The world of the selection's script (Browser.cpp), which every frame has: one
// more for each frame would take time as pages load.
constexpr const char* kWorld = "summit-selection";
constexpr const char* kInstalled = "summit-drops";
constexpr const char* kHandler = "summitDrops";
// What the script's file field accepts, with the drop's token after it.
constexpr const char* kFieldType = "application/x-summit-drop-";
// A page that hangs does not keep what was dropped.
constexpr guint kAnswerSeconds = 5;

constexpr const char* kScript = R"js((() => {
if (globalThis.summitDrop)
    return;
const tell = message => webkit.messageHandlers.summitDrops.postMessage(message);

// Out of the page: what it put in the drag, else what is at the pointer (the
// engine has filled in no more than the address then).
const kMost = 1 << 20;
const quote = text => text.replace(/[&<>"]/g, c => `&#${c.charCodeAt(0)};`);
const describe = event => {
    const data = event.dataTransfer;
    let url = '', text = '', html = '', label = '';
    const path = event.composedPath().filter(node => node instanceof Element);
    const image = path[0] instanceof HTMLImageElement ? path[0] : null;
    const link = path.find(element => element.matches('a[href], area[href]'));
    const selection = getSelection();
    if (image) {
        const source = image.currentSrc || image.src;
        url = text = link?.href || source;
        html = `<img src="${quote(source)}" alt="${quote(image.alt)}">`;
        if (link)
            html = `<a href="${quote(link.href)}">${html}</a>`;
        label = image.alt;
    } else if (path[0] !== link && !selection.isCollapsed && path[0] && selection.containsNode(path[0], true)) {
        text = String(selection);
        const holder = document.implementation.createHTMLDocument('').createElement('div');
        for (let i = 0; i < selection.rangeCount; ++i)
            holder.append(selection.getRangeAt(i).cloneContents());
        html = holder.innerHTML;
    } else if (link) {
        url = text = link.href;
        label = link.textContent.trim();
        html = `<a href="${quote(url)}">${quote(label)}</a>`;
    } else if (path[0] instanceof HTMLTextAreaElement || path[0] instanceof HTMLInputElement)
        text = path[0].value.slice(path[0].selectionStart ?? 0, path[0].selectionEnd ?? 0);
    if (data.types.length) {
        const given = data.getData('text/uri-list').split(/\r?\n/).find(line => line && line[0] !== '#') || '';
        const texts = [data.getData('text/plain'), data.getData('text/html')];
        // Its own choice whole, not mixed with what is there.
        if (given !== url || texts[0] || texts[1]) {
            if (given !== url)
                label = '';
            [url, text, html] = [given, ...texts];
        }
    }
    return { kind: 'drag', url: url.slice(0, kMost), text: text.slice(0, kMost), html: html.length > kMost ? '' : html,
        label: (label || text || url).slice(0, 200), effect: data.effectAllowed };
};
const dragged = event => {
    if (event.isTrusted && event.dataTransfer && !event.defaultPrevented)
        tell(describe(event));
};
addEventListener('dragstart', event => {
    if (!event.isTrusted)
        return;
    // After the page's own listeners at the element, for a page that stops
    // the event there; and at the window, after the rest.
    event.composedPath()[0].addEventListener('dragstart', dragged, { once: true });
    setTimeout(() => tell({ kind: event.defaultPrevented ? 'end' : 'live' }), 0);
}, true);
addEventListener('dragstart', dragged);
addEventListener('dragend', event => event.isTrusted && tell({ kind: 'end' }), true);

// The engine's drag goes on at no place of the page while the pointer is
// elsewhere, and is let go there when it ends elsewhere or is cancelled. That
// is no drop for the page, also where it listens at the document.
let away = false;
for (const type of ['dragenter', 'dragover', 'drop'])
    addEventListener(type, event => away && event.isTrusted && event.stopImmediatePropagation(), true);

// Into the page. Made when something is first dragged over this frame: most
// frames never need it, and there can be hundreds.
const into = (() => {
const transfer = (offer, files) => {
    const data = new DataTransfer();
    if (files) {
        // One entry per dropped folder. WebKit attaches the following
        // files to it by their relative paths, without reopening a path.
        let previous = '';
        for (const file of files) {
            const folder = file.webkitRelativePath?.split('/')[0] || '';
            if (folder && folder !== previous)
                data.items.add(new File([], folder, { type: 'application/x-summit-folder' }));
            data.items.add(file);
            previous = folder;
        }
    } else if (offer.files)
        offer.files.split('\n').forEach(type => data.items.add(new File([], '', { type })));
    for (const [type, value] of [['text/uri-list', offer.uris], ['text/plain', offer.text], ['text/html', offer.html]])
        if (value)
            data.setData(type, files ? value : '');
    return data;
};
const send = (type, target, offer, data, related = null) => {
    const event = new DragEvent(type, { bubbles: true, composed: true, cancelable: type !== 'dragleave', view: window,
        clientX: offer.x, clientY: offer.y, screenX: screenX + offer.x, screenY: screenY + offer.y,
        relatedTarget: related, dataTransfer: data });
    return !target.dispatchEvent(event);
};
const elementAt = (x, y) => {
    let element = document.elementFromPoint(x, y);
    for (let inner; element?.shadowRoot && (inner = element.shadowRoot.elementFromPoint(x, y)) && inner !== element;)
        element = inner;
    return element;
};
// What an element does with a drop when the page says nothing. A disabled file
// field keeps the files from opening in tabs: they were meant for it.
const kTexts = ['text', 'search', 'url', 'email', 'tel', 'password', 'number'];
const own = (element, offer) => {
    if (element instanceof HTMLInputElement && element.type === 'file')
        return !offer.files ? '' : element.matches(':disabled') ? 'nothing' : 'files';
    if (!offer.text && !offer.uris)
        return '';
    if (element instanceof HTMLTextAreaElement || (element instanceof HTMLInputElement && kTexts.includes(element.type)))
        return element.disabled || element.readOnly ? '' : 'text';
    return element.isContentEditable ? 'text' : '';
};
const put = (element, what, offer, files) => {
    if (what === 'nothing')
        return;
    if (what === 'files') {
        const list = new DataTransfer();
        const chosen = files.filter(file => !!file.webkitRelativePath === !!element.webkitdirectory);
        if (!chosen.length)
            return;
        (element.multiple || element.webkitdirectory ? chosen : chosen.slice(0, 1)).forEach(file => list.items.add(file));
        element.files = list.files;
        element.dispatchEvent(new Event('input', { bubbles: true, composed: true }));
        element.dispatchEvent(new Event('change', { bubbles: true }));
        return;
    }
    const range = element.isContentEditable && document.caretRangeFromPoint(offer.x, offer.y);
    if (range) {
        // The element that has the caret: the outermost editable one.
        let host = element;
        while (host.parentElement?.isContentEditable)
            host = host.parentElement;
        host.focus();
        getSelection().removeAllRanges();
        getSelection().addRange(range);
    } else
        element.focus();
    document.execCommand('insertText', false, offer.text || offer.uris.trim());
};

// The script in a frame of the page is asked over a port of its own.
const connect = (frame, token) => {
    const channel = new MessageChannel(), waiting = new Map();
    let last = 0;
    channel.port1.onmessage = event => {
        waiting.get(event.data.id)?.(event.data.takes);
        waiting.delete(event.data.id);
    };
    frame.contentWindow.postMessage('summit-drop:' + token, '*', [channel.port2]);
    return { frame, ask: message => new Promise(done => {
        const id = ++last;
        waiting.set(id, done);
        channel.port1.postMessage({ id, message });
        setTimeout(() => waiting.delete(id) && done(false), 2000);
    }) };
};
let over = null, child = null;
const step = async offer => {
    const leaves = offer.kind === 'leave';
    const target = leaves ? null : elementAt(offer.x, offer.y);
    const frame = target instanceof HTMLIFrameElement || target instanceof HTMLFrameElement ? target : null;
    if (child && child.frame !== frame) {
        child.ask({ kind: 'leave' });
        child = null;
    }
    const element = frame ? null : target;
    let data = transfer(offer);
    if (element !== over) {
        const last = over;
        over = element;
        if (element)
            send('dragenter', element, offer, data, last);
        if (last?.isConnected)
            send('dragleave', last, leaves ? { x: 0, y: 0 } : offer, data, element);
    }
    if (frame) {
        child ??= connect(frame, offer.token);
        const box = frame.getBoundingClientRect(), style = getComputedStyle(frame);
        const scale = frame.offsetWidth ? box.width / frame.offsetWidth : 1;
        return child.ask({ ...offer, x: (offer.x - box.left) / scale - frame.clientLeft - parseFloat(style.paddingLeft),
            y: (offer.y - box.top) / scale - frame.clientTop - parseFloat(style.paddingTop) });
    }
    if (!element)
        return false;
    if (offer.kind === 'over')
        return send('dragover', element, offer, data) || !!own(element, offer);
    over = null;
    data = transfer(offer, offer.given);
    if (!send('drop', element, offer, data)) {
        const what = own(element, offer);
        if (what)
            put(element, what, offer, offer.given);
    }
    return true;
};

// The dropped files, as the engine makes them for a file field: Summit
// answers this field's question for files itself.
const fields = new Set();
const choose = offer => new Promise(done => {
    const field = document.createElement('input');
    const end = files => {
        fields.delete(field);
        done(files);
    };
    fields.add(field);
    field.type = 'file';
    field.multiple = true;
    field.webkitdirectory = offer.files.split('\n').includes('inode/directory');
    field.accept = 'application/x-summit-drop-' + offer.token;
    field.onchange = () => end([...field.files]);
    field.oncancel = () => end([]);
    field.click();
});
const drop = async offer => {
    if (offer.kind !== 'drop')
        return step(offer);
    const files = offer.files ? choose(offer) : [];
    if (await step({ ...offer, kind: 'over' })) {
        const given = await files;
        if (given.length || !offer.files)
            return step({ ...offer, given });
    }
    await step({ kind: 'leave' });
    return false;
};
return { step, drop };
});
let made;
const drops = () => made ??= into();
if (window !== top) {
    addEventListener('message', event => {
        if (event.ports.length !== 1 || event.source !== parent || typeof event.data !== 'string' || !event.data.startsWith('summit-drop:'))
            return;
        // Not the page's to see. Summit says whether its own script asks.
        event.stopImmediatePropagation();
        const port = event.ports[0];
        let queue = tell({ kind: 'ask', token: event.data.slice(12) });
        port.onmessage = ({ data }) => {
            queue = queue.then(async known => {
                const takes = known && await drops().step(data.message);
                port.postMessage({ id: data.id, takes });
                return known;
            }, () => false);
        };
    }, true);
}
globalThis.summitDrop = async offer => {
    if (offer.kind === 'away' || offer.kind === 'back') {
        away = offer.kind === 'away';
        return true;
    }
    return drops().drop(offer);
};
})())js";

struct Over {
    WebKitWebView* view = nullptr;
    std::string token;
    unsigned serial = 0;
    bool takes = false, busy = false;
    struct Place {
        double x, y;
        PageDrop offer;
    };
    std::optional<Place> next;
};
Over gOver;

struct Dropped {
    WebKitUserContentManager* manager;
    std::string token;
    std::vector<std::string> files;
    std::function<void(bool)> done;
    guint timeout = 0;
    std::atomic<bool> stop { false };
};
std::shared_ptr<Dropped> gDropped;

struct Dragged {
    WebKitUserContentManager* manager = nullptr;
    PageDrag drag;
    bool described = false, live = false;
};
Dragged gDragged;
WebKitWebView* gAway = nullptr; // to compare

// An older engine cannot register the individual files of a drop.
using SelectDrop = void (*)(WebKitFileChooserRequest*, const char* const*, const char* const*);
const auto kSelectDrop = reinterpret_cast<SelectDrop>(dlsym(RTLD_DEFAULT, "webkit_summit_file_chooser_request_select_drop"));

bool HasFolder(const PageDrop& drop)
{
    return std::any_of(drop.files.begin(), drop.files.end(), [](const auto& file) { return g_file_test(file.c_str(), G_FILE_TEST_IS_DIR); });
}

std::string Types(const std::vector<std::string>& files)
{
    std::string types;
    for (const auto& file : files) {
        if (g_file_test(file.c_str(), G_FILE_TEST_IS_DIR)) {
            types += types.empty() ? "inode/directory" : "\ninode/directory";
            continue;
        }
        g_autofree char* content = g_content_type_guess(file.c_str(), nullptr, 0, nullptr);
        g_autofree char* mime = content ? g_content_type_get_mime_type(content) : nullptr;
        types += (types.empty() ? "" : "\n") + std::string(mime ? mime : "application/octet-stream");
    }
    return types;
}

void Call(WebKitWebView* view, const char* kind, const std::string& token, double x, double y, const PageDrop& offer, std::function<void(bool)> done)
{
    // CSS pixels.
    const double zoom = std::max(webkit_web_view_get_zoom_level(view), 0.01);
    const auto text = [](const std::string& value) {
        g_autofree char* valid = g_utf8_make_valid(value.c_str(), gssize(value.size()));
        return g_variant_new_string(valid);
    };
    GVariantBuilder builder;
    g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&builder, "{sv}", "kind", g_variant_new_string(kind));
    g_variant_builder_add(&builder, "{sv}", "token", g_variant_new_string(token.c_str()));
    g_variant_builder_add(&builder, "{sv}", "x", g_variant_new_double(x / zoom));
    g_variant_builder_add(&builder, "{sv}", "y", g_variant_new_double(y / zoom));
    g_variant_builder_add(&builder, "{sv}", "files", text(Types(offer.files)));
    g_variant_builder_add(&builder, "{sv}", "uris", text(offer.uris));
    g_variant_builder_add(&builder, "{sv}", "text", text(offer.text));
    g_variant_builder_add(&builder, "{sv}", "html", text(offer.html));
    webkit_web_view_call_async_javascript_function(view, "return await summitDrop({ kind, token, x, y, files, uris, text, html });", -1,
        g_variant_builder_end(&builder), HeldWorld(kWorld), nullptr, nullptr, +[](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<std::function<void(bool)>> done(static_cast<std::function<void(bool)>*>(data));
            g_autoptr(JSCValue) value = webkit_web_view_call_async_javascript_function_finish(WEBKIT_WEB_VIEW(object), result, nullptr);
            if (*done)
                (*done)(value && jsc_value_to_boolean(value));
        }, new std::function<void(bool)>(std::move(done)));
}

void Ask(Over::Place place)
{
    gOver.busy = true;
    Call(gOver.view, "over", gOver.token, place.x, place.y, place.offer, [serial = gOver.serial](bool takes) {
        if (serial != gOver.serial)
            return;
        gOver.busy = false;
        gOver.takes = takes;
        if (gOver.next)
            Ask(*std::exchange(gOver.next, std::nullopt));
    });
}

void Finish(std::shared_ptr<Dropped> dropped, bool taken)
{
    if (!dropped->done)
        return;
    dropped->stop = true;
    if (dropped->timeout)
        g_source_remove(std::exchange(dropped->timeout, 0));
    if (gDropped == dropped)
        gDropped = nullptr;
    std::exchange(dropped->done, nullptr)(taken);
}

std::string NewToken()
{
    g_autofree char* token = g_uuid_string_random();
    return token;
}

std::string Property(JSCValue* object, const char* name)
{
    g_autoptr(JSCValue) value = jsc_value_object_get_property(object, name);
    g_autofree char* text = value && jsc_value_is_string(value) ? jsc_value_to_string(value) : nullptr;
    return text ? text : "";
}

gboolean Message(WebKitUserContentManager* manager, JSCValue* value, WebKitScriptMessageReply* reply, gpointer)
{
    const std::string kind = jsc_value_is_object(value) ? Property(value, "kind") : std::string();
    bool known = false;
    if (kind == "ask") {
        const std::string token = Property(value, "token");
        const auto of = [&](WebKitWebView* view) { return view && webkit_web_view_get_user_content_manager(view) == manager; };
        known = !token.empty() && ((token == gOver.token && of(gOver.view)) || (gDropped && token == gDropped->token && gDropped->manager == manager));
    } else if (kind == "drag") {
        const std::string effect = Property(value, "effect");
        const bool any = effect == "uninitialized" || effect == "all" || effect.empty();
        if (gDragged.manager != manager)
            gDragged.live = false;
        gDragged.manager = manager;
        gDragged.described = true;
        // A page does not get to name files.
        gDragged.drag = { summit::WebActionURL(Property(value, "url")), Property(value, "text"), Property(value, "html"), Property(value, "label"),
            any || effect.starts_with("copy"), any || effect == "link" || effect.ends_with("Link") };
    } else if (kind == "live")
        gDragged.live = gDragged.manager == manager && gDragged.described;
    else if (kind == "end" && gDragged.manager == manager)
        gDragged = { };
    g_autoptr(JSCValue) answer = jsc_value_new_boolean(jsc_value_get_context(value), known);
    webkit_script_message_reply_return_value(reply, answer);
    return TRUE;
}

} // namespace

void PageDrops::pageCreated(WebKitWebView* view)
{
    // Pages share it with those they open.
    auto* manager = webkit_web_view_get_user_content_manager(view);
    if (!manager || g_object_get_data(G_OBJECT(manager), kInstalled) || !summit::testing::PageScriptEnabled("drops")
        || !webkit_user_content_manager_register_script_message_handler_with_reply(manager, kHandler, kWorld))
        return;
    g_object_set_data(G_OBJECT(manager), kInstalled, GINT_TO_POINTER(1));
    static WebKitUserScript* script = webkit_user_script_new_for_world(kScript, WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, kWorld, nullptr, nullptr);
    webkit_user_content_manager_add_script(manager, script);
    g_signal_connect(manager, (std::string("script-message-with-reply-received::") + kHandler).c_str(), G_CALLBACK(Message), nullptr);
}

bool PageDrops::over(WebKitWebView* view, double x, double y, const PageDrop& offer)
{
    if (!kSelectDrop && HasFolder(offer)) {
        left();
        return false;
    }
    if (gOver.view != view) {
        left();
        gOver.view = view;
        gOver.token = NewToken();
        g_object_add_weak_pointer(G_OBJECT(view), reinterpret_cast<gpointer*>(&gOver.view));
    }
    if (gOver.busy)
        gOver.next = Over::Place { x, y, offer };
    else
        Ask({ x, y, offer });
    return gOver.takes;
}

void PageDrops::left()
{
    if (gOver.view) {
        g_object_remove_weak_pointer(G_OBJECT(gOver.view), reinterpret_cast<gpointer*>(&gOver.view));
        Call(gOver.view, "leave", gOver.token, 0, 0, { }, { });
    }
    gOver = { .serial = gOver.serial + 1 };
}

void PageDrops::drop(WebKitWebView* view, double x, double y, PageDrop what, std::function<void(bool)> done)
{
    if (!kSelectDrop && HasFolder(what)) {
        left();
        g_idle_add_once([](gpointer data) {
            std::unique_ptr<std::function<void(bool)>> done(static_cast<std::function<void(bool)>*>(data));
            (*done)(false);
        }, new std::function<void(bool)>(std::move(done)));
        return;
    }
    // The page keeps where the drag is: it ends there.
    if (gOver.view)
        g_object_remove_weak_pointer(G_OBJECT(gOver.view), reinterpret_cast<gpointer*>(&gOver.view));
    gOver = { .serial = gOver.serial + 1 };
    if (gDropped)
        Finish(gDropped, false);
    auto dropped = std::make_shared<Dropped>();
    dropped->manager = webkit_web_view_get_user_content_manager(view);
    dropped->token = NewToken();
    dropped->files = what.files;
    dropped->done = std::move(done);
    gDropped = dropped;
    dropped->timeout = g_timeout_add_seconds_full(G_PRIORITY_DEFAULT, kAnswerSeconds, [](gpointer data) -> gboolean {
        auto dropped = *static_cast<std::shared_ptr<Dropped>*>(data);
        dropped->timeout = 0;
        Finish(dropped, false);
        return G_SOURCE_REMOVE;
    }, new std::shared_ptr<Dropped>(dropped), [](gpointer data) { delete static_cast<std::shared_ptr<Dropped>*>(data); });
    Call(view, "drop", dropped->token, x, y, what, [dropped](bool taken) { Finish(dropped, taken); });
}

namespace {

struct FolderDrop {
    std::shared_ptr<Dropped> drop;
    WebKitFileChooserRequest* request;
    std::vector<std::string> paths, relative;
    bool complete = true;
};

void ReadDrop(FolderDrop* read)
{
    // Only after the pointer was released. Never expose a partial tree.
    for (const auto& path : read->drop->files) {
        if (read->drop->stop || g_file_test(path.c_str(), G_FILE_TEST_IS_SYMLINK)) {
            read->complete = false;
            break;
        }
        if (!g_file_test(path.c_str(), G_FILE_TEST_IS_DIR)) {
            if (read->paths.size() == kMostUploadFiles) {
                read->complete = false;
                break;
            }
            read->paths.push_back(path);
            read->relative.emplace_back();
            continue;
        }
        g_autofree char* name = g_path_get_basename(path.c_str());
        if (!g_strcmp0(name, "/")) {
            read->complete = false;
            break;
        }
        auto folder = summit::ReadUploadFolder(path, kMostUploadFiles - read->paths.size(), &read->drop->stop);
        if (folder.more) {
            read->complete = false;
            break;
        }
        for (auto& file : folder.files) {
            read->paths.push_back(path + '/' + file);
            read->relative.push_back(std::string(name) + '/' + file);
        }
    }
    g_idle_add_once([](gpointer data) {
        std::unique_ptr<FolderDrop> read(static_cast<FolderDrop*>(data));
        if (read->complete && read->drop == gDropped && !read->paths.empty()) {
            std::vector<const char*> paths, relative;
            for (const auto& file : read->paths)
                paths.push_back(file.c_str());
            for (const auto& name : read->relative)
                relative.push_back(name.c_str());
            paths.push_back(nullptr);
            relative.push_back(nullptr);
            kSelectDrop(read->request, paths.data(), relative.data());
        } else
            webkit_file_chooser_request_cancel(read->request);
        g_object_unref(read->request);
    }, read);
}

} // namespace

bool PageDrops::chooseFiles(WebKitWebView* view, WebKitFileChooserRequest* request)
{
    const char* const* types = webkit_file_chooser_request_get_mime_types(request);
    if (!types || !types[0] || !g_str_has_prefix(types[0], kFieldType))
        return false;
    if (gDropped && gDropped->manager == webkit_web_view_get_user_content_manager(view) && !types[1] && types[0] + strlen(kFieldType) == gDropped->token && !gDropped->files.empty()) {
        if (kSelectDrop && WantsFolder(request)) {
            std::thread(ReadDrop, new FolderDrop { gDropped, WEBKIT_FILE_CHOOSER_REQUEST(g_object_ref(request)), {}, {} }).detach();
            return true;
        }
        std::vector<const char*> files;
        for (const auto& file : gDropped->files)
            files.push_back(file.c_str());
        files.push_back(nullptr);
        webkit_file_chooser_request_select_files(request, files.data());
    } else
        webkit_file_chooser_request_cancel(request);
    return true;
}

void PageDrops::away(WebKitWebView* view, bool away)
{
    if (!view || away == (gAway == view))
        return;
    gAway = away ? view : nullptr;
    Call(view, away ? "away" : "back", { }, 0, 0, { }, { });
}

void PageDrops::settled(WebKitWebView* view, std::function<void()> done)
{
    Call(view, gAway == view ? "away" : "back", { }, 0, 0, { }, [done = std::move(done)](bool) { done(); });
}

bool PageDrops::dragging(WebKitWebView* view)
{
    return view && gDragged.live && gDragged.manager == webkit_web_view_get_user_content_manager(view);
}

const PageDrag* PageDrops::dragged(WebKitWebView* view)
{
    if (!dragging(view))
        return nullptr;
    const auto& drag = gDragged.drag;
    return (drag.copy || drag.link) && !(drag.url.empty() && drag.text.empty() && drag.html.empty()) ? &drag : nullptr;
}

void PageDrops::pressed()
{
    gDragged = { };
}

} // namespace summit::desktop
