/**
 * Copyright (C) 2022 Igalia S.L. <info@igalia.com>
 *   Author: Loïc Le Page <llepage@igalia.com>
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#pragma once

#include "JNI/JNI.h"

enum class ProcessType : jint {
    FirstType = 0,
    WebProcess = FirstType,
    NetworkProcess = 1,
    WebDriverProcess = 2,
    GPUProcess = 3,
    TypesCount = 4
};

// Summit's hardened mode (#519): added to a web process's type on its way from WPEProcessManagerAndroid to the
// service (WPERuntime.launchProcess, WPEService, EntryPoint.cpp), which starts WebProcessMain with --lockdown.
constexpr jint processTypeLockdownFlag = 0x100;
constexpr jint processTypeIsolatedFlag = 0x200;

namespace Environment {
// Summit: set up the installed modules before any service enters WebKit.
jboolean configureModules(JNIEnv*, jclass, jstring nativeLibraryDir) noexcept;
void loadMediaPlugins() noexcept;
bool configureEnvironment(jstringArray envStringsArray) noexcept;
} // namespace Environment
