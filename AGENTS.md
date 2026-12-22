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

## Tests

`.github/workflows/unit-tests.yml` builds `src/core` and runs its tests on
Linux (x86_64, arm64, and with sanitizers), Windows, macOS and the iOS
simulator, on every push to `main`.

- New logic in `src/core` comes with a test in `tests/`, registered in
  `CMakeLists.txt`. A bug fix comes with a test that fails without it.
- Run them before landing (on the build server): `cmake -S . -B build-host -G
  Ninja && ninja -C build-host && ctest --test-dir build-host`. Add
  `-DSUMMIT_SANITIZE=ON` for the sanitizers.
- Tests include `tests/TestPosix.h`, not `<unistd.h>` or `<dlfcn.h>`. Don't use
  `assert`: release builds turn it off.
- Tests that cannot run on Windows yet are listed as disabled at the end of the
  tests in `CMakeLists.txt`. Shorten that list, don't extend it.
