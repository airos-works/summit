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

#include "Environment.h"

#include "Logging.h"

#include <cassert>
#include <cstdlib>
#include <gio/gio.h>
#include <gst/gst.h>
#include <string>

// Summit (#477): Android extracts the modules in the APK's read-only library
// directory. Never discover executable code in the app's profile or cache.
static std::string nativeLibraryDirectory;

jboolean Environment::configureModules(JNIEnv*, jclass, jstring nativeLibraryDir) noexcept
{
    JNI::String directory(nativeLibraryDir);
    auto path = directory.getContent();
    if (!path || !g_path_is_absolute(path.get()))
        return JNI_FALSE;
    nativeLibraryDirectory = path.get();
    if (setenv("WEBKIT_INJECTED_BUNDLE_PATH", path.get(), 1)
        || unsetenv("GIO_EXTRA_MODULES") || setenv("GIO_MODULE_DIR", "/dev/null", 1)
        // GStreamer's Android bootstrap sets GST_REGISTRY to cache/registry.bin.
        // The versioned names take precedence, including in non-web processes.
        // An absent file in Android's read-only library directory is a normal
        // cache miss. An empty file would report a corrupt registry at startup.
        || setenv("GST_REGISTRY_1_0", (nativeLibraryDirectory + "/registry.bin").c_str(), 1)
        // Summit: opt in before WebKit scans codecs and sets demuxer ranks.
        || setenv("WEBKIT_GST_ENABLE_HLS_SUPPORT", "1", 1)
        || setenv("WEBKIT_GST_ENABLE_DASH_SUPPORT", "1", 1)
        // playbin3 requires streams-aware demuxers. MSE, blobs and MediaStream
        // still use playbin3 regardless of this regular-playback setting.
        || setenv("WEBKIT_GST_USE_PLAYBIN2", "1", 1)
        || setenv("GST_PLUGIN_PATH_1_0", "", 1) || setenv("GST_PLUGIN_SYSTEM_PATH_1_0", "", 1))
        return JNI_FALSE;

    // Register just the TLS backend. Scanning nativeLibraryDir as a GIO
    // directory would try to load every other shared object as a module.
    g_io_extension_point_register(G_TLS_BACKEND_EXTENSION_POINT_NAME);
    auto* module = g_io_module_new((nativeLibraryDirectory + "/libgioopenssl.so").c_str());
    if (!g_type_module_use(G_TYPE_MODULE(module))) {
        g_object_unref(module);
        return JNI_FALSE;
    }
    // The registered types refer to the module for the life of this process.
    return JNI_TRUE;
}

void Environment::loadMediaPlugins() noexcept
{
    if (!gst_is_initialized() || nativeLibraryDirectory.empty())
        return;
    static constexpr const char* plugins[] = {
#include "GStreamerPlugins.inc"
    };
    const bool isolated = !g_strcmp0(g_getenv("SUMMIT_ISOLATED_RENDERER"), "1");
    for (auto* name : plugins) {
        // Isolated UIDs cannot use Android's codec or audio services.
        if (isolated && (!g_strcmp0(name, "libgstandroidmedia.so") || !g_strcmp0(name, "libgstopensles.so")))
            continue;
        g_autoptr(GError) error = nullptr;
        auto* plugin = gst_plugin_load_file((nativeLibraryDirectory + "/" + name).c_str(), &error);
        if (plugin)
            gst_object_unref(plugin);
        else
            Logging::logError("Cannot load %s: %s", name, error ? error->message : "unknown error");
    }
    // GST_PLUGIN_FEATURE_RANK was applied before these factories existed.
    // Prefer software here. amcaudiodec can be silent on Opus and abort on Vorbis.
    for (auto* decoder : { "opusdec", "vorbisdec" }) {
        if (auto* factory = gst_element_factory_find(decoder)) {
            gst_plugin_feature_set_rank(GST_PLUGIN_FEATURE(factory), G_MAXINT);
            gst_object_unref(factory);
        }
    }
}

bool Environment::configureEnvironment(jstringArray envStringsArray) noexcept
{
    if (envStringsArray == nullptr)
        return true;

    auto content = JNI::ObjectArray<jstring>(envStringsArray).getReadOnlyContent();
    const size_t size = content.getSize();

    assert(size % 2 == 0);
    for (size_t i = 1; i < size; i += 2) {
        // The JNI::String instances must outlive the content pointers whose release
        // references the underlying Java string.
        auto name = JNI::String(content[i - 1]);
        auto value = JNI::String(content[i]);
        auto nameContent = name.getContent();
        auto valueContent = value.getContent();
        if (!nameContent || !valueContent) {
            Logging::logError("Cannot configure native environment (JNI environment error)");
            return false;
        }
        setenv(nameContent.get(), valueContent.get(), 1); // NOLINT(concurrency-mt-unsafe)
    }

    return true;
}
