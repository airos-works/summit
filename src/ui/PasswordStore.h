#pragma once
#include <string>
#include <vector>

namespace summit {
// Saved website passwords (#67), kept in the Haiku key store
// (keystore_server) in the keyring "Summit": a password key per account,
// with the site's origin as its identifier and the account name as the
// secondary one, and the password sealed by SecretVault (#420). Nothing is
// written to the profile. The key store may ask
// the user to allow Summit, or to unlock the keyring.
struct SavedAccount {
    std::string origin, username, password;
    // The password is sealed (#420) and the vault is locked: password is "".
    bool locked = false;
};
namespace PasswordStore {
// Every saved account, or those of one origin ("https://host[:port]", or
// "proxy://host:port" for a proxy's, #329).
std::vector<SavedAccount> Accounts(const std::string& origin = {}, bool* complete = nullptr);
// Adds the account, or replaces its password. An error message, or empty.
std::string Save(const std::string& origin, const std::string& username, const std::string& password);
bool Remove(const std::string& origin, const std::string& username);
// Reuse hints (#423): the origins of saved accounts whose password may be
// this one, from short salted hashes kept beside them, for a vault that is
// locked (a few false matches; check the passwords themselves when the vault
// is open). NoteReuseHints brings the hints up to date from accounts read
// with the vault open (it adds missing ones and drops those of removed
// accounts). Both are slow (a key derivation each): not on a window thread.
std::vector<std::string> ReuseCandidates(const std::string& password);
void NoteReuseHints(const std::vector<SavedAccount>& accounts);
// CSV as Firefox and Chrome export it: url,username,password with a header
// line. Import returns how many accounts were added or changed.
std::string ExportCSV();
// Seals passwords that older versions saved in the clear; how many.
size_t SealLegacy();
size_t ImportCSV(const std::string& text, std::string& error);
}

// Passkeys of Summit's own WebAuthn authenticator (#111). The engine makes,
// keeps and uses them (WebAuthenticatorCoordinatorProxyHaiku.cpp), in the
// key store's keyring "Summit passkeys": a generic key per passkey, with the
// site (relying party ID) as its identifier and the credential ID in
// hexadecimal as the secondary one. Here they are only listed and removed;
// their private keys are never read.
struct SavedPasskey {
    std::string site, credential, userName, displayName;
    // The site no longer lists it (signalAllAcceptedCredentials): it is not
    // offered until the site lists it again.
    bool hidden = false;
};
namespace PasskeyStore {
std::vector<SavedPasskey> Passkeys();
// Seals the private keys and PRF secrets older versions kept in the clear
// (SecretVault.h, the engine's format); how many passkeys.
size_t SealLegacy();
bool Remove(const std::string& site, const std::string& credential);
}
}
