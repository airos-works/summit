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
