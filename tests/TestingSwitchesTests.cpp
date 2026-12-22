// The environment's test switches in a release install (#411).
#include "core/TestingSwitches.h"
#include "TestPosix.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
static char** Environment() { return *__p__environ(); }
#else
extern char** environ;
static char** Environment() { return environ; }
#endif
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)
int main()
{
    using namespace summit::testing;
    CHECK(IsTestingSwitch("SUMMIT_MCP") && IsTestingSwitch("SUMMIT_SAFE_BROWSING_PHISHING_FEED") && !IsTestingSwitch("SUMMIT_DIRECT_PRESENT"));
    CHECK(IsTestingSwitch("SUMMIT_LNA_PUBLIC_FOR_TESTING"));
    setenv("SUMMIT_MCP", "1", 1); setenv("SUMMIT_TRACKING_PREVENTION", "0", 1); setenv("SUMMIT_DIRECT_PRESENT", "1", 1);
    setenv("WEBKIT_EXEC_PATH", "/apps/Summit/lib/summit-webkit", 1);
    // A copy of its own: nothing changes.
    CHECK(GateEnvironment(false, false, Environment(), "/apps/Summit").empty() && getenv("SUMMIT_MCP"));
    // Release with --testing: kept and listed (not the bundle's own helpers).
    auto active = GateEnvironment(true, true, Environment(), "/apps/Summit");
    CHECK(active.size() == 2 && getenv("SUMMIT_MCP") && ActiveSwitches().size() == 2);
    // Release without: removed, except the other switches and the own helpers.
    setenv("WEBKIT_EXEC_PATH", "/tmp/evil", 1);
    GateEnvironment(true, false, Environment(), "/apps/Summit");
    CHECK(!getenv("SUMMIT_MCP") && !getenv("SUMMIT_TRACKING_PREVENTION") && !getenv("WEBKIT_EXEC_PATH") && getenv("SUMMIT_DIRECT_PRESENT"));
    CHECK(IgnoredSwitches().size() == 3);
    setenv("SUMMIT_GPU_PROCESS_WEBGL", "0", 1);
    setenv("SUMMIT_GPU_PROCESS_WEBGPU", "0", 1);
    setenv("WEBKIT_WEBGL_DISABLE_GBM", "1", 1);
    setenv("SUMMIT_SITE_ISOLATION", "1", 1);
    setenv("SUMMIT_TEST_POPUPS", "1", 1);
    const char* prefs = "UseGPUProcessForWebGL,webgpu,UseGPUProcessForWebGL,UseGPUProcessForWebGL,recognition";
    setenv("SUMMIT_PREF_OFF", prefs, 1);
    CHECK(GateEnvironment(true, true, Environment(), "/apps/Summit").size() == 6);
    CHECK(getenv("SUMMIT_SITE_ISOLATION") && getenv("SUMMIT_TEST_POPUPS"));
    CHECK(getenv("SUMMIT_PREF_OFF") && !std::strcmp(getenv("SUMMIT_PREF_OFF"), prefs));
    GateEnvironment(true, false, Environment(), "/apps/Summit");
    CHECK(!getenv("SUMMIT_GPU_PROCESS_WEBGL") && !getenv("SUMMIT_GPU_PROCESS_WEBGPU") && !getenv("WEBKIT_WEBGL_DISABLE_GBM"));
    CHECK(!getenv("SUMMIT_SITE_ISOLATION") && !getenv("SUMMIT_TEST_POPUPS"));
    CHECK(getenv("SUMMIT_PREF_OFF") && !std::strcmp(getenv("SUMMIT_PREF_OFF"), "webgpu,recognition"));
    setenv("SUMMIT_PREF_OFF", "UseGPUProcessForWebGL", 1);
    GateEnvironment(true, false, Environment(), "/apps/Summit");
    CHECK(!getenv("SUMMIT_PREF_OFF"));
    setenv("SUMMIT_PREF_OFF", "UseGPUProcessForWebGL2", 1);
    GateEnvironment(true, false, Environment(), "/apps/Summit");
    CHECK(getenv("SUMMIT_PREF_OFF") && IgnoredSwitches().empty());
    // The page scripts (#614): all without the switch, else those listed.
    CHECK(IsTestingSwitch("SUMMIT_PAGE_SCRIPTS"));
    unsetenv("SUMMIT_PAGE_SCRIPTS");
    CHECK(PageScriptEnabled("passwords") && PageScriptEnabled("pip"));
    setenv("SUMMIT_PAGE_SCRIPTS", "none", 1);
    CHECK(!PageScriptEnabled("passwords") && !PageScriptEnabled("none2"));
    setenv("SUMMIT_PAGE_SCRIPTS", "pip,passwords", 1);
    CHECK(PageScriptEnabled("passwords") && PageScriptEnabled("pip") && !PageScriptEnabled("pass") && !PageScriptEnabled("autofill"));
#ifndef _WIN32 // Windows has no empty variables.
    setenv("SUMMIT_PAGE_SCRIPTS", "", 1);
    CHECK(!PageScriptEnabled("pip") && !PageScriptEnabled(""));
#endif
    unsetenv("SUMMIT_PAGE_SCRIPTS");
    // The web process system call filter's log and deny-list modes (#486).
    setenv("SUMMIT_SECCOMP", "log", 1);
    GateEnvironment(true, false, Environment(), "/apps/Summit");
    CHECK(!getenv("SUMMIT_SECCOMP") && IgnoredSwitches().size() == 1);
    setenv("SUMMIT_SECCOMP", "deny-list", 1);
    GateEnvironment(true, true, Environment(), "/apps/Summit");
    CHECK(getenv("SUMMIT_SECCOMP") && !std::strcmp(getenv("SUMMIT_SECCOMP"), "deny-list"));
    unsetenv("SUMMIT_SECCOMP");
    if (!failures) std::puts("TestingSwitches OK");
    return failures ? 1 : 0;
}
