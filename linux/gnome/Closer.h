// Summit for GNOME: closes a dialog that may be gone by then.

#pragma once

#include <adwaita.h>

#include <functional>
#include <memory>

namespace summit::gnome {

// What closes a question from outside, if it is still there (#838, #912).
inline std::function<void()> CloserOf(AdwDialog* dialog)
{
    std::shared_ptr<GWeakRef> weak(g_new0(GWeakRef, 1), [](GWeakRef* weak) {
        g_weak_ref_clear(weak);
        g_free(weak);
    });
    g_weak_ref_init(weak.get(), dialog);
    return [weak] {
        if (auto* dialog = g_weak_ref_get(weak.get())) {
            adw_dialog_force_close(ADW_DIALOG(dialog));
            g_object_unref(dialog);
        }
    };
}

} // namespace summit::gnome
