// Summit for Linux (KDE): the Picture in Picture window (common/PictureInPicture.h).
#pragma once

#include "common/PictureInPicture.h"

#include <memory>
#include <string>

namespace summit::kde {

std::unique_ptr<summit::desktop::PictureInPictureView> CreatePictureInPictureWindow(const std::string& title);

} // namespace summit::kde
