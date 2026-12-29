#pragma once

// A question before something is deleted for good (#834): Cancel is what
// Return and Escape do.

#include <adwaita.h>
#include <functional>
#include <string>

namespace summit::gnome {

// then: called only when the person chose the deleting button (accept, with
// its mnemonic), and only while owner still exists.
inline void ConfirmLoss(GtkWidget* owner, const std::string& heading, const std::string& body, const char* accept, std::function<void()> then)
{
    auto* dialog = ADW_ALERT_DIALOG(adw_alert_dialog_new(heading.c_str(), body.c_str()));
    adw_alert_dialog_add_responses(dialog, "cancel", "_Cancel", "accept", accept, nullptr);
    adw_alert_dialog_set_response_appearance(dialog, "accept", ADW_RESPONSE_DESTRUCTIVE);
    adw_alert_dialog_set_default_response(dialog, "cancel");
    adw_alert_dialog_set_close_response(dialog, "cancel");
    struct Ask {
        GWeakRef owner;
        std::function<void()> then;
    };
    auto* ask = new Ask { { }, std::move(then) };
    g_weak_ref_init(&ask->owner, owner);
    g_signal_connect_data(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, Ask* ask) {
        auto* owner = g_weak_ref_get(&ask->owner);
        if (!owner)
            return;
        if (!g_strcmp0(response, "accept"))
            ask->then();
        g_object_unref(owner);
    }), ask, +[](gpointer data, GClosure*) {
        auto* ask = static_cast<Ask*>(data);
        g_weak_ref_clear(&ask->owner);
        delete ask;
    }, GConnectFlags(0));
    adw_dialog_present(ADW_DIALOG(dialog), owner);
}

} // namespace summit::gnome
