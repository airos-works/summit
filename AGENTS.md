# Summit: repository rules

These add to the workspace rules (`/mnt/HaikuWork/AGENTS.md`).

## Keep every platform in step

Summit builds for air/OS and Haiku (WebKit's Haiku port), Android and Linux
(WPE), and Windows (WebKit's Windows port, with `engine/windows/*.patch`), from
the same engine work and the same `src/core`. See `docs/android.md`, "What is
shared, and how", `docs/linux.md` and `docs/windows.md`.

- In shared engine files, guard Summit's work with `#if USE(SUMMIT)` (on for
  every build): web behaviour, layout, style, paint and loading changes,
  Interop fixes, performance work, Summit's diagnostics.
- Use `#if PLATFORM(HAIKU)` only for code that needs Haiku itself (BeAPI,
  `<OS.h>`, `system_time()`, `snooze()`, the Haiku network, media and speech
  backends, `*Haiku.cpp` files) or that works around a Haiku-only build
  setting. A `PLATFORM(HAIKU)` guard in shared code keeps the change off
  Android, Linux and Windows.
- Browser logic belongs in `src/core`, which every platform uses.

## Linux application work without waiting for WebKit

- For GNOME, KDE, core and packaging changes, use the [Linux SDK and
  application-only instructions](docs/linux.md#linux-ci-and-application-only-builds).
  Run `tools/linux/ci-sdk.py find x86_64` from your checkout. An artifact ID
  means an exact SDK is available. Fetch it into a fresh, private
  `SUMMIT_LINUX_ROOT` and use `tools/linux/run.sh tools/linux/build-app.sh x86_64`.
  Keep that root for incremental work on this checkout.
- If the lookup succeeds with no ID, the SDK has not been published yet or
  expired. This is expected during rollout and after engine changes. Continue
  with relevant local tests or a matching development tree. Check the existing
  Linux build before queuing any engine work. Never repurpose CI's
  `/data3/airos/summit-linux-ci`, bypass the WebKit lock, or substitute a
  different SDK for validation. Report what still needs a matching engine.
- A skipped `engine` job on a cache hit is normal. Use the `packages` result
  and its artifacts for build feedback while `publish` waits to sign.
  `app_only=true` on a manual Linux build checks a pushed ref on GitHub
  without signing, publishing or queuing a server build.

## Tests

`.github/workflows/unit-tests.yml` builds `src/core` and runs its tests on
Linux (x86_64, arm64, and with sanitizers), Windows, Haiku and the Android
emulator, on every push to `main`; `unit-tests-apple.yml` does so on macOS and
the iOS simulator, and `airos-tests.yml` on air/OS, in QEMU
(`tools/haiku-vm/test-core.py`, which also runs by hand).

- New logic in `src/core` comes with a test in `tests/`, registered in
  `CMakeLists.txt`. A bug fix comes with a test that fails without it.
- Run them before landing (on the build server): `cmake -S . -B build-host -G
  Ninja && ninja -C build-host && ctest --test-dir build-host`. Add
  `-DSUMMIT_SANITIZE=ON` for the sanitizers.
- Tests include `tests/TestPosix.h`, not `<unistd.h>` or `<dlfcn.h>`, and get a
  folder from its `MakeTestFolder()`: Android has no `/tmp`. Don't use
  `assert`: release builds turn it off.
- A parser of data from outside (a website, a download, a server, another
  browser) also gets a target in `tests/fuzz/FuzzTargets.cpp` and a few inputs
  in `tests/fuzz/corpus`. `fuzz.yml` searches for input that breaks it every
  night; what it finds goes into the corpus with the fix.
- All of them run on Windows too. Leave out single checks there with `#ifdef
  _WIN32`, as for file modes, not whole tests.
- `engine-tests.yml` runs the engine tests that need neither WebKit nor Haiku
  (`tests/engine`: media parsers and players, encrypted media, Bluetooth,
  extension signatures; with WTF alone, extensions' blocking rules), with fuzz
  targets of their own. Keep new engine code of
  that kind free of WebKit types and add it there. The other `tests/Engine*`
  need the engine and are run by hand.
