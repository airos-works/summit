#include "common/CaretPlace.h"

#include "common/WorldScripts.h"

#include <cmath>

namespace summit::desktop {

namespace {

// From the page down to the frame with the field. A frame of another site
// tells its place, but not how far it is scrolled.
constexpr const char* kOffset = R"JS((() => {
    let x = 0, y = 0, frame = window;
    try {
        for (let depth = 0; depth < 32; ++depth) {
            x -= frame.scrollX;
            y -= frame.scrollY;
            let element = frame.document.activeElement;
            while (element && element.shadowRoot && element.shadowRoot.activeElement)
                element = element.shadowRoot.activeElement;
            if (!element || !/^i?frame$/i.test(element.localName))
                break;
            const box = element.getBoundingClientRect(), style = frame.getComputedStyle(element);
            x += box.x + element.clientLeft + (parseFloat(style.paddingLeft) || 0);
            y += box.y + element.clientTop + (parseFloat(style.paddingTop) || 0);
            frame = element.contentWindow;
        }
    } catch { }
    return [x, y];
})())JS";

struct Question {
    GObject* context;
    void (*answer)(GObject*, int, int);
};

} // namespace

void AskCaretOffset(WebKitWebView* view, GObject* context, void (*answer)(GObject*, int, int))
{
    if (!view)
        return;
    webkit_web_view_evaluate_javascript(view, kOffset, -1, HeldWorld("summit-caret"), nullptr, nullptr,
        [](GObject* source, GAsyncResult* result, gpointer data) {
            auto* question = static_cast<Question*>(data);
            auto* view = WEBKIT_WEB_VIEW(source);
            if (g_autoptr(JSCValue) value = webkit_web_view_evaluate_javascript_finish(view, result, nullptr); value && jsc_value_is_array(value)) {
                g_autoptr(JSCValue) x = jsc_value_object_get_property_at_index(value, 0);
                g_autoptr(JSCValue) y = jsc_value_object_get_property_at_index(value, 1);
                auto* settings = webkit_web_view_get_settings(view);
                const double zoom = webkit_settings_get_zoom_text_only(settings) ? 1 : webkit_web_view_get_zoom_level(view);
                const auto pixels = [zoom](JSCValue* number) {
                    const double pixel = jsc_value_to_double(number) * zoom;
                    return std::isfinite(pixel) && std::abs(pixel) < 1e8 ? static_cast<int>(std::lround(pixel)) : 0;
                };
                question->answer(question->context, pixels(x), pixels(y));
            }
            g_object_unref(question->context);
            delete question;
        }, new Question { G_OBJECT(g_object_ref(context)), answer });
}

} // namespace summit::desktop
