#pragma once

#include <functional>

namespace summit::win {
// Runs work on the main thread, in its message loop, later. From any thread,
// once the application has started; what is left at the end does not run.
void onMain(std::function<void()>);
// The application's start and end, on the main thread.
void startMainThread();
void endMainThread();
}
