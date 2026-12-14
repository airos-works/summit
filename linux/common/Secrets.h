// Summit for Linux: sign-ins for HTTP authentication kept in the desktop's
// Secret Service (GNOME Keyring, KWallet), encrypted at rest and unlocked
// with the login (#487). libsecret is loaded when present (dlopen): without
// it the sign-in dialogs offer no "Remember".
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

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

// Sign-ins of web forms (Passwords.h), one keyring item per origin
// ("https://example.com", with a port when it is not the scheme's): its
// accounts, as a JSON list of {"user", "password"}.
struct FormLogin {
    std::string user, password;
};
// The accounts saved for the origin, answered on the main loop; available is
// false when there is no keyring to ask (no Secret Service, or the person
// left it locked).
void LookUpFormLogins(const std::string& origin, std::function<void(std::vector<FormLogin>, bool available)>);
// Saves the account for the origin (replacing the password of the same user),
// in the background.
void SaveFormLogin(const std::string& origin, const FormLogin&);

// Preferences' saved passwords (as air/OS's Preferences › Browsing ›
// Passwords): every account of every origin, sorted by origin, answered on
// the main loop; available is false when the keyring could not be asked
// (or libsecret is older than 0.19).
struct SavedFormLogin {
    std::string origin, user, password;
};
void ListFormLogins(std::function<void(std::vector<SavedFormLogin>, bool available)>);
// Removes the user's account of the origin (the keyring item goes with its
// last one), then calls done on the main loop.
void RemoveFormLogin(const std::string& origin, const std::string& user, std::function<void()> done);
// Saves accounts (an import), in one pass; done gets how many were new or
// changed.
void SaveFormLogins(std::vector<SavedFormLogin>, std::function<void(size_t saved)> done);

// Passkey records (Passkeys.h; the engine's authenticator keeps them here,
// as air/OS's keeps them in its key store): one keyring item each, by
// keyring name, relying party ID and credential ID (hexadecimal); the record
// is the engine's (a serialized GVariant), base64 in the item. Blocking: any
// thread but the main one. List returns false when the keyring could not be
// read (no Secret Service, it stayed locked, or libsecret is older than
// 0.19).
struct PasskeyRecord {
    std::string site, credential;
    std::vector<uint8_t> data;
};
bool ListPasskeyRecords(const std::string& keyring, std::vector<PasskeyRecord>&);
bool AddPasskeyRecord(const std::string& keyring, const PasskeyRecord&);
bool RemovePasskeyRecord(const std::string& keyring, const std::string& site, const std::string& credential);

} // namespace summit::desktop
