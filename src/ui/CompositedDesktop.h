#pragma once
#include "core/BuildTarget.h"
#if SUMMIT_AIROS
#include <dlfcn.h>
#endif

namespace summit {
// Whether app_server composites the desktop (air/OS, Appearance > Compositor):
// each window then draws into a buffer of its own. Fixed until app_server
// restarts; older air/OS releases and stock Haiku have no such call. Asks
// app_server the first time: not from a direct window's daemon thread, which
// app_server may be waiting for.
inline bool CompositedDesktop()
{
#if SUMMIT_AIROS
    static const bool composited = [] {
        auto query = reinterpret_cast<bool (*)()>(dlsym(RTLD_DEFAULT, "is_composited_desktop"));
        return query && query();
    }();
    return composited;
#else
    return false;
#endif
}
}
