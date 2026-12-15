#pragma once

#include <app/MessagePrivate.h>
#include <cstdio>
#include <cstdlib>

namespace summit {

[[noreturn]] inline void ExitAfterApplication(int status)
{
    std::fflush(nullptr);
    // A synchronous BMessage gives its cached reply port to the receiver
    // until it replies. If a server is still waiting for user input when
    // we exit, the kernel won't reclaim that port with our team. Run only
    // libbe's reply port cleanup before skipping global destruction (#347).
    BMessage::Private::StaticCleanup();
    std::_Exit(status);
}

}
