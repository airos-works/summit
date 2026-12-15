/* Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause */

#pragma once

#include <cstddef>
#include <cstdint>

// Private WebKit2.dll / Summit.exe boundary. Pointers are borrowed for the
// duration of a callback. No allocations or ownership cross the DLL boundary.
struct WinPasskeyBytes {
    const char* data;
    size_t size;
};

struct WinPasskey {
    WinPasskeyBytes id, handle, key, prf, blob;
    const char* user;
    const char* display;
    int64_t created;
    bool hidden, eligible, backedUp;
};

using WinEmitPasskey = bool (*)(void*, const char* site, const char* identifier, const WinPasskey*);
struct WinPasskeyStore {
    bool (*list)(void*, WinEmitPasskey, void*);
    WinEmitPasskey add;
    bool (*remove)(void*, const char* site, const char* identifier);
    void* context;
};

struct WinPasskeyRequest {
    uint64_t identifier;
    const char* site;
    const char* origin;
    const char* topOrigin;
    const char* user;
    bool withdrawn, create, conditional, replaces, exists;
    const char* const* accounts;
    size_t accountCount;
};

using WinPasskeyPrompt = void (*)(void*, const WinPasskeyRequest*);
