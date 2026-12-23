#pragma once
// Drag and drop between a page and the desktop (#756), for both interfaces.
// The engine moves what is dragged inside a page itself; it has no way in or
// out. Summit's own script in each page asks it whether it takes a drop,
// gives it the files and tells what is dragged. docs/linux.md.
#include <wpe/webkit.h>

#include <functional>
#include <string>
#include <vector>

namespace summit::desktop {

// What is dragged over a page. Until it is dropped the page learns the kinds
// alone: a drag that only crosses it gives nothing away.
struct PageDrop {
    std::vector<std::string> files; // local paths
    std::string uris;               // text/uri-list, addresses other than files
    std::string text;
    std::string html;
    bool empty() const { return files.empty() && uris.empty() && text.empty() && html.empty(); }
};

// What the user drags out of a page.
struct PageDrag {
    std::string url;   // http or https, or none
    std::string text;
    std::string html;
    std::string label; // to show at the pointer
    bool copy = true, link = true; // the page's effectAllowed
};

class PageDrops {
public:
    static void pageCreated(WebKitWebView*);

    // A drag from elsewhere over a page (its view's coordinates): what the
    // page answered last, which is about the place before this one.
    static bool over(WebKitWebView*, double x, double y, const PageDrop&);
    static void left();
    // Dropped: done(false) when the page does not want it, or cannot have it
    // (a folder).
    static void drop(WebKitWebView*, double x, double y, PageDrop, std::function<void(bool taken)> done);
    // run-file-chooser: true when it was the script's, for a drop.
    static bool chooseFiles(WebKitWebView*, WebKitFileChooserRequest*);

    // What the engine drags in that page now and other programs can have, or
    // null: it becomes the desktop's drag.
    static const PageDrag* dragged(WebKitWebView*);
    // Whether it drags anything, for the page alone too.
    static bool dragging(WebKitWebView*);
    // Whether the pointer is away from the page while the engine's drag goes
    // on: the page sees no drag events then, and no drop. Told before the
    // engine is.
    static void away(WebKitWebView*, bool);
    // Calls back when the page has answered all it was sent until now. The
    // engine tells the page what its last answer was when a drag ends.
    static void settled(WebKitWebView*, std::function<void()>);
    // A new press: nothing is dragged.
    static void pressed();
};

} // namespace summit::desktop
