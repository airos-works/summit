# Updating Summit from the browser (issue #72)

Summit finds new builds of itself on GitHub and installs them, so nobody has
to watch the README's build tables and run `pkgman` by hand.

## What the user sees

- **File › Check for Updates…** (under About Summit) asks GitHub at once and
  always answers: the update window when there is a newer build, otherwise
  "Summit is up to date" with the build, "This build of Summit is newer than
  the latest release", or why it could not check. GitHub can take 10-15 s,
  so a small modal window, "Checking for updates…" with a moving striped bar,
  opens at once and closes when the answer comes. Its **Cancel** lets the
  check finish quietly, as the daily check does: only a newer build then
  shows anything.
- **Preferences › General › Updates**: "Check for a new build of Summit once a
  day" (on by default), a **Check Now** button and when GitHub last answered.
  Summit waits a random 2 to 60 minutes after startup, then checks the
  saved time every 60 to 70 minutes. It contacts GitHub only if the last
  answer is at least a day old. Only a newer build shows anything.
- **The update window** names the new build ("Summit
  0.1.0~git20261019.0340-1 (15fce3d), built 19 October 2026, for air/OS
  (x86_64)") and yours, and lists what changed: the commits between the two
  builds, newest first, with their dates. Updates of the README and the
  documentation (CI's `[skip ci]` commits) are counted, not listed. **Show on
  GitHub** opens the comparison in a tab; **Later** closes the window (the
  daily check shows it again tomorrow).
- **Install and Restart** downloads both packages, and with them the optional
  ones that are installed in another version than the release's (the Tor
  component, and `summit_webkitlegacy`, WebPositive's `BWebView`, which is
  built with one engine and so goes with it), with a progress bar
  ("Downloading summit_webkit (54.0 of 84.1 MiB)…"; **Cancel** stops it),
  checks them, installs them, and restarts Summit with its windows and tabs,
  also when Preferences say not to reopen them. Private windows are not
  saved, as at any quit. A page that keeps its window open when asked to
  close (unsaved work) stops the restart; the window then says the new build
  starts the next time Summit starts. When something fails, a message gives
  the reason (pkgman's own output if it was pkgman), Summit is as it was, and
  the button becomes **Try Again**.
- When the new build needs a newer OS than the installed one (#192: the air/OS
  packages require the air/OS revision they were built against), nothing is
  installed and an alert says "Your OS version isn't new enough to support
  the latest Summit version. Please update via the System Updater app." with
  an **Open System Updater** button (on stock Haiku: SoftwareUpdater); the
  window's button becomes the same. Before, pkgman's "nothing provides
  haiku>=…" was all there was.
- **About Summit** shows the packages that run: "Summit
  0.1.0~git20261019.0340-1 (15fce3d)" and "Summit WebKit
  1.10.1~git20261019.0340-1", or "Not installed from a package".
- A copy that does not run from installed packages (a bundle, a build of
  one's own) never checks by itself. File › Check for Updates… says that it
  cannot update itself, names the latest build for its system and offers to
  open the release page.

## How it works

`src/core/UpdateCheck.{h,cpp}` has everything that needs neither the network
nor Haiku, tested on the host in `summit_update_tests`;
`src/ui/UpdateChecker.{h,cpp}` asks GitHub, shows the windows and installs.

- **What runs.** packagefs gives each file of an installed package the
  attributes `SYS:PACKAGE` ("summit-0.1.0~git20261019.0340-1") and
  `SYS:PACKAGE_FILE`. Summit reads them from its executable and from the
  `libWebKit.so.1` it loaded, so it knows both packages without the package
  kit (which it does not link). The package file must be in the system's or
  the home folder's `packages` (the second means `pkgman install -H`), and
  both packages in the same one. The commit comes from the package's
  description, which CI writes as "…made by air/OS CI from Summit 15fce3d…",
  read with `package list -i`.
- **Which release.** The air/OS build (`SUMMIT_AIROS`, `core/BuildTarget.h`)
  updates from the release `latest`, the stock Haiku build from
  `latest-haiku`, through
  `https://api.github.com/repos/jmgasper/summit/releases/tags/<tag>`; the
  architecture is the one Summit was compiled for. GitHub names release files
  with '.' where package versions have '~'; the table of SHA-256 sums in the
  release's notes gives the packages' real names (without it, the '~' goes
  before the first part after the major version that starts with a letter).
  Versions compare as the package kit compares them (`BPackageVersion`:
  natural order, a pre-release before its release, then the revision). The
  release must have both packages for the architecture, from the same build
  (the same `git` date and time and revision), at `https://` addresses under
  the repository's release downloads; a release that does not is refused
  before anything is downloaded. A newer browser is an update; so is the same
  browser with a newer engine, which installing the pair repairs.
- **What changed** comes from the compare API
  (`/compare/<your commit>...<release commit>?per_page=100`). If that fails
  (rate limit, no commit in an old package's description) the window says so
  and still offers the update.
- **Installing.** The files go to `/boot/system/cache/tmp/summit-update-*`,
  which is removed afterwards whatever happened. Summit first makes sure the
  disk has room for them twice (pkgman copies them). Each download must have
  the size the release gives and the SHA-256 it states: GitHub's own
  `digest` for the file, the release notes' table and, if the release has
  one, a `SHA256SUMS` file; these must agree with each other. Then `package
  list -i` must name the right package, version and architecture, and the
  system its description names ("The air/OS build", "The Haiku R1/beta6
  build") must be this one, and a `haiku>=` among its requires must not be
  newer than the installed haiku package (libbe's `SYS:PACKAGE`); pkgman's
  "nothing provides haiku…" counts as the same refusal. Both are installed in one transaction, `pkgman
  install -y [-H] summit_webkit-….hpkg summit-….hpkg`, so one is never
  installed without the other; afterwards the executable's `SYS:PACKAGE`
  must name the new version. Commands run through `/bin/sh` without the
  test copy's `LIBRARY_PATH`, started with `load_image()`: `posix_spawn()`
  with redirections forks the whole browser process, which failed on stock
  R1/beta6 ("could not start /bin/sh"). Their output goes to a temporary
  file that ends with their exit status (the engine's process reaper may
  collect the shell before Summit could).
- **Restarting** (`kUpdateRestart`) is the quit of File › Quit, which saves
  the session and lets pages ask about unsaved work (#58), followed by the
  start of the same executable (now the new package's file) with `--profile
  <this profile> --restore-session`. The new instance waits for the old one
  to finish writing the profile (`WaitForExitingInstance`).
  Restarting used to hand the new Summit all of the old one's descriptors
  (`load_image` passes on whatever is not close-on-exec): with the MCP
  server on, the old listening socket kept the port, so the new server could
  not listen and requests hung, and stderr was the old log capture's pipe,
  which nobody read. `StartAgain` now marks every descriptor close-on-exec
  and points stderr back where it went before the capture
  (`mcplog::RestoreStderr`), and the MCP server's sockets are close-on-exec
  from the start, so engine processes that outlive a Summit do not keep its
  port either. This also fixes starting Summit while it quits.
- **Rate limits and failures.** GitHub allows 60 requests an hour from one
  address without an account; a check is one request, two when there is an
  update. A 403 or 429 with no requests left (or `Retry-After`) becomes "GitHub
  allows only so many requests an hour from one network… Try again in 25
  minutes." A check counts for the day when GitHub answered, whatever it
  answered; without a network the daily check tries again an hour later.
  Automatic checks never show errors (they go to stderr).

## Signed releases (#410)

The SHA-256 sums above prove only that the files are the ones GitHub serves.
Someone who can publish a release (a stolen token, a compromised GitHub
account) could publish other packages with matching sums. So Summit also
checks a **signature** made with a key that is not on GitHub.

- **Format.** [minisign](https://jedisct1.github.io/minisign/) (Ed25519).
  Each release has `SHA256SUMS` ("HASH  FILE" lines) and
  `SHA256SUMS.minisig`. Summit verifies the signature
  (`src/core/ReleaseSignature.{h,cpp}`, OpenSSL's Ed25519, both the
  prehashed "ED" and legacy "Ed" forms, and the trusted comment's global
  signature), then requires every package it installs to be listed in the
  signed file with the hash it downloaded. Tests:
  `summit_release_signature_tests` (fixtures from minisign 0.12 with a
  throw-away key).
- **Which key.** The public keys compiled in, `ReleaseSigningKeys()` in
  `src/core/ReleaseSignature.h` (more than one, for a change of key): since
  12 Dec 2026 the release key `RWQvd1LpxGX0J0EqlvasMMYZlrBeGmBlsXqqv1cVCRGwQfdgzfuVevtO`
  (key ID 27F465C4E952772F). `SUMMIT_UPDATE_KEY` adds one only together with
  `SUMMIT_UPDATE_API` (tests).
- **What is refused.** An unsigned release is not offered ("The release is
  not signed with Summit's release key: Summit installs only signed
  releases."), and a bad signature stops the install ("The release's
  signature is not valid (…)"). The Tor component (#330), installed from the
  same release, goes through the same check. Builds from before the key keep
  installing on the sums alone.
- **Who signs.** CI, when it publishes: airos-ci `apps/publish.sh` signs
  `SHA256SUMS` with the trusted comment "summit release TAG COMMIT DATE" and
  uploads the signature in the same `gh release create`, so a release is
  never visible unsigned (`latest`, `latest-haiku`). The Linux build signs
  `latest-linux` the same way (`tools/linux/sign-repo.sh`).
- **Performance check (#613).** CI publishes every push, so the check is a
  release step on the test machine, not a CI job: before a build is
  announced or offered as a release, compare it with the previous release
  with `tools/bench/compare-builds.py` (Speedometer in the defaults,
  content blocker and extensions configurations, JetStream and MotionMark;
  commands in [Before a release](performance.md#before-a-release)). Exit
  status 3 (an interval wholly below -2 %) holds the release until the
  loss is explained.

### Signed runtime lists (#526)

Summit checks the content blocker's subscriptions, Safe Browsing feeds,
link-privacy rules and malicious extension IDs against the
[lists release](https://github.com/airos-works/summit/releases/tag/lists).
`src/core/ListsManifest.cpp` verifies `lists.json.minisig` with the separate
public key in `ListSigningKeys()`. The signed comment must match
`summit lists YYYY-MM-DD` for the UTC issue date. A future timestamp beyond
five minutes, a rollback behind the saved `lists-issued` time, an invalid
signature or a file with the wrong size or SHA-256 stops that update.
Summit keeps the last good local copy.

Each entry expires seven days after its successful fetch. When a list or
manifest is missing, unreachable or expired, Summit logs the fallback and
uses the original HTTPS publisher. A custom subscription always goes
straight to its owner. Downloads use the platform's existing network
settings and cancellation. Summit can reuse an unchanged filter file or
Safe Browsing database after checking its source digest. Differential
patches remain available for custom subscriptions.

The [Chromium CRLSet](https://www.chromium.org/Home/chromium-security/crlsets/)
has an additional check. The publisher upgrades the component URL to HTTPS,
matches the size and digest, verifies the CRX3 signature with Chromium's
pinned component key and parses the full snapshot. Its sequence must match
the advertised version. The signed manifest records that sequence. An older
sequence, different bytes at the same sequence, expired snapshot or changed
licence leaves the previous entry in place. The release carries the original
component with its notices intact. A browser accepts this list only from
the signed release and checks Chromium's signature again before indexing it.

The release notes credit the publishers and link to their terms.
`tools/lists/licences.py` names the sources reviewed for redistribution.
Other entries have an empty `file` field. Summit verifies those bytes
at the built-in publisher URL, without storing a public copy on GitHub.
Where a feed gives its generation time and lifetime, `publisherRefresh`
marks the earlier time at which a digest alone can become stale.
Review the original terms and attribution before adding a file to the
hosted set.

The `Signed runtime lists` workflow runs on `airos-summit` every six hours.
The repository variable `SUMMIT_LIST_MIRROR` must equal `enabled` for it
to run. The runner uses `/data2/signing/summit-lists.key` for lists only.
To rotate it, add the next public key to `ListSigningKeys()` and ship that
change before switching the signer. Package verification uses only
`ReleaseSigningKeys()`.

The publishing job checks the prior signature, tries the catalogue's
fallback URLs and runs Summit's parsers. A failed check or a file smaller
than 75% of its previous size leaves its earlier entry and expiry in place.
A new subscription needs a valid first copy. List filenames include a digest
prefix so uploading changes preserves the live release. The job uploads the
signature and manifest last and retains the preceding generation.

To exercise the publisher locally without a signing key, run the following
in a host build. The final command downloads the sources into a temporary
directory and makes no release changes.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target summit_list_check summit_lists_tests summit_revocation_tests -j4
build/summit_lists_tests
build/summit_revocation_tests
python3 -B tools/lists/test_mirror.py
python3 -B tools/lists/mirror.py build/summit_list_check
```

### Where the key is

The owner chose (11 Dec 2026) to keep the signing keys on the CI server
rather than offline: **airos-summit (192.168.1.93), `/data2/signing/`**,
owned by `ghrunner`, the user the self-hosted runner (`airos-summit`,
`airos-android`) runs as, mode 0700; outside every build tree, runner work
folder and Docker mount. Its `README` lists every key there. The release key:

- `summit-release.key`: the minisign secret key, **without a password**
  (`minisign -G -W`). A password would have to be in a file beside it for CI
  to sign, which protects nothing against someone who can read the folder;
  the owner's offline copy is where encryption helps.
- `summit-release.pub`: its public key.

What this does and does not protect: a stolen GitHub token, or someone
publishing from a GitHub-hosted runner, cannot sign a release. Whoever
controls airos-summit's runner user (any job that runs there, or root on the
server) can. A key off the server, with a signing step by hand, would close
that; it is the owner's call.

**Signing a release again** (a new key, or a release published unsigned):
`tools/release/sign-release.sh TAG` from any machine with `gh` signed in and
SSH to airos-summit. It checks `SHA256SUMS` against GitHub's digests of the
release's packages, shows what it will sign, sends `SHA256SUMS` to the
server, where `minisign` signs it as `ghrunner` (the key never leaves the
server), and uploads `SHA256SUMS.minisig`. `YES=1` skips the question.

**Changing the key:** make a new one in the key store
(`sudo -u ghrunner minisign -G -W -p /data2/signing/summit-release-2.pub -s /data2/signing/summit-release-2.key`),
add its public key to `ReleaseSigningKeys()` beside the old one, point CI at
it (`RELEASE_MINISIGN_KEY` in airos-ci `.github/workflows/summit.yml`, the key
name in `tools/linux/sign-repo.sh`), and remove the old public key once the
installed copies have updated. A key that leaked is removed at once
(installed copies then need a manual update).

**Backup:** the owner copies `/data2/signing` offline once (an encrypted USB
stick), and again after a key changes.

Checked on the X399 against a stand-in release server (`SUMMIT_UPDATE_API`,
`SUMMIT_UPDATE_KEY`, `SUMMIT_UPDATE_DRY_RUN`): a signed release installed (test
mode) after "SHA256SUMS signed (summit release latest … test)"; an unsigned
one was not offered; one signed with another key and one whose `SHA256SUMS`
was changed after signing both failed with the messages above. With the real
key (12 Dec 2026): CI's `apps/publish.sh` (dry run on airos-summit) and
`sign-release.sh` on the published `latest` both made signatures that
`VerifyMinisign` accepts with the compiled-in key, and refuses for a changed
`SHA256SUMS`.

## Testing

Three environment variables make a test copy behave like an installed one
without touching the system:

- `SUMMIT_UPDATE_INSTALLED="summit-0.1.0~git20261017.1829-1
  summit_webkit-1.10.1~git20261017.1829-1 56fb359"` pretends those packages
  (and commit) are installed. A pretended build always runs as a test.
- `SUMMIT_UPDATE_HAIKU_VERSION=r1~beta6_hrev59000_1-1` pretends that OS
  version is installed, to see the refusal on an up-to-date system.
- `SUMMIT_UPDATE_DRY_RUN=1` replaces the pkgman transaction: both packages
  are downloaded and checked as for a real update, then unpacked with
  `package extract` into a scratch folder, which must hold `apps/Summit` and
  the engine; the pkgman command that would have run goes to stderr. Summit
  then restarts as after a real update.
- `SUMMIT_UPDATE_API` replaces `https://api.github.com/repos/jmgasper/summit`
  (plain HTTP allowed, download addresses not checked), for a stand-in server.

The MCP server's `updates` tool reports what runs, the last check, whether
the checking window is open (`checkingWindow`) and the update window, and
with `do` checks (`check`), presses the update window's buttons (`install`,
`later`, `changes`) or the checking window's Cancel (`cancel`).

On the X399 (air/OS, x86_64) with a test copy on CI's 0340 engine
(`claude-s35/bundle-up*`), 19 October 2026:

- A copy pretending the 17 October build (56fb359) was installed found
  0.1.0~git20261019.0340-1 (15fce3d) by the daily check 30 s after starting,
  listed its five browser commits (16 README/docs commits counted), opened
  the comparison with Show on GitHub, and Install and Restart downloaded both
  packages (88 MiB), checked sizes and SHA-256, read both with `package list
  -i`, unpacked them into the scratch folder and restarted the copy with its
  three tabs while Preferences said not to reopen windows; the temporary
  folder was gone afterwards.
- File › Check for Updates… (the window's message), Preferences' Check Now,
  the checkbox (saved in the profile), About Summit, "up to date" (pretending
  0340), "newer" (pretending a 20 October build) and the plain copy's "not
  installed from a package" with Open Release Page.
- Against a stand-in server: a rate limit ("Try again in 25 minutes"), HTTP
  503, no network (not counted as the day's check), a release whose engine
  is from another build (refused), a refused comparison (the window still
  opens), checksums that disagree (refused before downloading), a download
  whose SHA-256 is wrong (refused after downloading), a `SHA256SUMS` file
  (checked, then unpacked and restarted) and Cancel during the download.
- pkgman itself was not run on the X399, whose Summit runs from test bundles.

The real installation was tested on the stock Haiku R1/beta6 test machine
(`.vm/haiku-r1beta6`, booted on copy-on-write overlays so its images were
not changed), with a Haiku R1/beta6 build of this branch packaged twice from
CI's latest-haiku packages: as an "old" 0.1.0~git20261019.0305 (commit
2b89650) installed with pkgman, and as a "new" 0.1.0~git20261019.0400
(15fce3d) served by a stand-in release. The installed Summit read both
versions from `SYS:PACKAGE` and its commit from `package list -i`, found the
new build, listed its change, and Install and Restart downloaded and checked
both packages, ran `pkgman install -y` with both in one transaction
("upgrade package summit_webkit … upgrade package summit …"), confirmed the
new `SYS:PACKAGE`, and restarted from `/boot/system/apps/Summit` as
0.1.0~git20261019.0400-1 with both tabs back; a check from the new build
said it was up to date. The machine's 1.4 GB boot volume has too little
free space for the downloads, so its `/boot/system/cache/tmp` pointed to the
data disk for the test. This test found the R1/beta6 `posix_spawn` failure
and the MCP port held by leftover processes, both fixed above.
