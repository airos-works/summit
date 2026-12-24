#pragma once
// Summit for Linux: the engine's network process cannot start (#848), as with
// a bubblewrap that is broken or may not make namespaces. Every window says
// so, with what the process or its sandbox wrote and a button to try again,
// instead of empty pages.
#include <cstdint>
#include <set>
#include <string>

namespace summit::desktop {

class Browser;
class Window;

class NetworkStart {
public:
    explicit NetworkStart(Browser&);
    ~NetworkStart();

private:
    void failed(const std::string& reason);
    void started();
    void show(Window&);

    Browser& fBrowser;
    std::string fReason;
    std::string fText;
    // The windows that said it already: a bar that was closed stays closed.
    std::set<uint64_t> fTold;
};

} // namespace summit::desktop
