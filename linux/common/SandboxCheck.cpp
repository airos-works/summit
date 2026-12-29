// Summit for Linux: can bubblewrap make a sandbox here (SandboxCheck.h)?
#include "SandboxCheck.h"

#include "SandboxAdvice.h"
#include "core/LogText.h"

#include <glib.h>

#include <chrono>
#include <cstdlib>
#include <future>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

namespace summit::desktop {

namespace {

// A bubblewrap that answers nothing is not one that fails: the engine goes on as before.
constexpr auto kPatience = std::chrono::seconds(10);

std::optional<std::future<SandboxProblem>> sAnswer;

// The system's, else the one an AppImage carries, as the engine looks for them (WTF::bubblewrapExecutable()). Empty: none.
std::string Helper(const char* name)
{
    const std::string system = std::string("/usr/bin/") + name;
    if (g_file_test(system.c_str(), G_FILE_TEST_IS_EXECUTABLE))
        return system;
    g_autofree char* program = g_file_read_link("/proc/self/exe", nullptr);
    if (!program)
        return { };
    g_autofree char* bin = g_path_get_dirname(program);
    g_autofree char* prefix = g_path_get_dirname(bin);
    g_autofree char* carried = g_build_filename(prefix, "libexec", "wpe-webkit-2.0", name, nullptr);
    return g_file_test(carried, G_FILE_TEST_IS_EXECUTABLE) ? carried : std::string();
}

int Setting(const char* path)
{
    g_autofree char* text = nullptr;
    return g_file_get_contents(path, &text, nullptr, nullptr) ? atoi(text) : -1;
}

SandboxProblem Ask()
{
    SandboxSystem system;
    const auto bubblewrap = Helper("bwrap"), proxy = Helper("xdg-dbus-proxy");
    system.bubblewrap = !bubblewrap.empty();
    system.dbusProxy = !proxy.empty();
    system.appImage = g_getenv("APPIMAGE");
    system.userNamespaceClone = Setting("/proc/sys/kernel/unprivileged_userns_clone");
    system.maxUserNamespaces = Setting("/proc/sys/user/max_user_namespaces");
    system.appArmorRestricts = Setting("/proc/sys/kernel/apparmor_restrict_unprivileged_userns");
    if (bubblewrap.empty())
        return { "bubblewrap (/usr/bin/bwrap) is not installed", SandboxAdvice("", system) };
    if (proxy.empty())
        return { "xdg-dbus-proxy (/usr/bin/xdg-dbus-proxy) is not installed", SandboxAdvice("", system) };

    // Only what every sandbox of the engine has: what fails here fails there. The program in it is the first one the
    // engine starts in a sandbox.
    std::vector<std::string> arguments { bubblewrap, "--unshare-uts", "--unshare-pid", "--unshare-ipc", "--new-session",
        "--dev", "/dev", "--proc", "/proc", "--tmpfs", "/tmp", "--ro-bind", "/etc", "/etc" };
    // The web processes'; not while a remote inspector may reach them.
    if (!g_getenv("WEBKIT_INSPECTOR_SERVER") && !g_getenv("WEBKIT_INSPECTOR_HTTP_SERVER"))
        arguments.push_back("--unshare-net");
    for (const char* folder : { "/lib", "/usr/lib", "/usr/local/lib", "/lib64", "/usr/lib64", "/usr/local/lib64" })
        arguments.insert(arguments.end(), { "--ro-bind-try", folder, folder });
    if (const char* libraries = g_getenv("LD_LIBRARY_PATH"); libraries && *libraries) {
        g_auto(GStrv) folders = g_strsplit(libraries, ":", -1);
        for (char** folder = folders; *folder; ++folder)
            if (**folder)
                arguments.insert(arguments.end(), { "--ro-bind-try", *folder, *folder });
        // Where bubblewrap is setuid, it drops the variable.
        arguments.insert(arguments.end(), { "--setenv", "LD_LIBRARY_PATH", libraries });
    }
    arguments.insert(arguments.end(), { "--ro-bind", proxy, proxy, "--", proxy, "--version" });
    std::vector<char*> argv;
    for (auto& argument : arguments)
        argv.push_back(argument.data());
    argv.push_back(nullptr);

    g_autofree char* written = nullptr;
    g_autoptr(GError) error = nullptr;
    int status = 0;
    if (g_spawn_sync(nullptr, argv.data(), nullptr, G_SPAWN_STDOUT_TO_DEV_NULL, nullptr, nullptr, nullptr, &written, &status, &error)
        && g_spawn_check_wait_status(status, &error))
        return { };
    std::string reason = written ? g_strstrip(written) : "";
    if (reason.empty())
        reason = error ? error->message : "bubblewrap failed";
    g_autofree char* valid = g_utf8_make_valid(reason.c_str(), -1);
    reason = valid;
    return { reason, SandboxAdvice(reason, system) };
}

std::future<SandboxProblem> Asked()
{
    // A thread of its own: a future of std::async() would wait for it at the end.
    auto promise = std::make_shared<std::promise<SandboxProblem>>();
    auto answer = promise->get_future();
    std::thread([promise] { promise->set_value(Ask()); }).detach();
    return answer;
}

bool SandboxIsOff()
{
    const char* disabled = g_getenv("WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS"); // (only with --testing: GateSandboxSwitches())
    return disabled && g_strcmp0(disabled, "0");
}

} // namespace

std::string SandboxProblem::details() const
{
    return std::string(kSandboxProblemTitle) + ".\n" + reason + "\n\n" + advice + "\n";
}

void BeginSandboxCheck()
{
    if (!SandboxIsOff())
        sAnswer = Asked();
}

SandboxProblem CheckSandbox()
{
    if (SandboxIsOff())
        return { };
    auto answer = sAnswer ? std::move(*sAnswer) : Asked();
    sAnswer.reset();
    if (answer.wait_for(kPatience) != std::future_status::ready)
        return { };
    return answer.get();
}

bool WaitForSandbox(const std::function<bool(const SandboxProblem&)>& show)
{
    while (auto problem = CheckSandbox()) {
        g_printerr("%s: %s\n%s\n", log::Plain(kSandboxProblemTitle), log::Plain(problem.reason), log::Plain(problem.advice));
        if (!show(problem))
            return false;
    }
    return true;
}

} // namespace summit::desktop
