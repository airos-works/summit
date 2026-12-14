// Summit for Linux (GNOME): the Picture in Picture window (common/PictureInPicture.h).
#pragma once

#include "common/PictureInPicture.h"

#include <gtk/gtk.h>

#include <memory>
#include <string>

namespace summit::gnome {

std::unique_ptr<summit::desktop::PictureInPictureView> CreatePictureInPictureWindow(const std::string& title);

} // namespace summit::gnome
