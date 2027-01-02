# Summit Apple port handoff · 2 January 2027

Continue on `codex/summit-apple` in [PR #1353](https://github.com/airos-works/summit/pull/1353).
The branch includes main through `c457e58f` via `64500e43`. The next
checkpoint, `f8a14353`, adds Apple controls using the updated shared core.
The PR is open. Leave merging and release decisions to the owner.

## What is actually available

| Target | Last verified package | Work still required |
| --- | --- | --- |
| Apple silicon Mac | The optimized local build at `49d6fe9b` runs the bundled Summit WebKit. It supports vertical tabs, nested groups, two and four live panes, spaces, feeds, GitHub and GitLab live folders and an overlaid loading indicator. | Build the new engine before testing the latest source. Repeat hardware, protected playback and performance checks. Check [desktop parity](apple-parity.md) against the updated air/OS code. |
| iPhone and iPad | Summit SwiftUI and shared core with system WebKit, iOS 17+, device families 1 and 2. At the same source checkpoint the simulator package passed locally on iPad mini (A20 Pro) and iPhone 17e, both iOS 27.3. The unsigned device target linked. | Rebuild after the merge. Test on physical phones and tablets, including protected playback, keyboard, gestures and permissions. Compare [mobile behavior](apple-mobile.md) with Android. |
| Apple TV | Deferred by the owner until a full engine is available. | No installable tvOS build. |

On this Mac open `build-apple/Summit.app`, or use
`build-apple/LiveFolders/Fresh Profile.command` to isolate the profile.
The simulator launchers and `Testing.md` are under `build-apple/`.
The previous packages still use the earlier engine. Keep them until
replacements pass. Ignore old package links in historical logs. Builds,
screenshots, caches and signing materials are local and excluded from Git.

[The previous hosted run](https://github.com/airos-works/summit/actions/runs/53248780408)
at `4ba1482b` (documentation only after `49d6fe9b`) passed the Mac and
unsigned device jobs plus iPad Pro 13-inch (M5) and iPhone 17 Pro simulator
tests. All 13 PR checks passed, with the dedicated WebKit job skipped by
design. Check the new PR head separately. The [workflow](../.github/workflows/apple.yml)
still needs a dedicated Apple silicon runner registered with label
`airos-summit-apple`. Full engine builds run on trusted main only.
See [CI setup](apple.md#github-actions).

## Validation boundary

The previous Mac checks covered WebGL 2, WebGPU readback, power-efficient
H.264, encrypted HLS, FairPlay key creation and stable page geometry when
the meter hides. The owner observed Netflix Test Patterns playing on an
earlier build. Live folder checks used local fixtures. Verify signed-in
services again on the new build. Earlier Speedometer 3.1 medians on this
M1 iMac were 17.45 for Summit and 13.35 for Safari across four measured runs
each. Profiles and viewport heights differed. See the retained local report
`build-apple/TabLabels/Speedometer.md`. These scores do not cover the new engine.

For the merged source, `tools/apple/engine.sh macosx --check` passed.
The new engine identity starts with `f00c0486`. The full engine build has
not started. Direct Swift type checks passed for the Mac and iOS simulator
Debug source lists using the local SDKs and Apple bridging header. Linking
and runtime behavior of the new UI remain unverified. The full serial
host run on `9f111af4` passed all 369 tests in 52.31 seconds. That includes
the Apple bridge, tab tiling, commands and space links. An earlier parallel
run passed 368 of 369 tests. The damaged content blocker fixture missed its
timing check in that run, then passed on a focused rerun and in 7.21 seconds
on the full serial run. See the local log
`build-apple/PaneCommands/host-serial-9f111af4.log`. The serial result does
not establish the cause of the earlier timeout.

## Resume here

1. Check the PR head and any failed checks. Use the commands below on
   this Mac from the repository root. The local activation file sets up
   CMake, Ninja and Go. For a fresh machine use [build setup](apple.md).
   Keep jobs low and run one build at a time. Check disk space first.
2. With the new engine, run the smoke checks and verify four live panes,
   directional focus without wrapping, double-clicking a divider, undo,
   right-side resizing and Compact Mode edge reveal. Check mute and pause
   across windows, prior mute state, unload confirmation, space switching,
   pin changes, duplicate previews and private exclusions in exported links.
3. Inspect the new upstream features. In particular, support feed-backed
   live folders and Hide Drafts, review space lock visibility throughout
   the UI, and finish the missing [address commands](apple-parity.md#address-field-commands).
   Verify that moving the sidebar keeps page state and text direction.
4. After validation, package and verify replacement builds as described
   in [the Apple guide](apple.md). Avoid accumulating per-feature copies.
   Keep the signed build 3 archive, distribution package and symbols.

```sh
source .cache/apple/active
export JOBS=2 GOMAXPROCS=2
df -h .
cmake -S . -B build-host -G Ninja
nice -n 15 ninja -C build-host -j 2
ctest --test-dir build-host -j 1 --output-on-failure
nice -n 15 tools/apple/engine.sh macosx
nice -n 15 tools/apple/build.sh macosx
python3 -B tools/apple/smoke.py macosx --filters --sync
nice -n 15 tools/apple/build.sh iphonesimulator
python3 -B tools/apple/smoke.py iphonesimulator --filters --sync
CONFIGURATION=Release nice -n 15 tools/apple/build.sh iphoneos
```

## Distribution

Summit Browser `works.airos.summit` version 0.1.0 (3) is the earlier
[TestFlight build](https://appstoreconnect.apple.com/apps/6854945811/testflight/ios).
Testing remains internal only. The owner was invited. No second tester
was added. No approval for a new upload, additional access, external testing,
beta review or App Store submission. Keep account details and signing files
out of the repository. See [signing notes](apple.md#signing-and-testflight-for-iphone-and-ipad)
and the local `build-apple/Signing/Testing.md` for archive locations.
