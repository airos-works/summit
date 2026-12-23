#pragma once

#include "CloudSync.h"
#include <mutex>
#include <string_view>

namespace summit::sync {

// For ports without an existing Summit keyring. The OS protects the
// entire file using a device-local key (Android Keystore or Windows DPAPI).
// No API for importing other applications' passwords or passkeys.
struct LocalPasskey {
    Passkey data;
    bool eligible = false, backedUp = false;
    bool operator==(const LocalPasskey&) const = default;
};

// Metadata for the native removal UI. Never give a credential to the
// screen that lists or removes it. An empty ID denotes a password.
struct SignInSummary {
    std::string site, user, id;
    bool eligible = false, backedUp = false;
    int64_t created = 0; // microseconds since the epoch
};

class LocalSignIns final {
public:
    // false on any failure, including a missing key or a locked device.
    using Protect = std::function<bool(bool seal, std::string_view input, std::string& output)>;
    LocalSignIns(std::filesystem::path path, Protect protect);

    bool Read(uint32_t categories, Secrets&);
    bool Replace(uint32_t categories, const Secrets& expected, const Secrets& after);
    bool Summaries(std::vector<SignInSummary>&);
    bool Forget(const SignInSummary&);
    bool List(std::vector<LocalPasskey>&);
    bool Put(const LocalPasskey&);
    bool Remove(const std::string& site, const std::string& id);
    bool LoginsFor(const std::string& origin, std::vector<Login>&);
    bool Save(const Login&);
    // Many at once (an import), in one write. An account that is there
    // already keeps its password: `kept`. Those no store takes are `refused`.
    struct Added { size_t added = 0, kept = 0, refused = 0; };
    bool Add(const std::vector<Login>&, Added&);
    bool Forget(const std::string& origin, const std::string& user);

private:
    struct Data {
        std::vector<Login> logins;
        std::vector<LocalPasskey> keys;
        ~Data();
        Secrets Selected(uint32_t) const;
    };
    bool Load(Data&);
    bool Write(const Data&);
    std::mutex fMutex;
    std::filesystem::path fPath;
    Protect fProtect;
    bool fOpened = false;
};
}
