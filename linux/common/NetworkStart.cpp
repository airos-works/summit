// Summit for Linux: the network process cannot start (NetworkStart.h).
#include "NetworkStart.h"

#include "Browser.h"
#include "core/Address.h"

#include <glib.h>

extern "C" {
typedef void (*WebKitSummitNetworkProcessFunc)(gboolean cannotStart, const char* reason, gpointer userData);
void webkit_summit_set_network_process_handler(WebKitSummitNetworkProcessFunc, gpointer userData);
void webkit_summit_start_network_process_again();
}

namespace summit::desktop {

NetworkStart::NetworkStart(Browser& browser)
    : fBrowser(browser)
{
    webkit_summit_set_network_process_handler([](gboolean cannotStart, const char* reason, gpointer data) {
        auto& self = *static_cast<NetworkStart*>(data);
        if (cannotStart)
            self.failed(reason ? reason : "");
        else
            self.started();
    }, this);
}

NetworkStart::~NetworkStart()
{
    webkit_summit_set_network_process_handler(nullptr, nullptr);
}

void NetworkStart::failed(const std::string& reason)
{
    if (fBrowser.quitting())
        return;
    fReason = reason;
    // The last line says what stopped it; all of it can be copied.
    const auto end = reason.find_last_not_of('\n');
    const auto line = end == std::string::npos ? std::string() : reason.substr(0, end + 1);
    const auto last = DisplayText(line.substr(line.rfind('\n') + 1), 200);
    const std::string text = "Summit’s network process could not start. Pages cannot load until it does."
        + (last.empty() ? std::string() : " The reason given: " + last);
    if (text != fText)
        fTold.clear();
    fText = text;
    for (const auto& window : fBrowser.windows())
        if (!fTold.contains(window->id()))
            show(*window);
}

void NetworkStart::show(Window& window)
{
    auto* delegate = window.delegate();
    if (!delegate)
        return;
    fTold.insert(window.id());
    std::vector<WindowDelegate::NoticeAction> actions;
    actions.push_back({ "Try Again", [this] {
        fTold.clear();
        webkit_summit_start_network_process_again();
    } });
    if (!fReason.empty())
        actions.push_back({ "Copy Details", [this, id = window.id()] {
            for (const auto& each : fBrowser.windows())
                if (each->id() == id && each->delegate()) {
                    each->delegate()->copyText(fReason);
                    show(*each);
                }
        } });
    delegate->actionNotice(fText, std::move(actions));
}

void NetworkStart::started()
{
    for (const auto& window : fBrowser.windows())
        if (window->delegate())
            window->delegate()->dismissNotice(fText);
    fTold.clear();
    fText.clear();
    fReason.clear();
}

} // namespace summit::desktop
