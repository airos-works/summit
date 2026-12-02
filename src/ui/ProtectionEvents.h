#pragma once
#include <SupportDefs.h>
#include <string>

class BMessage;

namespace summit {
// What Summit's protections did on a page (#319, #342), as the engine reports
// it to the view's target (B_WEBKIT_PROTECTION_EVENT, WebKitView.h).
struct ProtectionEvent {
    // "blocked": the content blocker stopped the request;
    // "redirected": it was answered with a harmless stand-in ($redirect);
    // "cloaked": stopped because its host is an alias (CNAME) of a
    //   tracker's host, cname (#341);
    // "cookies": a cross-site request's cookies were withheld;
    // "https": the page's address was upgraded to HTTPS;
    // "hidden": hiding rules of list hid something on the page (once per
    //   page and list: "summit-cookies-hiding" for a cookie notice, #337).
    std::string kind;
    // The request's address (without credentials); the page's for "https"
    // and "hidden".
    std::string url;
    // The browser's compiled list that acted ("summit-network-1",
    // "summit-cname-network-1", "summit-cookies-hiding"...), empty when no
    // list did (cookies, https, cloaked).
    std::string list;
    // "document", "script", "image", "style-sheet", "font", "media",
    // "fetch", "child-document", "websocket", "ping", "other".
    std::string type;
    std::string cname;
    // The top document's address when it happened.
    std::string pageURL;
};
// From the engine's message; false when it is not one.
bool ProtectionEventFrom(const BMessage&, ProtectionEvent&);

// The privacy statistics (#342) take what happened in normal windows
// (PrivacyStatsService.cpp); private windows do not call it.
void RecordForStatistics(const ProtectionEvent&);
} // namespace summit
