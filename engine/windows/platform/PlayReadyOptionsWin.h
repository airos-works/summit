/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#include <windows.h>

namespace SummitPlayReady {

// A launch option shared by the shell and the web process. Never query the
// device or load PlayReady as part of the pre-consent capability check.
inline bool hardwareEnabled()
{
    wchar_t flag[2];
    return GetEnvironmentVariableW(L"SUMMIT_PLAYREADY_HARDWARE", flag, 2) == 1 && flag[0] == L'1';
}

}
