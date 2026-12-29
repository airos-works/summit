/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#include "ProtectedFrameWin.h"
#include <memory>
#include <windows.h>
#include <wtf/TZoneMalloc.h>

namespace WebKit {

// In the browser's process: a page's surface over those of its protected
// videos, on top of what the page's window shows otherwise
// (ProtectedVideoWin.h). It ends with this object.
class ProtectedVideoHostWin {
    WTF_MAKE_TZONE_ALLOCATED(ProtectedVideoHostWin);
public:
    static std::unique_ptr<ProtectedVideoHostWin> create(HWND);
    ~ProtectedVideoHostWin();

    bool update(ProtectedFrameWin&&);

private:
    struct State;
    explicit ProtectedVideoHostWin(std::unique_ptr<State>&&);
    std::unique_ptr<State> m_state;
};

} // namespace WebKit
