#pragma once
// Writing to a connection or pipe whose other end is closed sends SIGPIPE,
// which ends the whole program without a crash report. A program with this
// handler goes on, and the write fails with EPIPE.
//
// A handler that does nothing, not SIG_IGN: programs that Summit starts would
// inherit "ignored", while a handler goes back to the default there.
#ifndef _WIN32
#include <csignal>
#endif

namespace summit {

inline void SurviveClosedPipes()
{
#ifndef _WIN32
    struct sigaction action {};
    action.sa_handler = [](int) { };
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;
    sigaction(SIGPIPE, &action, nullptr);
#endif
}

} // namespace summit
