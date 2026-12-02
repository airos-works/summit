#include "ProtectionEvents.h"
#include <WebKit/WebKitView.h>
#include <Message.h>

namespace summit {
bool ProtectionEventFrom(const BMessage& message, ProtectionEvent& event)
{
#ifdef B_WEBKIT_HAS_SHIELDS
    if (message.what != B_WEBKIT_PROTECTION_EVENT)
        return false;
    event.kind = message.GetString("kind", "");
    event.url = message.GetString("url", "");
    event.list = message.GetString("list", "");
    event.type = message.GetString("type", "");
    event.cname = message.GetString("cname", "");
    event.pageURL = message.GetString("page_url", "");
    return !event.kind.empty();
#else
    (void)message;
    (void)event;
    return false;
#endif
}
} // namespace summit
