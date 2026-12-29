# First-run setup (#647)

A new profile starts with a short setup sheet over the first window (after
Helium's onboarding and Zen's welcome; ideas only, none of their code). It is
where Summit first asks about its own connections (#625): until the sheet is
finished, Summit makes none of them.

## What the user sees

- **Welcome.** What the defaults are (trackers and ads from other sites
  blocked, fingerprinting noise (not on Windows yet, #949), DuckDuckGo search, a few connections of
  Summit's own, none made yet) and two buttons: **Use Recommended Settings**
  keeps exactly today's defaults and closes the sheet; **Customize…** goes
  through four pages with **Back** and **Next**, and **Done** on the last.
- **Summit's own connections.** "Summit may make its own connections" (the
  master switch) and one checkbox per switchable connection (updates,
  filter lists, safety lists, link cleaning rules, translation models,
  feeds, breach check…), each with where it goes as its tooltip. The
  connections the user sets up (secure DNS, Sync, Tor, Proxy time zone)
  are not here: their settings are their switch.
- **Search engine.** The engines Summit knows, DuckDuckGo first, each with a
  line about it.
- **Protection.** Standard, Strict or Off (the content blocking levels of
  Preferences › Privacy), with what each does; Off also turns
  fingerprinting protection off.
- **Bookmarks, passwords and links.** **Import Bookmarks and History…**
  (WebPositive, or an exported bookmarks file, as File › Import does);
  passwords: Summit saves them (encrypted, on this computer), 1Password or
  Bitwarden (the extension's store page opens when the sheet closes), or
  none; **Make Summit the default browser** (off unless ticked, and greyed
  out when it already is).

Every choice lands in the profile as the matching preference would set it,
so Preferences shows it afterwards and it can be changed there. **File › Run
Setup Again…** shows the sheet again (closable this time) with the
profile's current choices on every page; its first button is **Keep Current
Settings**.

## When it is shown

- For a profile without `"setupDone": true` in `profile.json`: a new
  profile. A profile saved before #647 counts as done (it has answered
  #625's questions already), so updating Summit does not show it.
- Not with `--no-first-run`, not for WebDriver automation, and not when the
  MCP server is on (`SUMMIT_MCP=1` or the profile's `mcp.enabled`): test
  profiles go straight to the window. Summit says why on stderr ("Summit:
  first-run setup skipped (mcp)"). The connections are then as the profile
  says, and the sheet comes at the next start without them.

## How it works

- `src/core/FirstRun.{h,cpp}`: the choices (`Choices`), what "recommended"
  means for a profile (`Recommended`: its current values, so applying them
  changes nothing but `setupDone`), `Apply` (connections and the accepted
  services schema, search engine, protection level, fingerprinting,
  passwords), the protection levels and engine texts, the password managers'
  store pages, and `SkipReason`.
- `src/core/OwnConnections.h`: `HoldOwnConnections(true)` while the sheet is
  pending: `OwnConnectionAllowed()` refuses every switchable connection and
  the "off" text reads "X waits until Summit's first-run setup is finished."
  The application releases the hold when the sheet is done and starts the
  list, safety and link-rule updates that waited.
- air/OS: `src/ui/FirstRunWindow.{h,cpp}`, a sheet (modal to its window,
  `BCardLayout` pages) that sends `kFirstRunDone` with the choices to the
  application (`src/main.cpp` `FirstRunDone`), which applies them, saves,
  makes Summit the default browser if asked, and opens the password
  manager's page.
- Windows: `windows/FirstRun.cpp`, one dialog whose pages change, also used for
  Preferences › Summit's own connections; it lists the connections that Summit for
  Windows makes. The default browser is chosen in Windows' settings, which it
  opens.
- Linux ([linux.md](linux.md) "First-run setup"): GNOME an `AdwDialog`
  with an `AdwNavigationView`, KDE a `QWizard`, applied by
  `Browser::finishFirstRun` (`linux/common/Setup.cpp`). Checked: on both,
  Use Recommended Settings changes only `setupDone`; GNOME's Customize
  pages.
- Tests: `tests/FirstRunTests.cpp` (new and older profiles, Use Recommended
  Settings changes only `setupDone` in the saved JSON, customized choices
  land and survive a reload, the hold, the skip reasons).
