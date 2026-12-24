#pragma once
#include "core/CloudSync.h"

namespace summit::desktop {
// folder: the profile directory.
sync::Stores SyncStores(FormHistory&, bool defaultProfile, const std::string& folder);
}
