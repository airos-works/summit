// Summit for Linux: sign-ins for HTTP authentication kept in the desktop's
// Secret Service (GNOME Keyring, KWallet), encrypted at rest and unlocked
// with the login (#487). libsecret is loaded when present (dlopen): without
// it the sign-in dialogs offer no "Remember".
#pragma once

#include "core/PaymentCards.h"
#include "core/CloudSync.h"

#include <wpe/webkit.h>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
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
// The same for a host and port whatever the realm, and only when the keyring
// is open: nobody is asked to unlock it. Blocks; on a thread of its own.
bool FindSignIn(const std::string& host, unsigned port, std::string& user, std::string& password);
// Saves (or with an empty user, forgets) the sign-in, in the background.
void SaveSignIn(const HttpSignIn&, const std::string& user, const std::string& password);
// Once the page has come with it (#882): one that is refused, which brings
// the question again, does not replace what was saved.
void SaveSignInWhenAccepted(WebKitAuthenticationRequest*, const HttpSignIn&, const std::string& user, const std::string& password);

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

// The same for another browser's (#726): an account that is saved already
// keeps its password. done gets how many were added, how many were there, and
// whether the keyring took them all.
void AddFormLogins(std::vector<SavedFormLogin>, std::function<void(size_t added, size_t kept, bool available)> done);
// The secrets a Chromium browser keeps in the Secret Service for its own
// passwords and cookies (application: "chrome", ...). The desktop asks the
// person to unlock the keyring. Worker thread only.
std::vector<std::string> ChromiumKeyringSecrets(const std::string& application);

// Worker-only access for the explicitly enabled sync categories. Reject
// partial lists, including keyrings that did not finish unlocking.
bool ReadSyncLogins(std::vector<sync::Login>&);
bool WriteSyncLogins(const std::vector<sync::Login>& expected, const std::vector<sync::Login>& replacement);
// Sync's Stores::readMark and writeMark (#961): kept in the keyring with the
// sign-ins, one for each profile directory, as another installation of Summit
// has the same sign-ins and syncs them for itself. Worker thread only.
bool ReadSyncMark(const std::string& profile, std::string& mark);
bool WriteSyncMark(const std::string& profile, const std::string& mark);

// Sync's Stores::protect: seals the unlocked vault's keys
// under a random key kept in the Secret Service for the profile directory
// (made at the first seal), so sync resumes after a restart without the
// sync password. Worker thread only (blocking; the keyring may ask to be
// unlocked). False without a Secret Service, when the keyring stays locked
// or the key is gone.
bool ProtectSyncKeys(const std::string& profile, bool seal, std::string_view in, std::string& out);
// The key and the mark go with their profile (#826). A profile that is restored from the
// Trash asks for the sync password again. Worker thread only; false when it
// may still be there (the keyring stays locked).
bool ForgetSyncKey(const std::string& profile);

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
bool ListPasskeyRecords(const std::string& keyring, std::vector<PasskeyRecord>&, bool requireComplete = false);
// Serializes compare and update with the engine's writes.
bool WithPasskeyRecords(const std::function<bool()>& update);
bool AddPasskeyRecord(const std::string& keyring, const PasskeyRecord&);
bool RemovePasskeyRecord(const std::string& keyring, const std::string& site, const std::string& credential);

// Payment cards for AutoFill (#149, as air/OS's "Summit cards" keyring): one
// keyring item each, by identifier, with its brand and last four digits
// beside it (what lists show); the secret is {"name", "number", "month",
// "year"}. The security code is never stored. Blocking: any thread but the
// main one. ListCards returns false when the keyring could not be read.
bool ListCards(std::vector<summit::AutoFillCard>&);
// Adds the card, or replaces the one with its identifier (one is made when
// it has none).
bool SaveCard(summit::AutoFillCard&);
bool RemoveCard(const std::string& id);
// The same for Preferences, answered on the main loop: the cards without
// their numbers (brand and last four digits kept), available false without a
// keyring; a card saved (false when the keyring refused it); one removed.
void ListCardsLater(std::function<void(std::vector<summit::AutoFillCard>, bool available)>);
void SaveCardLater(summit::AutoFillCard, std::function<void(bool saved)>);
void RemoveCardLater(const std::string& id, std::function<void()>);

} // namespace summit::desktop
