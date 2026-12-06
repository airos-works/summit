#include "UpdateCheck.h"

#include "core/ExtensionStoreDownload.h"
#include "core/UpdateCheck.h"

#include <glib.h>

#include <atomic>
#include <cctype>
#include <memory>
#include <thread>

namespace summit::desktop {

namespace {

std::string Run(const char* const* argv)
{
    char* out = nullptr;
    int status = 0;
    if (!g_spawn_sync(nullptr, const_cast<char**>(argv), nullptr,
            static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL), nullptr, nullptr, &out, nullptr, &status, nullptr))
        return { };
    std::string text = out ? out : "";
    g_free(out);
    if (!g_spawn_check_wait_status(status, nullptr))
        return { };
    while (!text.empty() && (text.back() == '\n' || text.back() == ' '))
        text.pop_back();
    return text;
}

// "summit-browser_0.1.0.git20261205.0543-1_amd64.deb" or
// "summit-browser-0.1.0.git20261205.0543-1.x86_64.rpm": the version.
std::string AssetVersion(const std::string& name)
{
#if defined(__x86_64__)
    const std::string deb = "_amd64.deb", rpm = ".x86_64.rpm";
#elif defined(__aarch64__)
    const std::string deb = "_arm64.deb", rpm = ".aarch64.rpm";
#else
    const std::string deb = "-", rpm = "-";
#endif
    std::string rest;
    if (name.starts_with("summit-browser_") && name.ends_with(deb))
        rest = name.substr(15, name.size() - 15 - deb.size());
    else if (name.starts_with("summit-browser-") && name.ends_with(rpm) && name.size() > 15 && std::isdigit(static_cast<unsigned char>(name[15])))
        rest = name.substr(15, name.size() - 15 - rpm.size());
    else
        return { };
    // Without the package release ("-1").
    if (auto dash = rest.rfind('-'); dash != std::string::npos)
        rest.resize(dash);
    return rest;
}

} // namespace

std::string InstalledPackageVersion()
{
    // Only for Summit as the packages install it.
    if (!g_file_test("/opt/summit/bin/summit", G_FILE_TEST_EXISTS))
        return { };
    std::string version;
    auto found = [](const char* program) {
        g_autofree char* path = g_find_program_in_path(program);
        return path != nullptr;
    };
    if (found("dpkg-query")) {
        const char* argv[] = { "dpkg-query", "-W", "-f=${Version}", "summit-browser", nullptr };
        version = Run(argv);
    }
    if (version.empty() && found("rpm")) {
        const char* argv[] = { "rpm", "-q", "--qf", "%{VERSION}", "summit-browser", nullptr };
        version = Run(argv);
        if (version.find(' ') != std::string::npos) // "package summit-browser is not installed"
            version.clear();
    }
    if (auto dash = version.rfind('-'); dash != std::string::npos)
        version.resize(dash);
    return version;
}

void CheckForLinuxUpdate(const std::string& installed,
    std::function<void(const std::string& version, const std::string& page, const std::string& error)> answer)
{
    struct Result {
        std::function<void(const std::string&, const std::string&, const std::string&)> answer;
        std::string version, page, error;
    };
    auto* result = new Result { std::move(answer), { }, { }, { } };
    std::thread([installed, result] {
        static const std::atomic<bool> never { false };
        std::string text, error;
        long status = 0;
        if (summit::FetchStoreText("https://api.github.com/repos/airos-works/summit/releases/tags/latest-linux", 4u << 20, never, text, error,
                &status)) {
            if (auto release = summit::ParseRelease(text, error)) {
                std::string newest;
                for (const auto& asset : release->assets) {
                    std::string version = AssetVersion(asset.name);
                    if (!version.empty() && (newest.empty() || summit::NaturalCompare(version, newest) > 0))
                        newest = version;
                }
                if (!newest.empty() && summit::NaturalCompare(newest, installed) > 0) {
                    result->version = newest;
                    result->page = release->htmlURL.empty() ? "https://github.com/airos-works/summit/releases/tag/latest-linux" : release->htmlURL;
                }
            }
        }
        result->error = error;
        g_idle_add_once([](gpointer data) {
            std::unique_ptr<Result> result(static_cast<Result*>(data));
            if (result->answer)
                result->answer(result->version, result->page, result->error);
        }, result);
    }).detach();
}

} // namespace summit::desktop
