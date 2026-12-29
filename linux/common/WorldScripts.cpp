#include "WorldScripts.h"

#include <map>
#include <memory>

namespace summit::desktop {

const char* HeldWorld(const char* world)
{
    // A user script no page gets refers to its world.
    static std::map<std::string, WebKitUserScript*> held;
    if (world && !held.contains(world))
        held[world] = webkit_user_script_new_for_world("", WEBKIT_USER_CONTENT_INJECT_TOP_FRAME, WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_END,
            world, nullptr, nullptr);
    return world;
}

void EvaluateText(WebKitWebView* view, const std::string& expression, const char* world, std::function<void(std::optional<std::string>)> done)
{
    webkit_web_view_evaluate_javascript(view, expression.c_str(), gssize(expression.size()), HeldWorld(world), nullptr, nullptr,
        +[](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<std::function<void(std::optional<std::string>)>> done(static_cast<std::function<void(std::optional<std::string>)>*>(data));
            g_autoptr(JSCValue) value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(object), result, nullptr);
            if (!*done)
                return;
            if (!value || jsc_value_is_undefined(value) || jsc_value_is_null(value)) {
                (*done)(std::nullopt);
                return;
            }
            g_autofree char* text = jsc_value_to_string(value);
            (*done)(text ? std::optional<std::string>(text) : std::nullopt);
        }, new std::function<void(std::optional<std::string>)>(std::move(done)));
}

namespace {

// What SetWorldScript keeps with the user content.
struct Installed {
    WebKitUserContentManager* manager;
    WebKitUserScript* script;
    gulong signal;
};

} // namespace

void SetWorldScript(WebKitWebView* view, const WorldScript& entry, bool on)
{
    auto* manager = webkit_web_view_get_user_content_manager(view);
    if (!manager)
        return;
    const std::string key = std::string("summit-world-") + entry.world;
    auto* installed = static_cast<Installed*>(g_object_get_data(G_OBJECT(manager), key.c_str()));
    if (on == bool(installed))
        return;
    if (!on) {
        webkit_user_content_manager_remove_script(manager, installed->script);
        webkit_user_content_manager_unregister_script_message_handler(manager, entry.handler, entry.world);
        g_signal_handler_disconnect(manager, installed->signal);
        g_object_set_data(G_OBJECT(manager), key.c_str(), nullptr);
        if (entry.stop)
            webkit_web_view_evaluate_javascript(view, entry.stop, -1, HeldWorld(entry.world), nullptr, nullptr, nullptr, nullptr);
        return;
    }
    if (!webkit_user_content_manager_register_script_message_handler(manager, entry.handler, entry.world))
        return;
    installed = new Installed { manager, nullptr, 0 };
    installed->script = webkit_user_script_new_for_world(entry.script,
        entry.allFrames ? WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES : WEBKIT_USER_CONTENT_INJECT_TOP_FRAME,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, entry.world, nullptr, nullptr);
    webkit_user_content_manager_add_script(manager, installed->script);
    installed->signal = g_signal_connect(manager, (std::string("script-message-received::") + entry.handler).c_str(),
        G_CALLBACK(+[](WebKitUserContentManager* manager, JSCValue* value, gpointer message) {
            g_autofree char* text = jsc_value_is_string(value) ? jsc_value_to_string(value) : nullptr;
            if (text)
                reinterpret_cast<void (*)(WebKitUserContentManager*, const std::string&)>(message)(manager, text);
        }), reinterpret_cast<gpointer>(entry.message));
    g_object_set_data_full(G_OBJECT(manager), key.c_str(), installed, [](gpointer data) {
        auto* installed = static_cast<Installed*>(data);
        webkit_user_script_unref(installed->script);
        delete installed;
    });
    if (const char* uri = webkit_web_view_get_uri(view); uri && *uri)
        webkit_web_view_evaluate_javascript(view, entry.script, -1, HeldWorld(entry.world), nullptr, nullptr, nullptr, nullptr);
}

} // namespace summit::desktop
