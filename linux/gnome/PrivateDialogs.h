// The file dialogs of private and Tor windows: GTK's, whose choices stay out
// of the desktop's recent files (common/RecentFiles.h).
#pragma once

#include "common/RecentFiles.h"

#include <gtk/gtk.h>

#include <memory>

namespace summit::gnome {

class PrivateDialogs {
public:
    // Before the dialog opens; null for an ordinary window's.
    static std::shared_ptr<PrivateDialogs> For(bool isPrivate) { return isPrivate ? std::make_shared<PrivateDialogs>() : nullptr; }

    // What was chosen (or may have been, in a dialog that stays open).
    void chose(GFile*) const;

private:
    summit::desktop::RecentFiles fBefore;
};

} // namespace summit::gnome
