// What the sync helper is given about the network. A script stands in for the
// helper: it keeps the first request and answers as the helper does.
#include "core/SyncTransport.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace summit::sync;

namespace {
int failures = 0;

void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}
}

int main()
{
    const auto folder = fs::temp_directory_path() / ("summit-sync-network-" + std::to_string(getpid()));
    fs::create_directories(folder);
    const auto helper = folder / "helper", kept = folder / "request", answer = folder / "answer";
    // On Haiku the helper gets the number of its socket, elsewhere the socket as its input and output.
    // Without a request it ends at once: it must not keep an empty one.
    std::ofstream(helper) << "#!/bin/sh\n[ $# = 0 ] || exec <&$1 >&$1\nread -r line || exit\nprintf '%s' \"$line\" > '" << kept.string() << "'\ncat '" << answer.string() << "'\nread -r line\n";
    fs::permissions(helper, fs::perms::owner_all);

    // The error text, and the request in sent (null when none was sent).
    nlohmann::json sent;
    auto open = [&](const Connection& account, const Transport::Session& session = {}, const std::string& reply = R"({"session":{"url":"x"}})") {
        fs::remove(kept);
        std::ofstream(answer) << reply << "\n";
        std::string error;
        try {
            const std::atomic<bool> cancelled { false };
            Transport transport(helper, cancelled, [](std::string) {}, [](Transport::Session) {});
            transport.Open(std::string(64, 'a'), account, session);
        } catch (const std::exception& failure) {
            error = failure.what();
        }
        std::ifstream file(kept);
        sent = file ? nlohmann::json::parse(std::string(std::istreambuf_iterator<char>(file), {}), nullptr, false) : nlohmann::json();
        return error;
    };
    Connection dav;
    dav.provider = "webdav";
    dav.url = "https://cloud.example.org:8443/dav?x";
    dav.account = "someone";
    dav.password = "for-the-storage";

    Expect(open(dav).empty() && sent.is_object() && !sent.contains("network"), "nothing about the network without a source");

    std::vector<std::string> asked;
    std::optional<HelperNetwork> network;
    SetHelperNetworkSource([&](const std::vector<std::string>& hosts) { asked = hosts; return network; });
    Expect(open(dav).empty() && !sent.contains("network"), "nothing when the source gives nothing");
    Expect(asked == std::vector<std::string> { "cloud.example.org" }, "a folder's host");

    network = HelperNetwork {};
    Expect(open(dav).empty() && sent["network"] == nlohmann::json::object(), "no proxy and the system's DNS, whatever the environment says");

    network->proxy = "socks5://127.0.0.1:1080";
    network->proxyUser = "me";
    network->proxyPassword = "for-the-proxy";
    network->direct = { "cloud.example.org" };
    network->dns = "https://dns.example/dns-query";
    network->dnsAddresses = { "192.0.2.1", "2001:db8::1" };
    Expect(open(dav).empty() && sent["network"] == nlohmann::json({ { "proxy", "socks5://127.0.0.1:1080" }, { "proxyUser", "me" },
        { "proxyPassword", "for-the-proxy" }, { "direct", { "cloud.example.org" } }, { "dns", "https://dns.example/dns-query" },
        { "dnsAddresses", { "192.0.2.1", "2001:db8::1" } } }), "all values, the password in a field of its own");

    Expect(open(dav, { { "url", "https://[2001:db8::5]:8443/dav" } }).empty() && asked == std::vector<std::string> { "2001:db8::5" }, "a kept session's host");
    dav.url = "https://plain.example.org";
    open(dav);
    Expect(asked == std::vector<std::string> { "plain.example.org" }, "a host alone");
    Connection drive;
    drive.provider = "drive";
    open(drive);
    Expect(asked.size() == 2 && asked[0] == "www.googleapis.com", "a provider's hosts");

    auto error = open(dav, {}, R"({"error":"proxy"})");
    Expect(error.find("through the proxy") != error.npos && error.find("for-the-proxy") == error.npos, "the proxy's fault is said, without its password");
    error = open(dav, {}, R"({"error":"network"})");
    Expect(error.find("proxy or secure DNS") != error.npos, "values that the helper cannot use");

    network->refuse = "Sync cannot follow a proxy script.";
    Expect(open(dav) == network->refuse && sent.is_null(), "refused with the given text, and nothing was sent");
    SetHelperNetworkSource({});
    Expect(open(dav).empty() && !sent.contains("network"), "no source again");

    fs::remove_all(folder);
    if (failures) return 1;
    std::cout << "sync network tests passed\n";
    return 0;
}
