/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
// SUMMIT_STDERR_DIR=<folder>: each Summit and WebKit process writes its
// standard error (WTFLogAlways, and RELEASE_LOG channels turned on with
// WEBKIT_DEBUG=WebRTC,Network,...) to <folder>\<program>-<pid>.log. Windows
// GUI processes have no standard error of their own, and WebKit's processes
// do not inherit one (#606).
#include "config.h"

#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>

namespace {

struct StderrFileWin {
    StderrFileWin()
    {
        wchar_t folder[MAX_PATH];
        DWORD length = GetEnvironmentVariableW(L"SUMMIT_STDERR_DIR", folder, MAX_PATH);
        if (!length || length >= MAX_PATH)
            return;
        wchar_t program[MAX_PATH];
        if (!GetModuleFileNameW(nullptr, program, MAX_PATH))
            return;
        const wchar_t* name = wcsrchr(program, L'\\');
        name = name ? name + 1 : program;
        wchar_t path[2 * MAX_PATH];
        _snwprintf_s(path, _TRUNCATE, L"%ls\\%ls-%lu.log", folder, name, GetCurrentProcessId());
        FILE* file = nullptr;
        if (_wfreopen_s(&file, path, L"a", stderr) || !file)
            return;
        setvbuf(stderr, nullptr, _IONBF, 0);
    }
};

StderrFileWin stderrFileWin;

} // namespace
