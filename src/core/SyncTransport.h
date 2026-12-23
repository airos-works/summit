#pragma once
#include "CloudSync.h"
#include <nlohmann/json.hpp>
#include <atomic>
#include <functional>
#include <optional>
#include <set>
#include <vector>

namespace summit::sync {
// How the helper reaches the storage (src/rclone/network.go). A value that it
// cannot use ends the sync, it never goes another way instead.
struct HelperNetwork {
    // Shown instead of a sync, for a setting that the helper cannot follow.
    std::string refuse;
    // "http://", "https://" or "socks5://" with host and port, or empty for no
    // proxy. A SOCKS proxy looks the names up.
    std::string proxy, proxyUser, proxyPassword;
    // Host names and addresses that go without it, with what is under a name.
    std::vector<std::string> direct;
    // DNS over HTTPS for names that no proxy looks up, and the server's own
    // addresses; empty for the system's DNS.
    std::string dns;
    std::vector<std::string> dnsAddresses;
};
// Set once, before the first sync; asked on the sync's thread each time it
// connects, with the storage's hosts. Without it, or with nullopt, the helper
// follows its environment.
using HelperNetworkSource = std::function<std::optional<HelperNetwork>(const std::vector<std::string>& hosts)>;
void SetHelperNetworkSource(HelperNetworkSource);

class Transport {
public:
    using Session = std::map<std::string, std::string>;
    using Authorize = std::function<void(std::string url)>;
    using Refreshed = std::function<void(Session)>;
    Transport(const std::filesystem::path& executable, const std::atomic<bool>& cancelled, Authorize, Refreshed);
    ~Transport();
    Transport(const Transport&) = delete;
    Transport& operator=(const Transport&) = delete;

    void Open(const std::string& vault, const Connection& account, const Session& previous);
    std::set<std::string> List();
    std::string Read(const std::string& name);
    void Write(const std::string& name, const std::string& ciphertext);
    void Retire(const std::string& name);

private:
    struct Process;
    std::unique_ptr<Process> fProcess;
    nlohmann::json Request(nlohmann::json);
    Authorize fAuthorize;
    Refreshed fRefreshed;
};

struct SignInNeeded : std::runtime_error { using std::runtime_error::runtime_error; };
} // namespace summit::sync
