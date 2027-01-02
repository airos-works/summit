// Summit for Linux: the fingerprint reader as the confirmation of a passkey,
// as air/OS's fingerprint_server is (docs/webauthn-passkeys.md, Fingerprint):
// fprintd over D-Bus (the system bus; SUMMIT_FPRINT_SESSION_BUS=1 uses the
// session bus, for tests). The reader counts only when it knows a finger of
// the user. Main loop only.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

typedef struct _GDBusConnection GDBusConnection;

namespace summit::desktop {

class Fingerprint {
public:
    enum class Event {
        Match, // a finger the reader knows: the user is verified
        NoMatch, // a finger it does not know (detail: tries left)
        Retry, // lift the finger and touch again
        GaveUp, // five unknown fingers, or ten minutes: offer Try Again
        Failed, // the reader cannot be used (detail: why)
    };
    using Listener = std::function<void(Event, int triesLeft)>;

    static Fingerprint& shared();

    // Whether a reader knows a finger of the user, as last asked.
    bool available() const { return fAvailable; }
    // Whether a finger is how the user confirms: available, and
    // SUMMIT_PASSKEY_FINGERPRINT is not 0.
    bool confirms() const;

    // air/OS's vault::RunWhenAllowed (#421): before a secret is shown or
    // written out (Show Password, Export), the user confirms with a finger;
    // a confirmation lasts five minutes. Without a reader that knows a finger
    // there is nothing to check the user against and nothing is asked.
    bool confirmationNeeded() const;
    void forgetConfirmation() { fConfirmed = 0; }
    // Waits (two minutes at most) for a finger: status gets what to show,
    // done whether a known finger came (false after five unknown ones or
    // when the reader cannot be used; neither is called after stop()).
    void confirmUser(std::function<void(const std::string& status)>, std::function<void(bool confirmed)>);
    // Asks fprintd again; done gets the answer (on the main loop).
    void refresh(std::function<void(bool available)> done);

    // Claims the reader and waits for fingers; the listener hears until
    // Match, GaveUp (five unknown fingers, or giveUpSeconds) or Failed, or
    // stop(). Stops an earlier verification.
    void verify(Listener, unsigned giveUpSeconds = 600);
    void stop();
    bool verifying() const { return static_cast<bool>(fListener); }

private:
    Fingerprint() = default;
    GDBusConnection* bus();
    void started(unsigned generation, const std::string& device);
    unsigned fGiveUpSeconds = 600;
    void status(const std::string& result, bool done);
    void restart();
    void finish(Event, int triesLeft = 0);

    bool fAvailable = false;
    unsigned fGeneration = 0;
    Listener fListener;
    std::string fDevice;
    unsigned fSignal = 0;
    unsigned fTimeout = 0;
    int fUnknown = 0;
    int64_t fConfirmed = 0; // g_get_monotonic_time() of the last known finger for confirmUser
};

} // namespace summit::desktop
