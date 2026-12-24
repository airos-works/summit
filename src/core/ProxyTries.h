#pragma once
// Whether a proxy takes a name and password, found out by one request (#882).
// Several of Summit's own requests start together; if each sent a wrong saved
// password, a proxy that counts refusals could lock the account. In memory
// only. Any thread.
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <string>

namespace summit::network {

class ProxyTries {
public:
    enum class Outcome { Works, Refused, Unclear };

    // Whether a request may send this account. The first one may, and says
    // with Done how it went; the others wait here for that. False: it was
    // refused, or no outcome came in time.
    bool Enter(const std::string& account, std::chrono::milliseconds wait = std::chrono::seconds(30))
    {
        std::unique_lock lock(fLock);
        const auto end = std::chrono::steady_clock::now() + wait;
        for (;;) {
            const auto [found, fresh] = fStates.try_emplace(account, State::Trying);
            if (fresh || found->second == State::Works) return true;
            if (found->second == State::Refused) return false;
            if (fChanged.wait_until(lock, end) == std::cv_status::timeout) {
                const auto now = fStates.find(account);
                return now != fStates.end() && now->second == State::Works;
            }
        }
    }
    // Unclear, as when the proxy cannot be reached: the next one tries.
    void Done(const std::string& account, Outcome outcome)
    {
        {
            std::lock_guard lock(fLock);
            if (outcome != Outcome::Unclear) fStates[account] = outcome == Outcome::Works ? State::Works : State::Refused;
            else if (const auto found = fStates.find(account); found != fStates.end() && found->second == State::Trying) fStates.erase(found);
        }
        fChanged.notify_all();
    }
    bool Works(const std::string& account) const
    {
        std::lock_guard lock(fLock);
        const auto found = fStates.find(account);
        return found != fStates.end() && found->second == State::Works;
    }
    // The person has typed one: everything may be tried again.
    void Forget()
    {
        {
            std::lock_guard lock(fLock);
            fStates.clear();
        }
        fChanged.notify_all();
    }

private:
    enum class State { Trying, Works, Refused };
    mutable std::mutex fLock;
    std::condition_variable fChanged;
    std::map<std::string, State> fStates;
};

} // namespace summit::network
