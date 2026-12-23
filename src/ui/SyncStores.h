#pragma once

#include "core/CloudSync.h"
#include <SupportDefs.h>

namespace summit {
// The desktop keyrings are shared across local browser profiles. Only
// the default one can explicitly opt in to syncing them.
sync::Stores SyncStores(FormHistory& forms, bool defaultProfile);
// How long Sync has been waiting for the system's keyring, 0 when it is not.
// The keystore_server answers at once, unless it first asks the user whether
// this application may use the keyring; that window can be behind others.
bigtime_t SyncKeyringWait();
// Brings that question to the front.
void ShowKeyringQuestion();
}
