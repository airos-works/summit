// Summit for Linux: small commands about the page (#740): Jump to Selection,
// Use Selection for Find (core's PageSelection.h), E-mail Page Address, zoom
// with Ctrl and the wheel. docs/linux.md.
#include "PageCommands.h"

#include "Browser.h"
#include "Protections.h"
#include "WorldScripts.h"

#include "core/PageSelection.h"

#include <cmath>
#include <cstdio>

namespace summit::desktop {

namespace {

constexpr const char* kWorld = "summit-page-commands";

// AskWheel(). In a page that is pinched larger (#921) the view shows a part of
// what clientX and clientY count in.
constexpr const char* kWheelScript = R"js(((x, y, deltaX, deltaY) => {
let tree = document, element;
const shown = window.visualViewport;
if (shown) {
    x = x / shown.scale + shown.offsetLeft;
    y = y / shown.scale + shown.offsetTop;
}
for (;;) {
    const found = tree.elementFromPoint(x, y);
    if (!found && !element) return 'zoom';
    if (!found) break;
    element = found;
    if (element.shadowRoot && element.shadowRoot !== tree) { tree = element.shadowRoot; continue; }
    if (!/^(iframe|frame|embed|object)$/.test(element.localName)) break;
    const inner = element.contentDocument;
    if (!inner) return 'frame';
    const box = element.getBoundingClientRect();
    x -= box.left + element.clientLeft;
    y -= box.top + element.clientTop;
    tree = inner;
}
const view = element.ownerDocument.defaultView;
return element.dispatchEvent(new view.WheelEvent('wheel', { bubbles: true, cancelable: true, composed: true, view,
    ctrlKey: true, clientX: x, clientY: y, deltaX, deltaY })) ? 'zoom' : 'page';
}))js";

struct WheelTurn {
    // Turned since the page was asked, and what is left of a notch.
    double deltaX = 0, deltaY = 0, rest = 0;
    bool asking = false;
};

} // namespace

void AskWheel(WebKitWebView* webView, double x, double y, double deltaX, double deltaY, std::function<void(std::optional<std::string>)> done)
{
    const double zoom = std::max(webkit_web_view_get_zoom_level(webView), 0.01);
    char numbers[4][G_ASCII_DTOSTR_BUF_SIZE];
    const double values[] = { x / zoom, y / zoom, deltaX, deltaY };
    std::string call = kWheelScript;
    for (int i = 0; i < 4; ++i)
        call += std::string(i ? "," : "(") + g_ascii_dtostr(numbers[i], sizeof(numbers[i]), values[i]);
    call += ")";
    // (The view stays alive until its answer: the call holds it.)
    EvaluateText(webView, call, kWorld, std::move(done));
}

bool WheelZoom(WebKitWebView* webView, WPEView* view, WPEEvent* event)
{
    if (wpe_event_get_event_type(event) != WPE_EVENT_SCROLL || !webView)
        return false;
    constexpr guint keys = WPE_MODIFIER_KEYBOARD_CONTROL | WPE_MODIFIER_KEYBOARD_SHIFT | WPE_MODIFIER_KEYBOARD_ALT | WPE_MODIFIER_KEYBOARD_META;
    if ((wpe_event_get_modifiers(event) & keys) != WPE_MODIFIER_KEYBOARD_CONTROL || !Browser::shared().profile().mouse.wheelZoom)
        return false;
    double deltaX = 0, deltaY = 0, x = 0, y = 0;
    wpe_event_scroll_get_deltas(event, &deltaX, &deltaY);
    if (!wpe_event_get_position(event, &x, &y))
        return false;
    // In pixels, as the page's events: 120 for a notch. WPE's point the other
    // way.
    const double unit = wpe_event_scroll_has_precise_deltas(event) ? -1 : -120;
    static const char* const kKey = "summit-wheel-zoom";
    auto* turn = static_cast<WheelTurn*>(g_object_get_data(G_OBJECT(webView), kKey));
    if (!turn) {
        turn = new WheelTurn;
        g_object_set_data_full(G_OBJECT(webView), kKey, turn, [](gpointer data) { delete static_cast<WheelTurn*>(data); });
    }
    turn->deltaX += deltaX * unit;
    turn->deltaY += deltaY * unit;
    if (turn->asking || (!turn->deltaX && !turn->deltaY))
        return true;
    turn->asking = true;
    const double turned = std::exchange(turn->deltaY, 0);
    AskWheel(webView, x, y, std::exchange(turn->deltaX, 0), turned,
        [webView, view, turned, waiting = std::shared_ptr<WPEEvent>(wpe_event_ref(event), wpe_event_unref)](std::optional<std::string> answer) {
            auto* turn = static_cast<WheelTurn*>(g_object_get_data(G_OBJECT(webView), kKey));
            Tab* tab = Browser::shared().tabForView(webView);
            if (turn)
                turn->asking = false;
            if (!turn || !tab || tab->view() != webView)
                return;
            if (answer == "frame") {
                wpe_view_event(view, waiting.get());
                return;
            }
            if (answer == "page")
                return;
            if (turn->rest * turned < 0)
                turn->rest = 0;
            turn->rest += turned / 120;
            // Not more than three steps at once, however hard it was turned.
            for (int step = 0; step < 3 && std::abs(turn->rest) >= 0.99; ++step) {
                const int down = turn->rest > 0 ? 1 : -1;
                turn->rest -= down;
                Browser::shared().zoom(*tab, -down);
            }
            if (std::abs(turn->rest) >= 0.99)
                turn->rest = 0;
        });
    return true;
}

Tab* Browser::tabForView(WebKitWebView* view) const
{
    for (const auto& window : fWindows) {
        for (const auto& tab : window->tabs())
            if (tab->view() == view)
                return tab.get();
        if (window->preview() && window->preview()->view() == view)
            return window->preview();
    }
    return nullptr;
}

void Browser::jumpToSelection(Tab& tab)
{
    if (!tab.view())
        return;
    EvaluateText(tab.view(), summit::pageselection::kJumpToSelectionScript, kWorld, [id = tab.id()](std::optional<std::string> found) {
        Tab* tab = Browser::shared().findTab(id);
        if (found != "true" && tab && tab->window().delegate())
            tab->window().delegate()->notice("Nothing is selected in this page");
    });
}

void Browser::selectionForFind(Tab& tab, std::function<void(const std::string&)> take)
{
    if (!tab.view())
        return;
    EvaluateText(tab.view(), summit::pageselection::kSelectionForFindScript, kWorld, [id = tab.id(), take = std::move(take)](std::optional<std::string> value) {
        Tab* tab = Browser::shared().findTab(id);
        if (!tab)
            return;
        if (const auto text = summit::pageselection::FindText(value.value_or("")); !text.empty())
            take(text);
        else if (tab->window().delegate())
            tab->window().delegate()->notice("Nothing is selected in this page");
    });
}

void Browser::searchFor(Tab& tab, const std::string& text)
{
    Window& window = tab.window().tabHome();
    // The engine the address field uses there: a Tor window's is an onion service.
    const auto engine = summit::SuggestionSearchEngine(tab.isTor(), tab.unrecorded());
    window.newTab(engine.URL(text), true, &window == &tab.window() ? &tab : nullptr, 0, tab.container());
}

} // namespace summit::desktop
