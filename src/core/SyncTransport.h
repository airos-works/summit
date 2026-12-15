#pragma once
#include "CloudSync.h"
#include <nlohmann/json.hpp>
#include <atomic>
#include <set>

namespace summit::sync {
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
