# Saved passwords, cards and passkeys

Issues #67, #149, #111 (saving), #420 (encryption at rest), #421 (asking for
the user), #423 (password health).

## Using a personal drive

[Summit Sync](sync.md) offers separate switches for saved website
passwords and eligible Summit passkeys. Both start off. Payment cards
stay local. The sync password protects the vault on the drive. The
primary password described below protects secrets on air/OS or Haiku.
Unlocking one does not unlock the other. Choosing to share a sync vault
also shares any saved sign-ins it contains.

## Where they are

Summit keeps saved passwords, payment card numbers and its passkeys' private
keys in the Haiku key store (keystore_server), in the keyrings "Summit",
"Summit cards" and "Summit passkeys". keystore_server does not encrypt its
database (`~/config/settings/system/keystore/keystore_database`), so Summit
seals every secret before it gets there (`src/ui/SecretVault.{h,cpp}`):

- AES-256-GCM under one random 256-bit data key, with the record as
  associated data ("password\n<origin>\n<user>", "card\n<id>",
  "passkey\n<rp id>\n<credential id>"): a sealed value copied into another
  site's record does not open. Sealed values start with `summit-sealed:1:`.
- What stays readable: the site and user name of a password (the key store's
  identifiers), a card's name, expiry, brand and last four digits, a passkey's
  account names. That is what the lists show without asking.
- The data key is the generic key "summit-vault" in the "Summit" keyring.
  Records that older versions stored in the clear are sealed at the next start.

The first use of a keyring makes the key store ask whether Summit may use it,
once for each kind of access. Its window opens behind Summit's, so
`src/ui/WatchedKeyStore` looks for it while a call waits, brings it to the
front, once for each call, and says in the status bar that the key store waits
for an answer (#870).
It leaves the window where it is while another application is in front.

## Threat model

| | No primary password | Primary password |
|---|---|---|
| A copy of the key store database (backup, sync, stolen disk) | not protected: the data key is in the same database | protected: the data key is wrapped with a key derived from the password (Argon2id, 64 MiB, 3 passes; scrypt where OpenSSL has no Argon2) |
| Another program running as the user, reading the database | not protected | protected while it cannot get the password |
| Someone at the unlocked computer (Show, Export, filling cards) | asked to confirm with the fingerprint reader where one is enrolled; otherwise nothing stops them | asked for the fingerprint or the primary password (every 5 minutes at most) |
| A program reading Summit's memory, or a key logger | not protected | not protected |

Without a primary password the sealing still keeps secrets out of plain text
(a `grep` of the database, a tool that dumps keyrings), as Firefox does
without its primary password. A primary password is set in Preferences ›
Browsing › Passwords › Primary Password…; Summit asks for it once a session,
the first time a secret is needed (filling a password, a passkey, Show,
Export, AutoFill's cards). It cannot be recovered: forgetting it loses what is
saved. A TPM or secure element to seal the key to the machine, and a system
login password to derive it from, do not exist on air/OS yet.

Older Summit versions cannot read sealed records (they would fill
`summit-sealed:…`): going back to one needs the passwords exported first.

## Syncing sign-ins

[Summit Sync](sync.md) can back up saved website logins and eligible Summit
passkeys to your own drive. Both options start off. On air/OS, Haiku and
Linux they are available in the default profile, which uses the OS user's
shared keyrings. Unlock the local password store to sync sign-ins.
Payment cards and proxy passwords stay local.

Use a separate sync password. It protects the copy on the drive and the
local connection settings. The primary password continues to protect the
local key store. Neither password can reset the other. To share storage
with another person while keeping logins private, use different sync
usernames and passwords. A shared vault grants access to all its sign-ins.

## Asking for the user (#421)

`vault::RunWhenAllowed` is the one gate: Show Password, Export (which warns
before the file is written, and writes it 0600), filling a payment card, and
filling a password or using a passkey while the vault is locked. It uses the
fingerprint reader (air/OS fingerprint_server) when a finger is enrolled, the
primary password otherwise; a confirmation lasts five minutes. With neither,
Show, Export and card filling go on without a question: there is nothing to
check the user against. The gate's buttons wait 700 ms after it appears
(#433). Passwords are filled only from the native AutoFill list, after the
user picks an account (#440).

## Password health (#423)

- Preferences › Passwords › Check Passwords…: weak passwords (short, common,
  repeated or sequential characters, a common word with digits) and passwords
  used on more than one site, found on this computer
  (`src/core/PasswordHealth.cpp`). On request only, the same check asks Have I
  Been Pwned's range API (`api.pwnedpasswords.com/range/<5 hex>`, with
  `Add-Padding`): only the first 5 characters of each password's SHA-1 leave
  the computer. Never automatic, never from a private window.
- Look-alike sites: when a normal window goes to a site whose registrable
  domain is one letter or one look-alike character (0/o, 1/l, rn/m, vv/w, a
  hyphen) away from a site the user visited at least three times, a notice
  says so and offers to go to the real one. Computed from the history only.
- Not done: the reuse alert (a salted hash of saved passwords, warning when
  one is typed on another site) and Unicode confusables in IDN names.

## Testing

`SUMMIT_KEYRING_SUFFIX=-test` gives a test copy keyrings of its own ("Summit-test",
"Summit cards-test", "Summit passkeys-test", in the app and the engine), so that
it never seals or reads the user's.
