#pragma once

namespace summit {
// A page of Summit's own that stands in place of a tab's page: a warning, a
// question, an error, a crash, or a page that waits to be loaded.
class PageCover {
public:
    virtual ~PageCover() = default;
    // Gives the focus to the button that answers it.
    virtual void FocusButton() = 0;
};
}
