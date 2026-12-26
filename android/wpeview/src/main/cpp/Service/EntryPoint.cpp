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

#include "CaptureDevices.h"
#include "Environment.h"
#include "Init.h"
#include "LocalNetwork.h"
#include "Logging.h"
#include "MainThreadPlacement.h"
#include "Multicast.h"
#include "NetworkMonitor.h"
#include "RendererAudio.h"
#include "RendererSandbox.h"

#include <cassert>
#include <gio/gio.h>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <string>
#include <unistd.h>

namespace {
// JavaScriptCore lets a page's heap grow to twice what the last collection kept before it collects
// again (heaps under a quarter of the RAM). With 8 GB or more, three times: Speedometer 3.1 13.00
// against 12.82 on a Find N2 (12 GB), six alternating rounds, all ahead, the web process 0-40 MB
// larger after a run (summit#308). A JSC_smallHeapGrowthFactor already set (files/summit.env in
// debug builds) wins.
void tuneJavaScriptHeap() noexcept
{
    long pages = sysconf(_SC_PHYS_PAGES);
    long pageSize = sysconf(_SC_PAGESIZE);
    if (pages > 0 && pageSize > 0 && static_cast<unsigned long long>(pages) * static_cast<unsigned long long>(pageSize) >= (7ULL << 30))
        setenv("JSC_smallHeapGrowthFactor", "3", 0);
}

// NetworkProcessService prepares the effective anchors before the first
// session. The network settings also supply their path for issuance cutoffs.
void useAndroidTrustAnchors() noexcept
{
    const char* path = getenv("SUMMIT_TLS_ANCHORS");
    if (!path || !*path)
        return;
    GError* error = nullptr;
    GTlsDatabase* database = g_tls_file_database_new(path, &error);
    if (!database) {
        Logging::logError("Cannot use the TLS anchors in %s: %s", path, error ? error->message : "unknown error");
        g_clear_error(&error);
        return;
    }
    g_tls_backend_set_default_database(g_tls_backend_get_default(), database);
    g_object_unref(database);
}

void setNetworkAvailable(JNIEnv*, jclass, jboolean available) noexcept
{
    NetworkMonitor::setAvailable(available);
}

void setupNativeEnvironment(JNIEnv* /*env*/, jclass /*klass*/, jstringArray envStringsArray) noexcept
{
    Logging::logDebug("setupNativeEnvironment()");
    Environment::configureEnvironment(envStringsArray);
}

void initializeNativeMain(JNIEnv* /*env*/, jclass /*klass*/, jlong pid, jint type, jint fileDesc) noexcept
{
    bool lockdown = (type & processTypeLockdownFlag) != 0;
    bool isolated = (type & processTypeIsolatedFlag) != 0;
    type &= ~(processTypeLockdownFlag | processTypeIsolatedFlag);
    auto processType = static_cast<ProcessType>(type);

    // As this function can exclusively be called from JNI, we just
    // need to assert having the right value for the process type in
    // case that one day the Java enum is modified but the native enum
    // has not been well synchronized.
    assert(processType >= ProcessType::FirstType);
    assert(processType < ProcessType::TypesCount);

    Logging::pipeStdoutToLogcat();

    static constexpr const char* const processName[static_cast<int>(ProcessType::TypesCount)]
        = {"WPEWebProcess", "WPENetworkProcess", "WPEWebDriverProcess", "WPEGPUProcess"};

    // The release APK check verifies the engine's service entry points.
    static constexpr const char* const entrypointName[static_cast<int>(ProcessType::TypesCount)]
        = {"_ZN6WebKit14WebProcessMainEiPPc", "_ZN6WebKit18NetworkProcessMainEiPPc",
            "_ZN6WebKit20WebDriverProcessMainEiPPc", "_ZN6WebKit14GPUProcessMainEiPPc"};

    using ProcessEntryPoint = int(int, char**);
    auto* entrypoint
        = reinterpret_cast<ProcessEntryPoint*>(dlsym(RTLD_DEFAULT, entrypointName[static_cast<int>(processType)]));
    Logging::logDebug("initializeNativeMain() for %s, fd: %d, entrypoint: %p",
        processName[static_cast<int>(processType)], fileDesc, entrypoint);
    if (!entrypoint) {
        Logging::logError("Missing WebKit entry point for %s", processName[static_cast<int>(processType)]);
        if (processType != ProcessType::WebDriverProcess && fileDesc >= 0)
            close(fileDesc);
        return;
    }

    if (processType == ProcessType::NetworkProcess) {
        NetworkMonitor::install();
        useAndroidTrustAnchors();
        LocalNetwork::watchConnections();
        Multicast::installHandler();
    }
    if (processType == ProcessType::GPUProcess && !g_strcmp0(g_getenv("SUMMIT_ISOLATE_WEB_PROCESSES"), "1"))
        Environment::loadMediaPlugins();
    if (processType == ProcessType::WebProcess) {
        if (isolated) {
            if (g_strcmp0(g_getenv("SUMMIT_ISOLATED_RENDERER"), "1") || !RendererSandbox::install()) {
                Logging::logError("Cannot apply the isolated renderer filter");
                close(fileDesc);
                return;
            }
            Logging::logDebug("Applied isolated renderer filter to all threads");
        }
        Environment::loadMediaPlugins();
        if (isolated)
            RendererAudio::registerElements();
        else // Isolated web processes get no camera and no microphone yet (#708).
            CaptureDevices::registerProvider();
        tuneJavaScriptHeap();
        MainThreadPlacement::start();
    }

    static constexpr size_t NUMBER_BUFFER_SIZE = 32;
    char arg1String[NUMBER_BUFFER_SIZE];
    char arg2String[NUMBER_BUFFER_SIZE];
    char arg3String[NUMBER_BUFFER_SIZE];

    int numArgs = 3;
    // Summit's hardened mode (#519): Shared/unix/AuxiliaryProcessMain.cpp sets JavaScriptCore up without the JIT
    // and WebAssembly before the first VM, and marks the process as Lockdown Mode's.
    static char lockdownArgument[] = "--lockdown";

    if (processType != ProcessType::WebDriverProcess) {
        (void)snprintf(arg1String, NUMBER_BUFFER_SIZE, "%" PRIu64, static_cast<uint64_t>(pid));
        (void)snprintf(arg2String, NUMBER_BUFFER_SIZE, "%d", fileDesc);

    } else {
        numArgs = 4;

        (void)snprintf(arg1String, NUMBER_BUFFER_SIZE, "--port=8888");
        (void)snprintf(arg2String, NUMBER_BUFFER_SIZE, "--host=all");
        (void)snprintf(arg3String, NUMBER_BUFFER_SIZE, "--target=127.0.0.1:%d", static_cast<uint32_t>(pid));
    }

    bool addLockdown = lockdown && processType == ProcessType::WebProcess;
    // TODO NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
    auto argv = new char*[numArgs + (addLockdown ? 1 : 0) + 1];
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast, cppcoreguidelines-owning-memory)
    argv[0] = const_cast<char*>(processName[static_cast<int>(processType)]);
    argv[1] = arg1String;
    argv[2] = arg2String;
    if (numArgs > 3) {
        argv[3] = arg3String;
    }
    if (addLockdown) {
        Logging::logDebug("initializeNativeMain(): Lockdown Mode (hardened mode)");
        argv[numArgs++] = lockdownArgument;
    }
    argv[numArgs] = nullptr;

    (*entrypoint)(numArgs, argv);
    // TODO NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
    delete[] argv;
}
} // namespace

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* javaVM, void* /*reserved*/)
{
    Init::initialize(javaVM);

    JNI::Class("org/wpewebkit/wpe/services/WPEService")
        .registerNativeMethods(
            JNI::StaticNativeMethod<void(jboolean)>("setNetworkAvailable", setNetworkAvailable),
            JNI::StaticNativeMethod<void(jstringArray)>("setupNativeEnvironment", setupNativeEnvironment),
            JNI::StaticNativeMethod<void(jlong, jint, jint)>("initializeNativeMain", initializeNativeMain));

    return JNI::VERSION;
}
