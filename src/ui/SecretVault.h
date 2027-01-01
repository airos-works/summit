#pragma once
#include <Message.h>
#include <Messenger.h>
#include <functional>
#include <string>
#include <string_view>

namespace summit {
// Saved passwords, card numbers and passkey secrets are encrypted before
// they reach the Haiku key store (#420), whose keystore_server keeps its
// database unencrypted. Each record is sealed with AES-256-GCM under one
// random data key, with the record's site and account as associated data (a
// sealed password moved to another site's record no longer opens).
//
// The data key is kept in the key store too (keyring "Summit", generic key
// "summit-vault"):
// - without a primary password, as it is: the records are no longer plain
//   text in the database, but anything that reads the database as the user
//   can also read the key. This is Firefox's and Chrome-on-Linux's position
//   without an OS keyring;
// - with a primary password, wrapped under a key derived from it with
//   Argon2id (64 MiB, 3 passes): a copied database, a backup, a stolen disk
//   or another program running as the user gets nothing without the
//   password. Summit asks for it once per session, the first time a secret
//   is needed.
// Not covered: a program that reads Summit's memory while it is unlocked, or
// one that watches the user type the primary password.
namespace vault {
// Register before WebKit can create a credential. No keyring access here.
void InstallEngineSealer();
// Reads the vault's state on a thread of its own (it may wait for the key
// store). Call once after showing the startup windows.
void Start();
// A primary password is set and has not been given in this session: secrets
// cannot be read or saved until Unlock.
bool Locked();
bool HasPrimaryPassword();
// Tries the primary password; on success the vault stays open until quit and
// records saved in the clear by older versions are sealed.
bool Unlock(const std::string& password);
// Called (on the unlocking thread) each time Unlock succeeds: Sync resumes
// with the keys the vault kept. Set once, before Start.
void OnUnlock(std::function<void()> unlocked);
// Sets, changes ("" removes) the primary password. The vault must be open.
// An error message, or empty.
std::string SetPrimaryPassword(const std::string& password);

// Seals a secret for the record named by context; "" when the vault is
// locked or failed (the caller must not store the secret then).
std::string Seal(std::string_view secret, std::string_view context);
// The secret, or false when sealed is not a sealed value, the vault is
// locked, or it does not open for this context.
bool Open(std::string_view sealed, std::string_view context, std::string& secret);
bool IsSealed(std::string_view value);

// The user was verified (fingerprint or primary password) in the last five
// minutes, so Show, Export and card filling do not ask again.
bool RecentlyConfirmed();
void NoteConfirmed();

// Asks for the user before a secret is shown, exported or filled (#421),
// and for the primary password when the vault is locked. On success target
// gets then; on cancel it gets cancel (when its what is not 0).
// confirmUser: verify the user even when the vault is open (fingerprint, or
// primary password; without either it goes on without asking). Otherwise
// only a locked vault asks.
void RunWhenAllowed(BMessenger target, const BMessage& then, const BMessage& cancel, const std::string& reason, bool confirmUser);

// Asks for the user now, also when that was done a moment ago: the fingerprint
// reader or the primary password, whichever comes first. Invalid when no
// primary password is set; a reader alone could go missing and leave no way in.
BMessenger AskForUser(BMessenger target, const BMessage& then, const std::string& reason);
// Brings that window to the front.
constexpr uint32 kShowQuestion = 'vtsq';
// What needs a primary password says so, or nothing: it can't be removed then.
void KeepPasswordFor(std::function<std::string()> why);

// Preferences › Passwords › Primary Password…
void ShowPrimaryPasswordWindow();
}

// The key store keyring base ("Summit", "Summit cards", "Summit passkeys")
// is named, with SUMMIT_KEYRING_SUFFIX (testing) after it: a test copy keeps
// its own keyrings and never touches the user's.
const char* KeyringName(const char* base);
}
