#pragma once

#include <string>
#include <WebKit/WKBase.h>

namespace summit::win {
struct Tab;
enum class PageKind;

// View Page Source (#944): "summit:source?id=…", a tab of its own. The text is
// kept in memory alone; an address that is not kept shows a page that says so.
namespace pagesource {
bool is(const std::string& url);
void show(Tab&, const std::string& url);
// The engine's own Reload, Back or Forward to such an address, which it cannot
// load: true if it was taken.
bool navigation(Tab&, WKNavigationActionRef, WKFramePolicyListenerRef);
// The last page of a private or Tor window takes the sources of its kind along.
void forget(PageKind);
}
}
