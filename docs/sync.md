# Summit Sync

Connect a Summit profile to one encrypted vault on your own Google Drive,
Proton Drive, WebDAV server or Nextcloud. Summit has no account server,
hosted storage, recovery service or copy of your sync password.

## Set up a device

1. Use a normal window and a writable profile. Open **Preferences → Sync**
   on air/OS, Haiku or GNOME. On KDE, open **Settings → Configure Summit →
   Sync**. On air/OS Mobile and Android, open **Settings → Sync**.
   On Windows, use **Settings → Summit Sync**. On Mac, iPhone and iPad,
   use **Settings → Sync and Tabs from Other Devices** in a regular tab.
2. Choose the storage provider and **Create a new vault** on the first
   device. On every other device choose **Join an existing vault**.
3. Enter a **sync username** and a separate **sync password** of at least
   12 characters. They are case sensitive. Keep them somewhere safe. Losing
   the password means losing access to the encrypted copy.
4. Review **What to sync** and choose how often this device should check
   for changes under **Automatic sync**. Sign in to the storage provider
   using the fields below or continue to Google's sign-in page in Summit.
   This authorizes the device to reach the drive. The sync username and
   password protect the contents independently.
5. Check the result and last successful sync. Joining merges the selected
   collections in both directions. For a setting already on the drive,
   the joining device adopts the saved value. Zoom levels and site
   exceptions merge per site, so settings for different sites survive
   the first sync. Back up important data before merging two populated
   profiles.

On air/OS Mobile, tap **Cloud storage** to choose a provider or
**Automatic sync** to choose an interval. The examples show the setup
choices for Proton Drive and a separate WebDAV test vault.

| Choose storage | Create or join | Check sync status | Set the interval |
| --- | --- | --- | --- |
| <img src="screenshots/sync-storage.png" width="190" alt="Drive picker with Google Drive, Proton Drive, WebDAV and Nextcloud"> | <img src="screenshots/sync-setup.png" width="190" alt="Proton Drive setup with separate actions to join or create a vault"> | <img src="screenshots/sync-account.png" width="190" alt="An up-to-date WebDAV vault with sync, pause and lock actions and category switches"> | <img src="screenshots/sync-interval.png" width="190" alt="Automatic sync options from one minute to one hour, with Every 2 minutes selected"> |

**Sharing a drive.** Give each person a different sync username and a
different strong password. Sharing just the drive keeps the vaults
separate. To deliberately share *all* the data in a vault, use the same
drive, sync username and sync password. Someone who knows these details
can also enable categories that are off on their device. Category switches
are not access controls. Use separate OS accounts on a shared computer.
Disconnecting from one vault leaves the local data behind. Start with a
fresh profile before connecting a different person's vault.

