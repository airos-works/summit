// Summit for Linux: pinch to zoom a page (#921). docs/linux.md.
#include "PagePinch.h"

#include "PageCommands.h"

#include "core/PagePinch.h"

#include <dlfcn.h>
#include <memory>

namespace summit::desktop {

namespace {

// The engine's side (UIProcess/API/glib/WebKitWebView.cpp).
struct Engine {
    double (*scale)(WebKitWebView*) = nullptr;
    double (*smallest)(WebKitWebView*) = nullptr;
    void (*pinch)(WebKitWebView*, double scale, double startX, double startY, double x, double y, gboolean finished) = nullptr;
    gboolean (*allowed)(WebKitWebView*) = nullptr;

    static const Engine& Get()
    {
        static const Engine engine = [] {
            Engine e;
            const auto find = [](auto& function, const char* name) {
                function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(dlsym(RTLD_DEFAULT, name));
            };
            find(e.scale, "webkit_summit_web_view_get_page_scale");
            find(e.smallest, "webkit_summit_web_view_get_minimum_page_scale");
            find(e.pinch, "webkit_summit_web_view_pinch");
            find(e.allowed, "webkit_summit_web_view_touches_may_pinch");
            return e;
        }();
        return engine;
    }
    explicit operator bool() const { return scale && smallest && pinch; }
};

// A page's pinch. The controller of the view's touches holds it too, and may
// outlive the page.
struct Pinching {
    WebKitWebView* webView = nullptr;
    WPEView* view = nullptr;
    PagePinch page;
    TouchPinch touch;
    PadPinch pad;
    // The page's touch-action does not let these touches zoom it.
    bool refused = false;

