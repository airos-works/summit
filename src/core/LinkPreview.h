#pragma once

#include "Address.h"
#include <cstdint>

namespace summit {

// One temporary page per window, outside the tab list. Only promotion may
// insert it into that list, so neither session saving nor recently closed
// tabs ever see an uncommitted preview. Both ids are local to the window.
struct LinkPreview {
    int64_t source = 0;
    int64_t page = 0;

    // Check again at invocation. Never turn a menu link into a search, a
    // local file or a navigation in a different browsing context.
    std::string Target(std::string_view link, int64_t from, int64_t selected, bool canShareContext) const
    {
        if (page || !from || from != selected || !canShareContext) return {};
        return WebActionURL(link);
    }

    // A queued command for a previous preview cannot act on its successor.
    // Keeping a preview always selects the same page, even mid-redirect.
    int64_t Finish(int64_t requested, bool keep) const
    {
        if (!source || !page || requested != page) return 0;
        return keep ? page : source;
    }
};

} // namespace summit
