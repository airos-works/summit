#pragma once
// The privacy self-test (#473): summit:privacy-test checks Summit's own
// protections against a test server inside Summit, on the loopback interface
// only, as two sites (http://127.0.0.1:PORT and http://localhost:PORT). The
// tab goes through five pages, top-level on one site and then the other:
// Global Privacy Control, tracking parameters removed from links, referrers,
// third-party cookies, storage and cache partitioning, fingerprinting noise
// and reduced values, WebRTC addresses. No other computer is contacted.
// The MCP tool privacy_test runs it and returns Results().
// No engine or BeAPI types: the host tests run it.
#include "McpHttp.h"
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace summit::privacytest {
constexpr const char* kPage = "summit:privacy-test";

// What the window's settings say, for "expected" (a check of a protection
// that is off is reported as off, not as a failure).
struct Settings {
    bool privateWindow = false;
    bool gpc = true;
    bool preventCrossSiteTracking = true;
    bool partition = true;
    bool removeTrackingParameters = true;
    bool fingerprinting = true;
    std::string webrtcPolicy = "default_public_and_private_interfaces";
    bool bundledLiberation = false;
};

class Run {
public:
    Run(Settings settings, std::string token, uint16_t port);
    // The first page (site A).
    std::string StartURL() const;
    // The test server's answer to a request (mcp::HttpOptions::handler).
    std::string Respond(const mcp::HttpRequest& request, bool& keepAlive);
    bool Finished() const;
    // {"finished", "checks": [{"id", "name", "status": protected|exposed|off|info|untested,
    //  "expected", "detail"}], "failures": [ids exposed where the setting is on], "untested": [...]}
    nlohmann::json Results() const;
    std::string SiteA() const;
    std::string SiteB() const;

private:
    struct Record {
        char site;
        std::string path, query;
        std::map<std::string, std::string> headers;
    };
    std::string Page(char site, const std::string& step) const;
    std::string ResultsPage() const;
    nlohmann::json ResultsLocked() const;
    Settings fSettings;
    std::string fToken;
    uint16_t fPort;
    mutable std::mutex fLock;
    std::vector<Record> fRecords;
    std::map<std::string, nlohmann::json> fReports;
    unsigned fCacheHits = 0;
    bool fFinished = false;
};

// The test server: one run at a time, on 127.0.0.1 and a port of the
// system's choosing, with a random path; it stops a minute after its run
// finished, or after ten minutes, or when the next run starts.
class Service {
public:
    static Service& Shared();
    // Starts a run; its first page, or empty (and error) when the server
    // could not start.
    std::string Start(const Settings& settings, std::string* error = nullptr);
    std::shared_ptr<Run> Current() const;

private:
    void StopIfStill(const std::shared_ptr<Run>& run);
    mutable std::mutex fLock;
    std::unique_ptr<mcp::HttpServer> fServer;
    std::shared_ptr<Run> fRun;
};
}
