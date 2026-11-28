/*
 * Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause
 */

#include "Multicast.h"

#include "JNI/JNI.h"
#include "Logging.h"

#include <dlfcn.h>

namespace {

class JavaCallbacks final : public JNI::Class {
public:
    JavaCallbacks()
        : JNI::Class("org/wpewebkit/wpe/services/NetworkProcessService", true)
        , m_setMulticastWanted(getStaticMethod<void(jboolean)>("setMulticastWanted"))
    {
    }

    void setMulticastWanted(bool wanted) const
    {
        if (!m_setMulticastWanted.invoke(static_cast<jboolean>(wanted ? JNI_TRUE : JNI_FALSE)))
            Logging::logError("cannot deliver NetworkProcessService setMulticastWanted callback");
    }

private:
    const JNI::StaticMethod<void(jboolean)> m_setMulticastWanted;
};

const JavaCallbacks* javaCallbacks = nullptr;

void setMulticastWanted(bool wanted)
{
    javaCallbacks->setMulticastWanted(wanted);
}

} // namespace

namespace Multicast {
void installHandler()
{
    using SetHandlerFunction = void (*)(void (*)(bool));
    auto* setHandler = reinterpret_cast<SetHandlerFunction>(dlsym(RTLD_DEFAULT, "webkit_summit_set_multicast_handler"));
    if (!setHandler)
        return;
    javaCallbacks = new JavaCallbacks();
    setHandler(setMulticastWanted);
}
} // namespace Multicast
