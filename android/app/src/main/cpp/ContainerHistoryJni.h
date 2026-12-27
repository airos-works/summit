#pragma once
#include "core/ContainerHistory.h"

// SummitCoreJni.cpp owns these for the open profile. Hold gLock throughout
// each read or change, including when sync asks for open tabs.
extern std::unique_ptr<summit::ContainerHistories> gOwnHistories;
const summit::Profile& HistoryFor(uint32_t container);
bool ChangeHistory(uint32_t container, const std::function<bool(summit::Profile&)>&);
