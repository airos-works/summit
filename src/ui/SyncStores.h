#pragma once

#include "core/CloudSync.h"

namespace summit {
// The desktop keyrings are shared across local browser profiles. Only
// the default one can explicitly opt in to syncing them.
sync::Stores SyncStores(FormHistory& forms, bool defaultProfile);
}
