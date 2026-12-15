// Measure a single WebKit or JavaScriptCore context in a fresh process.
// Private commit and the resident working set answer different questions.
#include <windows.h>
#include <psapi.h>
#include <JavaScriptCore/JavaScript.h>
#include <WebKit/WKContext.h>
#include <WebKit/WKContextConfigurationRef.h>
#include <WebKit/WKPreferencesRef.h>
#include <WebKit/WKType.h>
#include <chrono>
#include <cstdio>
#include <cstring>

static bool memory(const char* stage)
{
    PROCESS_MEMORY_COUNTERS_EX counters {};
    if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof counters))
        return false;
    std::printf("%s: private %zu KiB, resident %zu KiB\n", stage,
        counters.PrivateUsage / 1024, counters.WorkingSetSize / 1024);
    return true;
}

static bool webKit()
{
    auto config = WKContextConfigurationCreate();
    auto context = WKContextCreateWithConfiguration(config);
    auto preferences = WKPreferencesCreate();
    bool ok = context && preferences && memory("WebKit context");
    WKRelease(preferences);
    WKRelease(context);
    WKRelease(config);
    return ok;
}

static bool javaScript()
{
    auto context = JSGlobalContextCreate(nullptr);
    if (!context || !memory("JavaScript context"))
        return false;
    auto script = JSStringCreateWithUTF8CString(R"js(
        (function() {
            let hash = 0;
            for (let n = 0; n < 160; ++n) {
                const items = Array.from({length: 4000}, (_, i) => ({
                    id: i, name: 'entry-' + i, price: (n * 41 - i) % 27
                }));
                items.sort((a, b) => a.price - b.price);
                hash += items.reduce((v, t) => v + t.id + t.name.length, 0);
            }
            return hash;
        }())
    )js");
    bool ok = true;
    for (unsigned i = 0; ok && i < 4; ++i) {
        JSValueRef failure = nullptr;
        auto start = std::chrono::steady_clock::now();
        auto result = JSEvaluateScript(context, script, nullptr, nullptr, 1, &failure);
        std::chrono::duration<double, std::milli> elapsed = std::chrono::steady_clock::now() - start;
        ok = !failure && result && JSValueIsNumber(context, result) && JSValueToNumber(context, result, nullptr) == 1285902400;
        std::printf("iteration %u: %.1f ms, checksum %s\n", i + 1, elapsed.count(), ok ? "ok" : "failed");
    }
    JSStringRelease(script);
    ok = ok && memory("After script");
    JSGlobalContextRelease(context);
    return ok;
}

int main(int argc, char** argv)
{
    if (argc != 2 || (std::strcmp(argv[1], "webkit") && std::strcmp(argv[1], "jsc"))) {
        std::fprintf(stderr, "Usage: ContextBench.exe webkit|jsc\n");
        return 2;
    }
    bool ok = memory("Loaded") && (!std::strcmp(argv[1], "webkit") ? webKit() : javaScript());
    return ok ? 0 : 1;
}
