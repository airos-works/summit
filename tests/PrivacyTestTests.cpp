// The privacy self-test's server and verdicts (#473), without a browser:
// the requests a protected and an unprotected browser would make.
#include "core/PrivacyTest.h"
// Release builds define NDEBUG, which would turn every check below off.
#undef NDEBUG
#include <cassert>
#include <cstdio>

using namespace summit;
using json = nlohmann::json;

static std::string Get(privacytest::Run& run, const std::string& host, const std::string& path, std::map<std::string, std::string> headers = { },
    const std::string& method = "GET", const std::string& body = { })
{
    mcp::HttpRequest request;
    request.method = method;
    request.path = path.substr(0, path.find('?'));
    if (path.find('?') != std::string::npos) request.query = path.substr(path.find('?') + 1);
    request.body = body;
    request.headers = std::move(headers);
    request.headers["host"] = host;
    bool keepAlive = true;
    return run.Respond(request, keepAlive);
}

static json Simulate(bool protectedBrowser)
{
    privacytest::Settings settings;
    privacytest::Run run(settings, "tok", 4000);
    const std::string a = "127.0.0.1:4000", b = "localhost:4000";
    std::map<std::string, std::string> gpc;
    if (protectedBrowser) gpc["sec-gpc"] = "1";
    assert(run.StartURL() == "http://127.0.0.1:4000/tok/start");
    // Wrong token, wrong host: nothing.
    assert(Get(run, a, "/other/start").find("404") != std::string::npos);
    assert(Get(run, "example.com:4000", "/tok/start").find("404") != std::string::npos);
    assert(Get(run, a, "/tok/start", gpc).find("data-token=\"tok\"") != std::string::npos);
    json fpA = {{"canvas", "aa"}, {"audio", "1"}, {"webgl", protectedBrowser ? "Apple Inc. / Apple GPU" : "NVIDIA / GTX"},
        {"fonts", protectedBrowser ? json::array() : json::array({"DejaVu Sans"})}, {"cores", protectedBrowser ? 8 : 16}, {"gpc", protectedBrowser}};
    json fpB = fpA;
    if (protectedBrowser) fpB["canvas"] = "bb", fpB["audio"] = "2";
    Get(run, a, "/tok/report?step=a", gpc, "POST", json({{"fp", fpA}, {"rtc", {{"available", true},
        {"addresses", protectedBrowser ? json::array({"abc.local"}) : json::array({"192.168.1.5"})}}}}).dump());
    auto referrer = gpc;
    referrer["referer"] = protectedBrowser ? "http://127.0.0.1:4000/" : "http://127.0.0.1:4000/tok/start";
    const std::string first = Get(run, b, protectedBrowser ? "/tok/first?keep=1" : "/tok/first?fbclid=summittest&gclid=summittest&keep=1", referrer);
    assert(first.find("Set-Cookie: summit_pt=first") != std::string::npos);
    assert(Get(run, b, "/tok/cache.js", gpc).find("max-age=600") != std::string::npos);
    Get(run, b, "/tok/report?step=b", gpc, "POST", json({{"fp", fpB}}).dump());
    Get(run, a, "/tok/third", gpc);
    if (protectedBrowser) Get(run, b, "/tok/cache.js", gpc);
    auto cookie = gpc;
    if (!protectedBrowser) cookie["cookie"] = "summit_pt=first";
    Get(run, b, "/tok/frame", cookie);
    Get(run, b, "/tok/pixel.gif", cookie);
    Get(run, b, "/tok/report?step=frame", gpc, "POST", json({{"cookie", ""}, {"local", protectedBrowser ? json() : json("first")}, {"database", json()}}).dump());
    Get(run, b, "/tok/report?step=third", gpc, "POST", json({{"cors", "ok"}}).dump());
    Get(run, b, "/tok/report?step=check", gpc, "POST", json({{"local", "first"}, {"third", json()}}).dump());
    assert(!run.Finished());
    const std::string done = Get(run, a, "/tok/done", gpc);
    assert(run.Finished());
    assert(done.find("Privacy test") != std::string::npos);
    return run.Results();
}

int main()
{
    for (bool bundled : {false, true}) {
        privacytest::Settings settings;
        settings.bundledLiberation = bundled;
        privacytest::Run run(settings, "tok", 4000);
        const auto page = Get(run, "127.0.0.1:4000", "/tok/start");
        assert((page.find("data-liberation=\"1\"") != std::string::npos) == bundled);
    }
    const json good = Simulate(true);
    for (const auto& check : good["checks"])
        if (check["status"] != "info" && check["status"] != "protected") { std::printf("%s\n", check.dump().c_str()); assert(false); }
    assert(good["failures"].empty());
    const json bad = Simulate(false);
    const json expected = {"gpc", "link-parameters", "referrer", "third-party-cookies", "storage-partitioning", "cache-partitioning",
        "fingerprint-canvas", "fingerprint-audio", "fingerprint-webgl", "fingerprint-fonts", "fingerprint-cores", "webrtc"};
    if (bad["failures"] != expected) { std::printf("%s\n", bad["failures"].dump().c_str()); return 1; }
    std::printf("privacy test: ok\n");
    return 0;
}
