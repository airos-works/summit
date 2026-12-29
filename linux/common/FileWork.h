// Files the person picked are read and written beside the main loop: they may
// be on a network drive that takes its time (#837). Main thread only.
#pragma once

#include <functional>
#include <string>
#include <string_view>

namespace summit::desktop {

// work() in a thread, then done(its answer) on the main loop. Work on one path
// is done in the order it was asked for.
void WorkOnFile(const std::string& path, std::function<std::string()> work, std::function<void(std::string)> done);
// For the end of the browser: waits for the work asked for, this long at most.
void FinishFileWork(int milliseconds);

// The whole file or, when it cannot be written, the one there was before; then
// the reason is returned. For any thread.
std::string WriteWholeFile(const std::string& path, std::string_view contents);

} // namespace summit::desktop
