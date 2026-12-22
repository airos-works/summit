// Compiles the content blocker's default filter lists ahead of time (#747),
// so that the first page of a new profile is protected and does not wait:
//
//   summit-prepare-lists RESOURCES OUT
//
// RESOURCES is resources/content-blocker, OUT a folder it makes: the groups'
// keys (settings.json) and the compiled lists (Store/), as
// ContentBlockerPlatform::PreparedLists() wants them. The engine's file
// format is the same on every platform Summit has (64-bit, little-endian), so
// the lists made here serve them all. A list the engine cannot use, or one
// older than the browser's own, is compiled again after the start as before.
#include "core/ContentBlockerService.h"

#include <glib.h>
#include <wpe/webkit.h>

#include <cstdio>
#include <fstream>
#include <iterator>

// The engine's, without a header (as common/Protections.cpp).
extern "C" {
typedef void (*WebKitSummitContentRuleListReadyFunc)(guint64 request, const char* error, gint64 size, double seconds, gpointer userData);
void webkit_summit_content_blocker_compile(const char* storePath, const char* identifier, const char* sourcePath, guint64 request,
    WebKitSummitContentRuleListReadyFunc, gpointer userData);
void webkit_summit_content_blocker_look_up(const char* storePath, const char* identifier, guint64 request,
    WebKitSummitContentRuleListReadyFunc, gpointer userData);
void webkit_summit_content_blocker_remove(const char* storePath, const char* identifier);
}

namespace {

namespace fs = std::filesystem;
using summit::ContentBlockerService;

class Platform final : public summit::ContentBlockerPlatform {
public:
    explicit Platform(fs::path resources)
        : fResources(std::move(resources))
    {
    }
    bool Supported() const override { return true; }
    void Compile(const std::string& store, const std::string& identifier, const std::string& sourcePath, uint64_t request) override
    {
        webkit_summit_content_blocker_compile(store.c_str(), identifier.c_str(), sourcePath.c_str(), request, Ready, nullptr);
    }
    void LookUp(const std::string& store, const std::string& identifier, uint64_t request) override
    {
        webkit_summit_content_blocker_look_up(store.c_str(), identifier.c_str(), request, Ready, nullptr);
    }
    void Remove(const std::string& store, const std::string& identifier) override
    {
        webkit_summit_content_blocker_remove(store.c_str(), identifier.c_str());
    }
    void SetActive(const std::vector<std::string>&) override { }
    std::string BuiltInText(const std::string& name) override
    {
        const char* type = name == "scriptlets" || name == "redirects" ? ".json" : name == "procedural" || name == "picker" || name == "generic" ? ".js" : ".txt";
        std::ifstream file(fResources / (name + type), std::ios::binary);
        return { std::istreambuf_iterator<char>(file), { } };
    }
    // The lists every system has; regional ones come with the profile.
    std::vector<std::string> Languages() override { return { "en" }; }
    Download Fetch(const std::string&, const std::string&, const std::string&, bool, const std::atomic<bool>&, std::string& error) override
    {
        error = "nothing is downloaded here";
        return { };
    }

private:
    static void Ready(guint64 request, const char* error, gint64 size, double seconds, gpointer)
    {
        ContentBlockerService::Shared().EngineAnswered(request, error ? error : "", size, seconds);
    }
    fs::path fResources;
};

}

int main(int argc, char** argv)
{
    std::error_code code;
    if (argc != 3 || !fs::exists(fs::path(argv[1]) / "easylist.txt", code)) {
        std::fprintf(stderr, "usage: summit-prepare-lists RESOURCES OUT\n");
        return 2;
    }
    const auto out = fs::absolute(argv[2]);
    if (fs::exists(out, code)) {
        std::fprintf(stderr, "summit-prepare-lists: %s exists\n", out.c_str());
        return 2;
    }
    fs::create_directories(out, code);
    // Sets the engine up; starts no process.
    webkit_web_context_get_default();
    auto& service = ContentBlockerService::Shared();
    service.SetPlatform(std::make_unique<Platform>(argv[1]));
    service.Start(out, summit::contentblocker::Level::Standard);
    // Ready once every group was compiled, or one failed.
    GMainLoop* loop = g_main_loop_new(nullptr, FALSE);
    static int waited;
    g_timeout_add(100, [](gpointer loop) -> gboolean {
        if (!ContentBlockerService::Shared().ListsReady() && ++waited < 10 * 60 * 15) return G_SOURCE_CONTINUE;
        g_main_loop_quit(static_cast<GMainLoop*>(loop));
        return G_SOURCE_REMOVE;
    }, loop);
    g_main_loop_run(loop);
    const auto status = service.CurrentStatus();
    const bool ready = service.ListsReady() && status.active && status.error.empty();
    service.Stop();
    g_main_loop_unref(loop);
    if (!ready || !ContentBlockerService::FinishPrepared(out)) {
        std::fprintf(stderr, "summit-prepare-lists: the lists were not compiled%s%s\n", status.error.empty() ? "" : ": ", status.error.c_str());
        fs::remove_all(out, code);
        return 1;
    }
    return 0;
}
