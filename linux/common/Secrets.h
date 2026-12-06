// Summit for Linux: sign-ins for HTTP authentication kept in the desktop's
// Secret Service (GNOME Keyring, KWallet), encrypted at rest and unlocked
// with the login (#487). libsecret is loaded when present (dlopen): without
// it the sign-in dialogs offer no "Remember".
#pragma once

#include <functional>
#include <string>

namespace summit::desktop {

struct HttpSignIn {
    std::string host;
    unsigned port = 0;
    std::string realm;
};

bool SecretsAvailable();
// The saved user name and password for the sign-in, answered on the main
// loop (empty when none, or the keyring is locked and the user did not
// unlock it).
void LookUpSignIn(const HttpSignIn&, std::function<void(const std::string& user, const std::string& password)>);
// Saves (or with an empty user, forgets) the sign-in, in the background.
void SaveSignIn(const HttpSignIn&, const std::string& user, const std::string& password);

} // namespace summit::desktop
