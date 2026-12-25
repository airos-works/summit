// Summit for Linux: video settings for the GPU the interface draws with (VideoDrivers.h).
#include "VideoDrivers.h"
#include "core/LogText.h"

#include <dlfcn.h>
#include <glib.h>
#include <gst/gst.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

#include <cstdlib>
#include <cstring>
#include <string>

namespace summit::desktop {

namespace {

// The kernel driver of a DRM device node ("nouveau", "i915", "amdgpu"...).
std::string KernelDriver(const char* node)
{
    struct stat info;
    if (!node || stat(node, &info) || !S_ISCHR(info.st_mode))
        return {};
    char path[64];
    snprintf(path, sizeof(path), "/sys/dev/char/%u:%u/device/driver", major(info.st_rdev), minor(info.st_rdev));
    char* target = g_file_read_link(path, nullptr);
    if (!target)
        return {};
    char* name = g_path_get_basename(target);
    std::string driver = name;
    g_free(name);
    g_free(target);
    return driver;
}

// Whether a DRM device node is an NVIDIA card of the Pascal generation, by its
// PCI number: GP102 to GP108 are 0x1b00 to 0x1d7f, GP100 0x15f0 to 0x15ff.
bool IsPascal(const char* node)
{
    struct stat info;
    if (!node || stat(node, &info) || !S_ISCHR(info.st_mode))
        return false;
    char path[64];
    snprintf(path, sizeof(path), "/sys/dev/char/%u:%u/device/device", major(info.st_rdev), minor(info.st_rdev));
    g_autofree char* text = nullptr;
    if (!g_file_get_contents(path, &text, nullptr, nullptr))
        return false;
    const auto number = strtoul(text, nullptr, 16);
    return (number >= 0x1b00 && number <= 0x1d7f) || (number >= 0x15f0 && number <= 0x15ff);
}

// The lowest-numbered render node: GStreamer's VA plugin names the elements of
// the first device it finds vah264dec..., and the others varenderD129h264dec...
std::string FirstRenderNode()
{
    GDir* dir = g_dir_open("/dev/dri", 0, nullptr);
    if (!dir)
        return {};
    long first = -1;
    while (const char* name = g_dir_read_name(dir)) {
        if (strncmp(name, "renderD", 7))
            continue;
        long number = strtol(name + 7, nullptr, 10);
        if (first < 0 || number < first)
            first = number;
    }
    g_dir_close(dir);
    return first < 0 ? std::string() : "/dev/dri/renderD" + std::to_string(first);
}

// GStreamer's registry in Summit's cache folder, unless GST_REGISTRY names one.
// The folder is made first: the sandbox gives web processes the registry's
// folder only if it exists, and without it GStreamer scans every plug-in
// again in each web process.
void UseOwnGStreamerRegistry()
{
    if (g_getenv("GST_REGISTRY_1_0") || g_getenv("GST_REGISTRY"))
        return;
#if defined(__x86_64__)
    const char* arch = "x86_64";
#elif defined(__aarch64__)
    const char* arch = "aarch64";
#else
    const char* arch = "other";
#endif
    char* dir = g_build_filename(g_get_user_cache_dir(), "summit", "gstreamer-1.0", nullptr);
    if (!g_mkdir_with_parents(dir, 0700)) {
        char* name = g_strdup_printf("registry.%s.bin", arch);
        char* path = g_build_filename(dir, name, nullptr);
        g_setenv("GST_REGISTRY", path, FALSE);
        g_free(path);
        g_free(name);
    }
    g_free(dir);
}

// Adds to GST_PLUGIN_FEATURE_RANK. Ranks already set there come after these
// and win.
void SetRanks(std::string ranks)
{
    if (const char* set = g_getenv("GST_PLUGIN_FEATURE_RANK"); set && *set)
        ranks += std::string(",") + set;
    g_setenv("GST_PLUGIN_FEATURE_RANK", ranks.c_str(), TRUE);
}

constexpr const char* kStandInRanks = "openh264dec:NONE,openh264enc:NONE";

// Takes the elements of a stand-in OpenH264 out, or a decision about them
// that this process inherited and that no longer holds. True for a stand-in.
bool SetOpenH264Ranks()
{
    if (const char* set = g_getenv("GST_PLUGIN_FEATURE_RANK")) {
        std::string ranks = set;
        if (const auto at = ranks.find(kStandInRanks); at != std::string::npos) {
            const auto end = at + strlen(kStandInRanks);
            ranks.erase(at, end - at + (ranks[end] == ','));
            g_setenv("GST_PLUGIN_FEATURE_RANK", ranks.c_str(), TRUE);
        }
    }
    if (!OpenH264IsStandIn())
        return false;
    SetRanks(kStandInRanks);
    return true;
}

} // namespace

// This program runs from an AppImage (linux/data/AppRun sets APPDIR, which
// programs started from it inherit: only one inside it counts).
bool InAppImage()
{
    const char* dir = g_getenv("APPDIR");
    if (!dir || !*dir)
        return false;
    g_autofree char* program = g_file_read_link("/proc/self/exe", nullptr);
    const std::string prefix = std::string(dir) + "/";
    return program && g_str_has_prefix(program, prefix.c_str());
}

bool OpenH264IsStandIn()
{
    if (InAppImage())
        return false;
    void* library = nullptr;
    for (const char* name : { "libopenh264.so.8", "libopenh264.so.7", "libopenh264.so.6" }) {
        if ((library = dlopen(name, RTLD_LAZY | RTLD_LOCAL)))
            break;
    }
    if (!library)
        return false; // no library: GStreamer lists no openh264dec
    // codec_api.h's: long WelsCreateDecoder(ISVCDecoder**), 0 when it made one.
    auto create = reinterpret_cast<long (*)(void**)>(dlsym(library, "WelsCreateDecoder"));
    auto destroy = reinterpret_cast<void (*)(void*)>(dlsym(library, "WelsDestroyDecoder"));
    bool standIn = false;
    if (create && destroy) {
        void* decoder = nullptr;
        standIn = create(&decoder) || !decoder;
        if (decoder)
            destroy(decoder);
    }
    dlclose(library);
    return standIn;
}

summit::videocodecs::Codecs FindVideoDecoders()
{
    summit::videocodecs::Codecs codecs;
    UseOwnGStreamerRegistry();
    SetOpenH264Ranks();
    if (!gst_init_check(nullptr, nullptr, nullptr))
        return codecs; // nothing plays: not a matter of codecs
    GList* decoders = gst_element_factory_list_get_elements(
        GST_ELEMENT_FACTORY_TYPE_DECODER | GST_ELEMENT_FACTORY_TYPE_MEDIA_VIDEO, GST_RANK_MARGINAL);
    auto has = [decoders](const char* format) {
        GstCaps* caps = gst_caps_from_string(format);
        GList* found = gst_element_factory_list_filter(decoders, caps, GST_PAD_SINK, FALSE);
        gst_caps_unref(caps);
        const bool any = found;
        gst_plugin_feature_list_free(found);
        return any;
    };
    codecs = { has("video/x-h264"), has("video/x-h265"), has("video/mpeg, mpegversion=(int)4") };
    gst_plugin_feature_list_free(decoders);
    return codecs;
}

void ConfigureVideoForDisplay(WPEDisplay* display)
{
    UseOwnGStreamerRegistry();
    if (SetOpenH264Ranks())
        g_message("Summit: the OpenH264 library is a stand-in that plays nothing (noopenh264): not used for H.264");

    WPEDRMDevice* device = display ? wpe_display_get_drm_device(display) : nullptr;
    if (!device) {
        // No GPU: OpenGL runs on the CPU too. Pages are painted by Skia
        // itself, not through it (VideoDrivers.h). The engine uses no
        // DMA-BUFs for video.
        g_setenv("WEBKIT_SKIA_ENABLE_CPU_RENDERING", "1", FALSE);
        return;
    }
    const char* node = wpe_drm_device_get_render_node(device);
    if (!node)
        node = wpe_drm_device_get_primary_node(device);
    const std::string driver = KernelDriver(node);
    if (driver == "nvidia") {
        // NVIDIA's driver: pages are painted on the CPU (VideoDrivers.h).
        // WEBKIT_SKIA_ENABLE_CPU_RENDERING=0 paints them on the GPU.
        if (!g_getenv("WEBKIT_SKIA_ENABLE_CPU_RENDERING")) {
            g_setenv("WEBKIT_SKIA_ENABLE_CPU_RENDERING", "1", FALSE);
            g_message("Summit: %s is driven by NVIDIA's driver: pages are painted on the CPU (WEBKIT_SKIA_ENABLE_CPU_RENDERING=0 paints them on the GPU)", log::Plain(node));
        }
        // Its decoder gives wrong colours for VP9 with 10 bits on this
        // generation (#810): the engine leaves those videos to the CPU.
        // SUMMIT_NVIDIA_VP9_8BIT_ONLY=0 or 1 decides for any card.
        if (IsPascal(node))
            g_setenv("SUMMIT_NVIDIA_VP9_8BIT_ONLY", "1", FALSE);
        return;
    }
    if (driver != "nouveau")
        return;

    // Frames reach the engine in GL memory (glupload) instead of DMA-BUFs.
    // WEBKIT_GST_DMABUF_SINK_DISABLED=0 still turns the DMA-BUF sink on.
    g_setenv("WEBKIT_GST_DMABUF_SINK_DISABLED", "1", FALSE);

    const char* decoders = g_getenv("SUMMIT_NOUVEAU_VIDEO");
    if (decoders && !strcmp(decoders, "1")) {
        g_message("Summit: %s is driven by nouveau: its VA-API decoders are used (SUMMIT_NOUVEAU_VIDEO=1)", log::Plain(node));
        return;
    }

    // No VA-API decoder of this device: software decoders (libav, libvpx,
    // dav1d) take their place.
    static const char* const codecs[] = { "h264", "h265", "h266", "mpeg2", "vp8", "vp9", "av1", "jpeg" };
    char* base = g_path_get_basename(node);
    std::string prefix = std::string("va") + base;
    g_free(base);
    const bool first = node == FirstRenderNode();
    std::string ranks;
    for (const char* codec : codecs) {
        for (const std::string& name : { prefix, first ? std::string("va") : std::string() }) {
            if (name.empty())
                continue;
            if (!ranks.empty())
                ranks += ',';
            ranks += name + codec + "dec:NONE";
        }
    }
    SetRanks(std::move(ranks));
    g_message("Summit: %s is driven by nouveau: video is decoded on the CPU (SUMMIT_NOUVEAU_VIDEO=1 uses its VA-API decoders, with fixed drivers)", log::Plain(node));
}

} // namespace summit::desktop