**air/OS Settings Sync.** If it is enabled, turn off the Summit item in
[Settings Sync](https://github.com/airos-works/haiku/blob/master/docs/airos/SETTINGS-SYNC.md)
before using this feature. The OS service bundles files across browser
profiles and can replace them when Summit exits. Summit Sync merges
individual items in a running profile. The two systems have independent
folders, formats and credentials. Avoid having both write the same data.

On air/OS and Haiku the system asks once for each new build whether Summit may use
the keyring ("Application keyring access"), and that window can be behind others.
When Sync has waited for the keyring for three seconds, Preferences › Sync says so and
Show Question brings the window to the front (#768).

## Connect your storage

| Provider | What Summit asks for |
| --- | --- |
| [Google Drive](https://rclone.org/drive/#scopes) | Continue to Google in a normal Summit tab. Finish Google's approval there, then return to Sync. The `drive.file` scope limits access to files created or opened with the same client. Use the same OAuth client on all devices. For a lasting setup, [create a desktop client](https://rclone.org/drive/#making-your-own-client-id) before creating the vault and enter its ID and secret. Rclone plans to retire the shared client. |
| [Proton Drive](https://rclone.org/protondrive/) | Open [Proton Drive](https://drive.proton.me/) once to initialize it. Enter the Proton username or email, password, separate mailbox password if applicable, and a current two-factor code if enabled. The rclone backend is in beta. |
| WebDAV | An HTTPS folder URL and the server account. Use a dedicated app password when available. URLs containing user information, queries or fragments are rejected. HTTP is limited to loopback IP addresses for local testing. |
| Nextcloud | The WebDAV URL from Files settings, your username and an app password. |

For Google, Summit starts a short-lived [OAuth loopback flow](https://developers.google.com/identity/protocols/oauth2/native-app)
with PKCE using rclone's desktop client. The helper listens on the local
device on port 53682. Only one such sign-in can run there at a time.
The transport requests no Google password. If you cancel in the browser,
return to Sync and choose **Cancel**. If a provider session expires,
choose **Sign in again** with the same storage and vault. Summit checks
that the original vault is present before accepting the new session.

## What travels

| Category | Behavior |
| --- | --- |
| Preferences and site settings | On by default. Includes spaces, favourite and pinned web tabs, their folders, portable home page, search, appearance, accessibility, zoom, autoplay, tracking and content blocking settings, selected site exceptions, the sites that always open in a container (by the container’s name), translation preferences and Global Privacy Control. See `VisitPreferences` and `CopyPreferences` in [SyncRecords.cpp](../src/core/SyncRecords.cpp) for the list. Some changes take effect on the next page load or restart. |
| Bookmarks | On by default. Includes folders, ordering, separators and bookmark metadata in both roots. |
| Reading List | On by default. The entries travel. Local copies saved for offline reading stay on that device. |
| Browsing history | Optional. Merges web visits with their timestamps, within the profile's limits. Excludes private browsing and Summit Sync authorization links. |
| Open tabs | Optional. This device's name, its system and the addresses and titles of the tabs in its ordinary windows, and tabs sent from one device to another. Excludes private and Tor windows. See [Open tabs](#open-tabs-725). |
| Addresses and form history | Optional. Includes saved address records and remembered field values. |
| Saved website passwords | Optional. Includes Summit's saved website logins. A conflict between different passwords for the same account asks which to keep. Only the account label is displayed. |
| Eligible Summit passkeys | Optional. Enable before registering a new Summit software passkey. A successful, verified upload marks it backed up. |

A container with a history of its own (air/OS, GNOME and KDE,
[containers](webextensions-containers.md#a-history-of-its-own-1318)) keeps it on its device:
its pages, what is typed into its forms and its open tabs.

Local paths, cookies, active sessions, permission grants,
certificate exceptions, proxies and their passwords, VPN credentials,
payment cards, extension data and developer access stay local. A setting
such as **Offer to save passwords** can sync as a preference without the
passwords themselves.

Hardened mode syncs as a single preference. Each device decides which
sites are familiar from the bookmarks and history it has locally. Syncing
the preference alone never uploads a list of visited sites.

On air/OS, Haiku and Linux, website sign-ins use the OS user's Summit
keyrings. These categories are offered only for the default profile, so a
secondary profile cannot silently pick up the same keyring. Approve any
system password store prompt and unlock the local store before syncing.
Haiku can ask separately to read an entry, list saved passwords and list
passkeys. If Sync keeps waiting for the password store after you return to
Summit, check behind its windows for another **Application keyring access**
prompt. Approve only requests from the installed copy of Summit.

On Android each [browser profile](android.md) has its own connection, form
history and [Android Keystore](https://developer.android.com/privacy-and-security/keystore)
key for saved sign-ins. Container tabs share their profile's sign-ins.
Anyone who can switch profiles on an unlocked phone can access local
browser data. Use separate Android users for different people.
Windows uses [DPAPI](https://learn.microsoft.com/en-us/windows/win32/api/dpapi/nf-dpapi-cryptprotectdata)
for the current user. The account is separate from each local sign-in
store. A locked or unreadable store stops the transfer.

[WebAuthn backup eligibility](https://www.w3.org/TR/webauthn-3/#sctn-credential-backup)
is fixed when a credential is created. Existing single-device credentials,
external security keys and passkeys owned by other managers stay where they
were created. The passkey switch requires a compatible Summit engine.
Locking or pausing Sync disables backup eligibility for *new* registrations.
Signing in on another device still requires that device's passkey prompt.
Sites requiring user verification need a supported local verification method.

## Open tabs (#725)

With **Open tabs** on, each device lists its open web pages for the others
under **This device's name**, at most 100, the most recent first. **Send to
Device** sends one page to one device, which deletes it from the vault and
opens it once. Between the two it is in that device's profile, so it is not
lost when Summit quits before a window opened it, and Forget This Site and
clearing the history remove it. A page that nobody picks up is deleted after 7 days, a
device that has not synced for 60 days leaves the list, and turning the
category off removes this device's list at the next sync.

Browsing alone does not start uploads: the list goes along with other
changes, or by itself at most every ten minutes. A sent tab goes at once,
also when automatic sync is off.

On air/OS the other devices' tabs are in **History › Tabs from Other
Devices** and in the address field's commands; **Send Page to Device** is in the File menu, **Send Tab to
Device** in a tab's menu and **Send Link to Device** in a link's (the mobile
layout has them in its page sheet). A tab that arrives opens in the
background and the window's notice names the device; without a window there
is a notification, and the tab opens with the next window, also after a
restart. [Linux](linux.md#tabs-from-other-devices) and
[Windows](windows.md#tabs-from-other-devices) do the same.

On Android, **Tabs from other devices** is in the tab switcher's menu, in
History and in the address field's commands, and **Send to Device** in
**⋮ › More** and in a link's long press menu. A tab that arrives opens behind
the shown one while Summit is in front, with a message that shows it.

In the vault these are records under the settings' prefix,
`s/openTabs/<device>` and `s/sentTabs/<sender>-<slot>`. A version of Summit
without the category carries unknown settings along without applying or
deleting them, so mixed versions can share a vault; a new prefix would have
made older versions refuse it. [Space themes](spaces.md) (`s/spaceThemes/<space>`)
are carried in the same way. The choice is stored apart from the other
categories in the local account for the same reason. The rules are in
[SyncTabs.cpp](../src/core/SyncTabs.cpp), and
[SyncTabs.h](../src/core/SyncTabs.h) says how a front end shows them.

## Manage the vault

- **Unlock** on each device. On platforms with persistent unlock,
  one unlock lasts until **Lock** or **Disconnect** across restarts.
  Summit seals the two keys derived
  from the sync password with a key only it can use on this device, and
  opens them when it starts (Android: when it returns to the foreground,
  since Android ends background apps at any time). It never stores the
  password. The saved provider session stays encrypted under those keys.
  - air/OS seals them with Summit's [password vault](saved-passwords.md).
    With a primary password set, sync waits until you give it.
  - Linux keeps a random key for each profile in the desktop's Secret
    Service (GNOME Keyring, KWallet: item "Summit Sync"). Without one,
    every start asks for the sync password.
  - Mac, iPhone and iPad ask for the sync password on each launch.
    Their local sign-in key is separate. Enabling website password sync
    requires device authentication and Keychain access.
  - Windows uses DPAPI for the current user.
  - Android uses the profile's Android Keystore key, which works only while
    the phone is unlocked.

  If the kept keys no longer open the account, Summit forgets them and asks
  for the password. If the key store cannot be read (a keyring left
  locked), Sync says so and stays locked until you enter the sync password
  or, on air/OS, the primary password. Unlocking an active vault also
  checks for changes.
- **Automatic sync** checks for changes every 15 minutes by default. Choose
  1, 2, 5, 10, 15, 30 or 60 minutes, then select **Apply changes**. The
  interval belongs to this profile on this device. Changing just the
  interval resets the timer without starting a transfer.
- **Off** stops scheduled checks. You can still use **Sync now** for an
  immediate transfer. The timer runs while Summit is running and the
  vault is unlocked. On Android, iPhone and iPad, keep Summit in the foreground. After a
  temporary failure, automatic retries wait an hour.
- Use **Apply changes** after editing the categories, too. If Summit
  cannot save your choices it pauses for that session. Check available
  space and apply them again before restarting.
- **Pause sync** stops transfers on this device until **Resume sync**.
  **Lock** drops the active connection keys from memory, and on Android
  also the sealed copy, so the next use asks for the sync password.
  Neither action locks the local browser profile.
- **Disconnect** asks for confirmation, forgets the encrypted connection
  on this device and leaves the local browser data and the drive intact.
  Revoke provider access separately in the storage account if needed.
- To stop sharing, move the data you want to keep into a new vault with
  fresh credentials and restrict access to the old storage. There is no
  remote wipe of previously downloaded data or in-place password reset.
- **Choose a saved password** resolves a conflict. Keep this device's
  password or, when there is one alternative, keep the other password.
  For several alternatives, open Sync on the device with the desired
  password. You can turn off password sync to continue with other data.
- A file that was lost, damaged or put back from an older copy never counts
  as a deletion (#961). The profile carries the receipt of the last sync, and
  a profile without it, or with another one, is joined again: this device
  takes what the vault has, adds its own, and deletes nothing there. Form
  history and the sign-in store of Windows remember themselves that they
  began without a file. Another store of sign-ins tells Sync with
  `Stores::startedAgain`.
  A key store of the system's cannot remember it, so Sync keeps a random mark
  in it, beside the sign-ins, and changes it with them (`Stores::readMark`
  and `writeMark`, used on air/OS and Linux). Without the mark that Sync knows, both
  sides are joined again. That also happens once with the first sync of a
  version that has marks.
- The same address saved on two devices before they knew of each other
  becomes one entry, if every field is equal. An equal one that you add
  later stays.
- A profile folder that was copied to another computer asks for the sync
  password there, as the kept keys are protected for the first one. It then
  goes on as a device of its own (#961): two with one identifier could
  replace each other's file in the vault.
- Deleting a synced item propagates its deletion. Turning off a category
  leaves existing data on the drive. Keep independent backups. If the
  vault goes missing or appears older than this device remembers, restore
  it from the provider's backups before trying again. A failed join
  never creates a replacement vault.

## Implementation and rollout plan

1. **Model setup after Cloud Storage.** The [air/OS preferences](https://github.com/airos-works/haiku/blob/master/docs/airos/CLOUD-STORAGE.md)
   use a provider picker, provider-specific fields and an account view with
   status and actions. The provider definitions live in
   `src/servers/cloud_storage/Providers.cpp` in the OS source tree.
   Summit shares the page descriptions and actions in
   [SyncPanel](../src/core/SyncPanel.cpp). Each shell renders native
   controls. No website receives the vault password.
2. **Isolate the transport.** [summit-rclone](../src/rclone/main.go)
   links the [pinned air/OS fork](https://github.com/airos-works/rclone/tree/91f986410172c439059ee64a320467651c95ba6d).
   On Mac, the app bundles the helper under `Contents/Helpers`. On iPhone
   and iPad, [the linked Go transport](../src/rclone/channel_ios.go)
   handles each transfer over a private socket pair in the app process.
   Other builds use a helper process per transfer. The transport uses
   in-memory provider configuration, independent of the user's rclone
   profiles. It receives a vault locator and encrypted objects. Provider
   sessions stay in the local encrypted account. Proton's one-time code,
   original password and optional mailbox password are not kept.
   The application can give it a proxy, that proxy's exceptions and a DNS
   over HTTPS server with the first request
   (`SetHelperNetworkSource`, [network.go](../src/rclone/network.go)).
   Every request then follows them, redirects too, and one that cannot
   fails. Otherwise the helper follows its environment.
   air/OS gives it Preferences › Network (`src/ui/AppNetwork.cpp`), or the
   proxy of the environment when *Use the system's proxy settings* is chosen. With a
   proxy script or while the network lock pauses loading, Sync doesn't run and says why.
   WebDAV needs the server password for future requests.
3. **Encrypt before uploading.** Objects live in
   `Summit Sync/v1/<locator>/`. The locator is a domain-separated SHA-256
   digest of the exact UTF-8 username. A drive user can guess common
   usernames and compare their digests. Choose an opaque username for
   more privacy. The password supplies the secret. [SyncVault](../src/core/SyncVault.cpp)
   derives separate cloud and device keys with independent random salts,
   [Argon2id](https://www.rfc-editor.org/rfc/rfc9106.html#section-4)
   (64 MiB, three passes, four lanes) and separate contexts. AES-256-GCM
   authenticates each object with a fresh nonce and binds it to its vault,
   purpose and name. The `vault` header has magic `SSV1`, a salt and an
   encrypted check value. The device's `sync-account.bin` uses `SSP1`
   and holds its own session, device ID, choices and checkpoint. Never
   copy it between devices.
4. **Merge live data.** [CloudSync](../src/core/CloudSync.cpp) takes a
   snapshot on the profile thread, works off-thread, then verifies that
   affected data is still current before applying it. Each device
   publishes unique encrypted revisions. Version vectors distinguish
   concurrent work from earlier revisions. Retained deletion records
   prevent a stale offline device from resurrecting an unchanged item.
   The writer reads back new objects before retiring superseded ones.
   Profile saves have a receipt for recovery after interruption. Concurrent
   edits to different items merge. For the same item, the merge code uses
   category-specific rules and deterministic ordering. It cannot combine
   two different edits to the same text into a new value.
5. **Verify each port.** Use the checks below with disposable accounts.
   Release checks include the packaged helper, provider consent and
   cancellation, restart and offline recovery, cross-platform passkey
   assertions and two independent vaults on one drive.

The provider sees object counts, timing, sizes and revision names.
Someone with write access can delete or replay encrypted data. An existing
device checks continuity against its last successful sync. A new device
cannot detect a complete rollback to a previously valid copy. A single
encrypted revision is limited to 32 MiB. Sync stops on an unreadable
object, inconsistent versions, a profile limit or an oversized transfer.
Large histories or long-lived deletion records can reach these limits.

## Build and test

Use Go 1.26 or newer, [OpenSSL 3.2 or later with Argon2id support](https://docs.openssl.org/3.5/man7/EVP_KDF-ARGON2/), and the
normal Summit build prerequisites. The helper script uses a pinned Git
archive, `go.sum` and the fork's vendoring patches. `SUMMIT_GO` selects
the toolchain, `SUMMIT_RCLONE_CACHE` the cache. For Haiku, use the air/OS
Go toolchain on Linux and stage both the executable and its generated
`.notices.txt` file. The PIE linker overlay is confined to the build.

```sh
SUMMIT_SYNC_TESTS=1 tools/sync/build-rclone.sh linux x86_64 "$PWD/build-sync/summit-rclone"
cmake -S . -B build-sync/host -DSUMMIT_SYNC_BIN="$PWD/build-sync"
cmake --build build-sync/host
ctest --test-dir build-sync/host -R 'summit_sync_|summit_saved_details' --output-on-failure
```

The Linux x86_64 job in the unit test workflow runs the Go transport tests
and `summit_sync_service`. The latter starts its own WebDAV server on the
loopback interface with a temporary directory for the drive.

Release builds include the helper and notices. For a native Haiku
development bundle, build the helper on Linux with air/OS Go and pass
its path to the [VM build](VM.md). Use the architecture of the test system.

```sh
export SUMMIT_SYNC_HELPER="$PWD/build-sync/haiku/summit-rclone"
SUMMIT_GO=/path/to/go-haiku/bin/go tools/sync/build-rclone.sh haiku x86_64 "$SUMMIT_SYNC_HELPER"
tools/build-modern-browser-in-vm.sh --browser --bundle --modern-extensions
```

For a direct Makefile build on Haiku, copy `summit-rclone` and
`summit-rclone.notices.txt` to `build-modern-haiku/` next to `Summit`
and keep the helper executable. `make package` also accepts
`SUMMIT_SYNC_HELPER` with the path to the helper on that system.

The service test starts a disposable loopback WebDAV drive and uses the
same helper as a release. It exercises joining, independent household
vaults, cancellations, retries, lost acknowledgements, offline edits,
password conflicts, interrupted writes, damaged objects and deletions.
The format and merge tests use synthetic data.

For manual browser tests, use [details.html](../tests/sync/details.html)
on localhost and [relying_party.py](../tests/sync/relying_party.py).
Forward the same test server and use the same origin on both devices.
Register a new passkey with sync enabled. Check `BE=1 BS=0` on creation,
sync both devices, then sign in on the second. Check the signature and
`BE=1 BS=1`. Repeat in the opposite direction and verify that a private
window and a separate vault do not acquire the first device's data.
Use disposable storage accounts to test live consent, expired tokens
and two-factor authentication before a provider release.