    void take(const PinchSteps& steps)
    {
        for (const auto& step : steps)
            if (webView)
                Engine::Get().pinch(webView, step.scale, step.startX, step.startY, step.x, step.y, step.finished);
    }
    void begin(double x, double y)
    {
        take(page.End());
        if (webView)
            page.Begin(Engine::Get().scale(webView), Engine::Get().smallest(webView), x, y);
    }
    void normal(double x, double y)
    {
        take(page.End());
        if (webView)
            take(PagePinch::Normal(Engine::Get().scale(webView), Engine::Get().smallest(webView), x, y));
    }
    // Whether the event is part of a pinch.
    bool touched(const TouchPinch::Event& event)
    {
        using Kind = TouchPinch::Kind;
        if (event.kind == Kind::Begin && webView && Engine::Get().allowed)
            refused = !Engine::Get().allowed(webView);
        if (refused)
            return false;
        switch (event.kind) {
        case Kind::None:
            break;
        case Kind::Begin:
            begin(event.x, event.y);
            break;
        case Kind::Move:
            take(page.Move(event.factor, event.x, event.y));
            break;
        case Kind::End:
            take(page.End());
            break;
        case Kind::DoubleTap:
            if (webView && (!Engine::Get().allowed || Engine::Get().allowed(webView)))
                normal(event.x, event.y);
            break;
        }
        return event.taken;
    }
    void stop()
    {
        touch.Cancel();
        pad.End();
        take(page.End());
    }
};

constexpr const char* kKey = "summit-pinch";

std::shared_ptr<Pinching> Find(WebKitWebView* webView)
{
    auto* held = webView ? static_cast<std::shared_ptr<Pinching>*>(g_object_get_data(G_OBJECT(webView), kKey)) : nullptr;
    return held ? *held : nullptr;
}

void TakePad(const std::shared_ptr<Pinching>& pinching, const PadPinch::Events& events)
{
    using Kind = PadPinch::Kind;
    for (const auto& event : events) {
        switch (event.kind) {
        case Kind::Ask:
            if (!pinching->webView)
                return;
            // (No answer, or a frame of another site, which cannot be asked:
            // the page zooms.)
            AskWheel(pinching->webView, event.x, event.y, 0, event.delta, [pinching, question = event.question](std::optional<std::string> answer) {
                TakePad(pinching, pinching->pad.Answered(question, answer == "page"));
            });
            break;
        case Kind::Begin:
            pinching->begin(event.x, event.y);
            break;
        case Kind::Move:
            pinching->take(pinching->page.Move(event.factor, event.x, event.y));
            break;
        case Kind::End:
            pinching->take(pinching->page.End());
            break;
        }
    }
}

// The view's gesture controller, in front of WPE's own, which finds taps and
// drags and gets what is no pinch. The engine calls it with the touches that
// the page left alone, and cancels it when the page takes one after all.
struct Controller {
    GObject parent;
    std::shared_ptr<Pinching>* pinching;
    WPEGestureController* inner;
};
struct ControllerClass {
    GObjectClass parent;
};

GType controller_get_type();

Controller* Of(gpointer controller)
{
    return reinterpret_cast<Controller*>(controller);
}

gboolean HandleEvent(WPEGestureController* controller, WPEEvent* event)
{
    auto* self = Of(controller);
    auto& pinching = **self->pinching;
    const auto finger = wpe_event_touch_get_sequence_id(event);
    const auto time = wpe_event_get_time(event);
    double x = 0, y = 0;
    wpe_event_get_position(event, &x, &y);
    if (pinching.touch.Idle())
        pinching.refused = false;
    TouchPinch::Event found;
    switch (wpe_event_get_event_type(event)) {
    case WPE_EVENT_TOUCH_DOWN:
        found = pinching.touch.Down(finger, x, y, time);
        break;
    case WPE_EVENT_TOUCH_MOVE:
        found = pinching.touch.Moved(finger, x, y);
        break;
    case WPE_EVENT_TOUCH_UP:
        found = pinching.touch.Up(finger, time);
        break;
    default:
        found = pinching.touch.Cancel();
        break;
    }
    if (pinching.touched(found)) {
        // What it had found ends here: no tap, no scrolling.
        wpe_gesture_controller_cancel(self->inner);
        return FALSE;
    }
    return wpe_gesture_controller_handle_event(self->inner, event);
}

void ControllerInterface(gpointer interface, gpointer)
{
    auto* methods = static_cast<WPEGestureControllerInterface*>(interface);
    methods->handle_event = HandleEvent;
    methods->cancel = [](WPEGestureController* controller) {
        auto& pinching = **Of(controller)->pinching;
        pinching.touched(pinching.touch.Cancel());
        wpe_gesture_controller_cancel(Of(controller)->inner);
    };
    methods->get_gesture = [](WPEGestureController* controller) { return wpe_gesture_controller_get_gesture(Of(controller)->inner); };
    methods->get_gesture_position = [](WPEGestureController* controller, double* x, double* y) {
        return wpe_gesture_controller_get_gesture_position(Of(controller)->inner, x, y);
    };
    methods->get_gesture_delta = [](WPEGestureController* controller, double* x, double* y) {
        return wpe_gesture_controller_get_gesture_delta(Of(controller)->inner, x, y);
    };
    methods->is_drag_begin = [](WPEGestureController* controller) { return wpe_gesture_controller_is_drag_begin(Of(controller)->inner); };
}

GType controller_get_type()
{
    static const GType type = [] {
        const GType made = g_type_register_static_simple(G_TYPE_OBJECT, "SummitPinchController", sizeof(ControllerClass),
            +[](gpointer type, gpointer) {
                G_OBJECT_CLASS(type)->finalize = [](GObject* object) {
                    delete Of(object)->pinching;
                    g_clear_object(&Of(object)->inner);
                    G_OBJECT_CLASS(g_type_class_peek(G_TYPE_OBJECT))->finalize(object);
                };
            },
            sizeof(Controller), nullptr, static_cast<GTypeFlags>(0));
        const GInterfaceInfo interface = { ControllerInterface, nullptr, nullptr };
        g_type_add_interface_static(made, WPE_TYPE_GESTURE_CONTROLLER, &interface);
        return made;
    }();
    return type;
}

} // namespace

void WatchPinch(WebKitWebView* webView, WPEView* view)
{
    if (!Engine::Get() || !webView || !view || Find(webView))
        return;
    auto pinching = std::make_shared<Pinching>();
    pinching->webView = webView;
    pinching->view = view;
    g_object_set_data_full(G_OBJECT(webView), kKey, new std::shared_ptr<Pinching>(pinching), [](gpointer data) {
        auto* held = static_cast<std::shared_ptr<Pinching>*>(data);
        (*held)->webView = nullptr;
        delete held;
    });
    auto* inner = wpe_view_get_gesture_controller(view);
    if (!inner)
        return;
    auto* controller = Of(g_object_new(controller_get_type(), nullptr));
    controller->pinching = new std::shared_ptr<Pinching>(pinching);
    controller->inner = WPE_GESTURE_CONTROLLER(g_object_ref(inner));
    wpe_view_set_gesture_controller(view, WPE_GESTURE_CONTROLLER(controller));
    g_object_unref(controller);
}

void PadPinched(WebKitWebView* webView, PadPhase phase, double scale, double x, double y)
{
    auto pinching = Find(webView);
    if (!pinching)
        return;
    switch (phase) {
    case PadPhase::Begin:
        pinching->take(pinching->page.End());
        pinching->pad.Begin(x, y);
        break;
    case PadPhase::Move:
        TakePad(pinching, pinching->pad.Moved(scale, x, y));
        break;
    case PadPhase::End:
        TakePad(pinching, pinching->pad.End());
        break;
    }
}

void StopPinch(WebKitWebView* webView)
{
    if (auto pinching = Find(webView))
        pinching->stop();
}

void UnpinchPage(WebKitWebView* webView)
{
    if (auto pinching = Find(webView))
        pinching->normal(wpe_view_get_width(pinching->view) / 2.0, wpe_view_get_height(pinching->view) / 2.0);
}

} // namespace summit::desktop
