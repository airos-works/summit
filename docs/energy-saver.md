# Energy Saver (#626)

Energy Saver makes Summit use less power on battery. Preferences ›
Browsing › Energy:

- **Energy Saver: Off / On battery / Always.** On battery (the default)
  saves while the machine runs on its battery, or while the system itself
  saves power (power-profiles-daemon's power-saver profile on Linux).
  Always saves on mains too: for desktops, VMs and testing. Off never saves.
- **While saving, unload tabs not used for: 5, 15, 30 minutes, 1, 2 or 4
  hours, or Never** (30 minutes by default). Orion suspends after five
  minutes; Summit starts more cautiously because an unloaded tab loads
  again when selected.
- **Keep these sites awake:** host names separated by commas (a site's
  subdomains count too). Their tabs are never unloaded by Energy Saver and
  never named by the busy-tab notice ([task-manager.md](task-manager.md)).
  The notice's **Always for This Site** adds a site here. Forget This Site
  removes it.

While Energy Saver saves:

1. **Pages run in WebKit's low power mode.** `requestAnimationFrame` and the
   rest of the page's rendering updates run 30 times a second instead of
   60, and DOM timers are aligned more widely
   (`Page::handleLowPowerModeChange`, `ThrottlingReason::LowPowerMode`,
   as Helium's Energy Saver frame cap). On air/OS the page's compositor
   also composes at most 30 frames a second, so scrolling and CSS
   animations follow the same 30 Hz. Unlike Safari's Low Power Mode,
   videos still start by themselves (WebKit would make an autoplaying video
   wait for a click; Summit's engine leaves that out) and play at their own
   frame rate.
2. **Background tabs not used for the chosen time are unloaded**, one a
   check every 10 s, the longest unused first, with the same unloading as
   [tab-discarding.md](tab-discarding.md); a tab's last use is the one
   `TabHygiene` keeps (selected, left or restored, kept across restarts) or
   the last time it was on screen, whichever is later (the tab keeps its place, title,
   back/forward list and scroll position, and loads again when selected).
   A tab stays loaded when it:
   - is on screen (selected, tiled or previewed; the selected tab of a
     minimised window too);
   - plays sound, uses the camera, microphone or screen, or keeps the screen on;
   - shows the answer to a form that was sent (POST: loading it again
     would send the form again);
   - has a form with changes not sent (a text field, text area, check box,
     radio button or list that differs from what the page loaded with;
     asked from Summit's own script world just before unloading, and asked
     again ten minutes later);
   - started a download that is still running;
   - is on the keep-awake list, or an extension set `autoDiscardable: false`;
   - is off the record, has Developer Tools, Reader view, Picture in
     Picture, full screen, a crash or load-error page, or is still loading.
   The status line says which tab was unloaded.
3. **Summit's own periodic work runs four times less often:** feed checks,
   content-blocker list updates (at least once a day) and automatic sync.
   Work already scheduled keeps its time.

## How

- `src/core/EnergySaver.{h,cpp}`: the rules every front end follows: the
  modes (`Saving(mode, PowerState)`), the keep-awake list, the unloading
  policy and its vetoes (`TabsToUnload`, `UnloadVeto`), the changed-form
  check (`kEditedFormScript`), and `SetSavingNow()`/`BackgroundInterval()`
  for the schedulers in `Feeds.cpp`, `ContentBlockerService.cpp` and
  `CloudSync.cpp`. Profile: `"energySaver": {"mode", "unloadAfterMinutes",
  "keepAwake", "busyTabWarnings"}`.
- Engine: the UI process sends `WebProcess::SetLowPowerModeSummit` to every
  web process (and to those started later, from `didFinishLaunching`); each
  page gets `Page::setLowPowerModeEnabledOverrideForTesting(true)`, and back
  to the device's own state when saving stops (power-profiles-daemon's on
  the GLib ports; never on air/OS, whose generic `LowPowerModeNotifier`
  says no). Hosts call `BWebKitSetLowPowerMode(bool)` (air/OS,
  `WebKitDiagnostics.h`) or `webkit_summit_set_low_power_mode()` (WPE).
  `HTMLMediaElement` skips `RequireUserGestureForVideoDueToLowPowerMode`
  under `USE(SUMMIT)`.
  On air/OS `DrawingAreaCoordinatedGraphics::renderingUpdateFramesPerSecondChanged`
  tells the `ThreadedCompositor`, which keeps its frames 1/30 s apart.
  The view's state says `"postPage"` for an answer to a POST.
- air/OS: the application reads the ACPI batteries as PowerStatus does
  (`src/ui/PowerSource.cpp`, `/dev/power/acpi_battery/N`: on battery when one
  discharges) every 30 s, and sends each window `kEnergyTick` every 10 s
  (`BrowserWindowEnergy.cpp`).
- Linux (GNOME and KDE): UPower's `OnBattery`, GLib's power-profile
  monitor and `linux/common/Energy.cpp`; see [linux.md](linux.md).
- `SUMMIT_ON_BATTERY=1` (or `0`) pretends to run on battery (on mains), for
  tests.

## Tests

- `tests/EnergySaverTests.cpp` (host): modes and power, keep-awake rules,
  the unloading order, every veto, the next due time, the profile's round
  trip; `tests/SiteForgettingTests.cpp`: Forget This Site removes a
  keep-awake site.
- air/OS VM: see "Measured" below.

## Measured

18 December 2026, air/OS x86_64 QEMU VM (6 vCPUs, llvmpipe, no battery:
`SUMMIT_ON_BATTERY=1` against `0` with "On battery"), this branch's engine
and app. CPU is the sum of all Summit processes as the Task Manager counts
it (share of one core), mean of six 10 s samples, 30 s after the page
loaded, five hidden idle tabs open; four runs each, ABBA. VM numbers, not a
laptop's power draw.

| Shown page | Mains | Energy Saver | Frames |
|---|---|---|---|
| Idle page | 0.5 % | 0.45 % | — |
| Canvas animated by `requestAnimationFrame` | 34.2 % | 18.3 % | rAF 60 → 30 a second |
| CSS animation | — | — | compositor 60.0 → 30.0 fps (`frame_stats`) |
| Muted looping video (WebM, 24 fps, software decoding) | 34.4 % | 33.3 % | 24 video frames a second both |

Video at 24 fps is below the 30 fps cap, so Energy Saver changes nothing
there (the difference is within the runs' spread). Before the engine left
out WebKit's low power autoplay rule, the same video stayed paused while
saving (0 frames, 2.4 %): hence the change above.

Unloading, Energy Saver Always, 5 minutes: of eight tabs (two idle pages, a
form with typed text, the answer to a POST, a tab playing sound, one whose
download was running, a hidden page spinning a worker, and the shown tab)
Energy Saver unloaded the two idle pages and the spinning page 5:00–5:30
after they were last shown, one per 10 s, and kept the other five (the log
says "kept a tab with a changed form" for the form). Selecting an unloaded
tab loaded it again.

## Android (#694)

Settings › Tabs and appearance › Energy Saver has the same choices, except
that the first is **With Android's Battery Saver**: a phone is on battery most
of the day, so being on battery alone does not turn it on.
`browser/EnergySaver.kt` listens for Battery Saver and gives the mode to the
engine (`webkit_summit_set_low_power_mode`, exported on Linux and Android) and
to the shared core (`EnergyJni.cpp`), which slows Summit's own periodic work
and picks the tab to unload. A tab stays loaded while it plays sound, uses the
camera or microphone, has a changed form, shows a form's answer (POST), shows
an article in Reader view, or is on the keep-awake list. Tabs are looked at
while Summit is on screen; in the background, and when memory is short,
Android's own limits on loaded pages apply as before, without these
exceptions.

Checked on the phone emulator (22 December 2026): `requestAnimationFrame` ran
at 60 a second, at 30 with Battery Saver on, and at 60 again after it. With a
one-minute limit two plain tabs were unloaded and a tab with typed text was
kept.

## Windows (#948)

Preferences › Browsing › Energy and memory has the same choices, and saves on battery or while Windows' own battery
saver is on. `windows/EnergySaver.cpp` reads `GetSystemPowerStatus` when Windows says that the power changed
(`WM_POWERBROADCAST`) and looks at the tabs every 10 s while it saves. The engine's low power mode is its export
`WKSummitSetLowPowerMode`; with an engine that lacks it, pages keep their frames and the rest works.

## Not done

- Freezing hidden tabs (#617) is not on main yet; when it lands, Energy
  Saver should freeze a tab before unloading it.
- Pinned tabs are unloaded like others (Ardia does too); a pinned web app
  that must stay awake goes on the keep-awake list.
- `beforeunload` handlers are not asked; changed forms are.
