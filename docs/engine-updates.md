# Engine updates and WebKit security fixes

Summit's engine is upstream WebKit at one pinned commit plus the port patch
(`engine/sources.lock.json`, `engine/patches/0001-haiku-port.patch`). Fixes
WebKit publishes reach Summit only when the pin moves or a fix is back-ported,
and on air/OS a web process is confined only by the kernel's team
restrictions (`hardening.md`, #523): it still reaches app_server, the media
servers and the files it lists, so a public WebKit bug stays exploitable in
Summit until then. This page is the policy (#459).

| Pin | Upstream date | Moved |
|---|---|---|
| `00991b6c` | 13 September 2026 | first modern pin |
| `fb054d09` | 7 October 2026 | 7 October |
| `d36e87a2` | 4 December 2026 | 6 December ([how](engine-upstream-2026-12-05.md)) |
| `0a0eae46` | 18 December 2026 | 20 December ([how](engine-upstream-2026-12-19.md)) |
| `c226cd54` | 2 January 2027 UTC | [Validation in progress](engine-upstream-2027-01-02.md) |

## Policy

- **Move the pin at least once a month.** No release ships an engine more
  than 35 days older than upstream `main` without a reason written in the
  engine-watch issue (below). Safari and WebKitGTK/WPE ship security updates
  about monthly; a smaller, more frequent move is also cheaper than the
  5,896-commit move of December.
- **Within a week of a security advisory** (a WebKitGTK and WPE WebKit
  Security Advisory, WSA, or an Apple security release for Safari, iOS or
  macOS) that names a fix the pin lacks: back-port the fix, or move the pin if
  a move is due within that week anyway.
- **Back-ports are temporary.** A back-ported upstream commit goes into the
  port patch with the upstream hash and the CVE in the Summit commit message
  (`Engine: back-port upstream 1a2b3c4d5e (CVE-2026-12345)`); the next move
  drops it when the merge meets upstream's own copy of the change.

## Recording a back-port

After reviewing the upstream production changes and testing the port, add
the full upstream commit ID under `patch.backports` in
`engine/sources.lock.json`. Its value maps each affected source path to
the SHA-256 of its complete `diff --git` section, including the header and
final newline. To print the hashes for the files you reviewed, run

```sh
audio=Source/WebCore/Modules/webaudio
python3 - "$audio/AsyncAudioDecoder.cpp" "$audio/AsyncAudioDecoder.h" "$audio/BaseAudioContext.cpp" <<'PY'
import json, pathlib, runpy, sys
watch = runpy.run_path("tools/security/engine-watch.py")
port = pathlib.Path("engine/patches/0001-haiku-port.patch")
hashes = dict(watch["patch_sections"](port.read_bytes()))
print(json.dumps({name: hashes[f"a/{name} b/{name}".encode()] for name in sys.argv[1:]}, indent=2))
PY
```

The command uses the three files of [WebKit 31b710a896](https://github.com/WebKit/WebKit/commit/31b710a896c2af288dc6dc41538346bc9e282ebd)
as an example. Summit carried that Web Audio change for CVE-2026-112695
on `d36e87a2` (#598) until the pin moved to `0a0eae46`, which contains it.
The decoder takes its own copy of the input.
`tests/fixtures/audio-decode.html` checks simultaneous PCM decodes, input
reuse, samples, callbacks and error handling.

Run `python3 tests/test_engine_backports.py` after changing the patch.
If one of these files changes, verify the fix again before updating its
hash. Remove the record once the pin contains the change.

## Watching for fixes

`tools/security/engine-watch.py` (weekly, `.github/workflows/engine-watch.yml`)
reads the pin and the two newest WSAs from webkitgtk.org. For every WebKit bug
an advisory names it finds the upstream commit whose message names the bug
(GitHub's commit search) and asks GitHub whether the pin contains it. It
reports the pin's age and how far upstream `main` is ahead, and keeps one issue
(label `engine-security`) open while the pin is older than 35 days or misses a
fix, with the table of CVEs, bugs, commits and status; it closes the issue
when neither holds.

- **"in pin"**: nothing to do.
- **"back-ported"** means every matched commit is recorded and all its
  reviewed patch sections still match.
- **"missing"**: the fix is on `main` after the pin: back-port it or move the
  pin.
- **"no public commit"**: no commit on `main` names the bug (the fix landed
  under a different message, or only on a release branch). Check by hand: the
  WSA's "Versions affected" names the WebKitGTK release that has it; its
  release branch (`webkitglib/2.NN` upstream) and `git log --grep` of the bug
  number or the CVE in a WebKit clone find the commit. In the run of
  6 December, 18 of WSA-2026-0007's 26 fixes were found in the pin and 8 had no
  commit on `main` naming them.

Apple's security notes (support.apple.com, "Apple security releases") list the
same WebKit bug numbers for Safari; WebKitGTK's advisory for the same fixes
usually follows within days, so the weekly run covers them. A Safari release
marked as fixing an exploited bug is checked by hand on the day.

Bundled libraries (FFmpeg, OpenSSL, curl, libxml2, ...) have their own nightly
watch (`tools/security/library-watch.py`, #460; `hardening.md`).

## Moving the pin

The December move is the template (`engine-upstream-2026-12-05.md`; its kit is
in `/data3/airos/summit-upstream`):

1. Merge upstream `main` into the port as a three-way merge (base = the old
   pin, ours = old pin + port patch, theirs = the new pin) in a sparse WebKit
   tree; resolve conflicts by area (the kit groups them and records follow-ups).
2. Bring across Summit engine changes that landed on `main` while the merge
   was in progress (`tools/catchup.sh FROM TO` of the kit; run it again right
   before landing).
3. Write the new patch and `engine/sources.lock.json` (`tools/mkpatch.sh`;
   it checks that the patch applied to the new pin reproduces the merged tree),
   and the airos-ci fork branch `summit-<pin>`.
4. Build x86_64 and arm64 in full on airos-summit; run the browser on the
   X399 (the sites and media of the December check); retrain the x86_64 PGO
   profile (`engine/pgo.json`); Speedometer 3.1 ABBA against the old engine;
   the Interop kit when layout or DOM code moved a lot.
5. Rebase the Windows overlays (`engine/windows/*.patch`, applied on top of
   the port patch by `tools/windows/prepare.sh`): commit each on the old tree,
   cherry-pick them onto the merged tree, and write each one again from its
   commit with the same context lines. Check `engine/windows/platform` against
   the new APIs as well.
6. Before landing, run the Linux, Android and Windows workflows on the branch
   (they publish only from `main`): they compile code that the Haiku build
   never does. Do not run `airos.yml` on a branch, because it publishes.
7. If the new WebKit reads compiled content rule lists in another format
   (`CurrentContentRuleListFileVersion` in
   `Source/WebKit/UIProcess/API/APIContentRuleListStore.h` differs), the engine
   part of #903 has to be on `main` before the move lands. Without it the
   engine compiles Summit's old lists again at the first start after the
   update, and no list blocks meanwhile: in the test every request went through
   for more than a minute. It is there when `APIContentRuleListStore.cpp` in the
   patched tree leaves lists named `summit-` out of that step. Try it with a
   used profile, not a new one.
8. Land; CI builds air/OS, Linux, Android and Windows from it. Note the move
   in the table above.

## Do the patches still apply?

`tools/check-engine-patches.py` applies the port's patch to the pinned WebKit and
then the Windows patches in the order of `tools/windows/prepare.sh`, and compares
the port's patch with its checksum in `engine/sources.lock.json`. It compiles
nothing and takes 10 to 20 seconds. `.github/workflows/engine-patches.yml` runs it
for every change in `engine/`. Run it yourself before landing a change to the
port's patch: a Windows patch can fail on lines that another platform's change
moved (#776). `--webkit DIR` uses a WebKit clone you have, without writing to it.
It says nothing about whether the result compiles, and does not cover the patches
in `engine/arm64/patches` and `engine/image-codec-patches`.

## Does a landing take back earlier work?

Every landing writes the port's patch anew, as one file. On 24 December one was
written from an engine tree that lacked the two landings before it: their changes
to 19 files were gone, git had reported no conflict, and the patch still applied.
`tools/check-engine-landing.py` shows this. Run it before every push that changes
`engine/patches` or `engine/windows`:

    git fetch
    tools/check-engine-landing.py --ref HEAD
    tools/check-engine-landing.py --ref HEAD --base origin/engine-next

It lists the engine files that differ from the base branch, and warns when a file
goes back to an earlier state or when all that a landing did in a file is gone,
with the landings concerned. It then exits with 1. A landing that is undone on
purpose is named with `--undoes COMMIT`, and in the commit message. Lines of
earlier landings that are gone in part are only notes, since code is changed
again all the time. It needs no WebKit clone and takes up to 15 seconds. Of the 103
landings from 20 to 24 December it warns about seven: the one above, its repair, and
five that replaced earlier code on purpose.

## Who does what

- **Owner**: decides when a move starts and approves landing it; decides
  whether a release may ship past the 35 days.
- **An engine session** (an agent session given the kit, as for December):
  does the merge, the catch-up, the builds and the checks, and lands.
- **Whoever triages Summit issues**: reads the `engine-security` issue each
  week, back-ports "missing" fixes that cannot wait for the next move, and
  resolves "no public commit" rows by hand.

Not done yet: showing the engine's date in About Summit and on the website,
and marking a release build whose pin is over 35 days old.
