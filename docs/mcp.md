# Built-in MCP server: debugging Summit from the outside

Added 17 October 2026. Summit can run its own [Model Context Protocol](https://modelcontextprotocol.io)
server, so a client such as Claude Code can look inside the running browser
on the machine that shows a problem. It reaches what the system-wide
`airos_mcp` cannot: the browser's tabs and their pages (through the Web
Inspector protocol), the engine's processes from the inside (JavaScript heap,
caches, media players and their decoders, compositors and the GL renderer),
the frames delivered to each view, a log of everything Summit and its engine
processes write to stderr, stack traces and a sampling profiler for any of its
processes. It is off unless it is turned on.

Summit for Linux has the same server with a Linux tool set; see
[linux.md](linux.md#debugging-tools-mcp-server). Summit for Windows has the
server with a part of the tools; see
[windows.md](windows.md#debugging-tools-and-summit-cli).

## Turning it on

**Preferences › Developer › Let debugging tools connect to Summit (MCP
server).** The first time, Summit makes a random access token (64 hex
digits) and keeps it in the profile (`profile.json`, `"mcp"`). The tab shows:

- **Port** (default 7790; Enter applies a change) and **Only from this
  computer** (on by default since #488: it listens on 127.0.0.1; untick it to
  listen on every interface). Profiles saved before #488 start again on this
  computer only.
- **Also in private and Tor windows** (off by default): without it the tools
  do not see private and Tor windows at all (`tabs` leaves them out, a tab
  id in one is refused, `open_window` does not open one).
- **Status**: the addresses it listens on, the number of tools, requests
  answered and the last client. A port in use is reported here.
- **Copy Client Configuration**: the server's address and token, as an
  `mcpServers` entry and as a `claude mcp add` command.
- **New Access Token…**: clients with the old one can no longer connect.

The environment overrides the profile, for test copies started by a script:
`SUMMIT_MCP=1` (or `0`), `SUMMIT_MCP_PORT`, `SUMMIT_MCP_TOKEN`,
`SUMMIT_MCP_LOCAL=0` (every interface), `SUMMIT_MCP_PRIVATE=1` (private and
Tor windows too). Preferences then say "(set by SUMMIT_MCP in the
environment)". These are testing switches: an installed Summit ignores them
unless it was started with `--testing` (#411), and then every window says so.

While a client is using the tools, the address bar shows a robot icon and
diagonal stripes, until 20 seconds after its last tool call. Hover over the
robot to see the client's name, the address and port, and any open WebDriver
automation socket. A server that only listens, and a client that is connected
but idle, show nothing; Preferences › Developer says whether the server is on.
Private and Tor windows show it only when clients may reach them.

Connecting from the build host:

```sh
claude mcp add --transport http summit http://192.168.1.103:7790/mcp \
    --header "Authorization: Bearer <token>"
```

Two Summits with the server on need different ports; the second reports the
port as in use.

## Security

Whoever has the token can read every page and act in it (run JavaScript,
type, navigate, kill web processes). The transport is plain HTTP, as for
`airos_mcp`, so the default is **Only from this computer**; for a client on
another machine prefer an SSH tunnel (`ssh -L 7790:127.0.0.1:7790 host`) to
unticking it, and untick it only on a network that is your own. If no random
token can be made (`/dev/urandom` unreadable) the server stays off. Requests
without the bearer token are refused (constant-time compare), `GET /health`
included,
and requests that carry a browser `Origin` header are refused too, so a web
page cannot reach the server through DNS rebinding. The token is not echoed
back by `summit_info` or `environment`.

**Clients and approval (#648).** Each `initialize` starts a session: the
answer's `Mcp-Session-Id` header names it, the client sends it back with
every request, and `DELETE /mcp` with it ends the session. A request naming
an unknown session (Summit restarted, or the session ended) gets 404, and
the client initializes again, as the protocol says. Sessions without a
request for 15 minutes end. Preferences › Developer › **Ask before a new
client acts** (on in new profiles; off in profiles saved before #648, so
test profiles and existing setups keep working) shows, at a new client's
`initialize`, "“Claude Code” wants to control Summit" with **Deny**,
**Allow Once** (this session), **Allow for 30 Minutes** (this client name
from this address, new sessions included) and **Always Allow** (kept in the
profile as `mcp.approvedClients`, "name@address"; **Forget Allowed Clients**
empties it). Clients from another computer are asked whatever the setting
(unless always allowed). Denied or unanswered (2 minutes): 403, and the text
tells which. The question closes within a second when the client ends its
connection, and an answer after that allows nothing and is not remembered
(#838). Requests
without a session are still answered from this computer, for older
clients; from another computer they must initialize first when asking is on.
A copy started with its token in `SUMMIT_MCP_TOKEN` (a test script drives
it, and nobody is there to answer) is not asked; `SUMMIT_MCP_ASK=1` asks
anyway and `=0` never asks. Like the other `SUMMIT_MCP` switches, these work
in a release install only when it is started with `--testing`.

Only the server inside Summit can ask Summit's windows and application thread
its questions (#427): the `kMcpRequest` messages, and the input-synthesis
flag the server sets, are ignored when another program sends them, so no local
program drives Summit without the token. The engine processes' diagnostics
port answers only the Summit that started them.

## Tools

Tabs are named `WINDOW.TAB` (`1.2`), as `tabs` lists them; without `tab`
a tool works on the front window's selected tab.

| Group | Tools |
|---|---|
| Browser | `summit_info` (versions and packages, processes and roles, display and accelerant, environment, log state), `tabs` (every window and tab: address, load state and errors, web process, frames in the last second), `page_protections` (what the shield panel shows for a page: requests blocked, served a stand-in or stopped as cloaked trackers, cross-site cookies withheld, HTTPS upgrades and hidden cookie notices, by site with the filter list, and the site's own protection choices; `reads`: what scripts read that tells machines apart, #471), `privacy_test` (Summit's privacy self-test, #473: each protection's verdict and the failures), `open_tab`, `navigate`, `tab_control` (reload, stop, back, forward, select, close, zoom, devtools), `preferences` (`show` opens the window on a tab), `containers` (containers, temporary ones, website rules, the container new tabs open in and which containers windows hold; creates, changes and removes them as Preferences › Containers does, opens a tab in a new temporary container, says which have a history of their own, and sets a site choice such as Compatibility mode as the shield panel does, #628/#634/#635), `updates` (the build that runs, the last update check, the update window; `do` checks or presses its buttons), `clear_data` (clears history, site data and/or cache as Preferences › History and Data does; `pending` counts removals still running), `bookmarks` (the tree with ids; `import` or `export` a path as the File menu does), `downloads` (the downloads panel's list with ids and states; `do` starts, pauses, resumes, cancels, retries or removes one as the panel's buttons do, or clears the list), `extensions`, `extension_control` |
| Views and input | `screenshot` (screen, window or page as on screen), `page_frame` (the last frame the engine presented to the view, device pixels), `page_render` (the page as WebCore paints it), `frame_stats` (frames per second and gaps; `scroll=true` measures a wheel burst), `snapshot` (interactive elements with refs, below), `click` (an element by ref, role and name, text or label, or coordinates; also an extension's toolbar button: `extension` with kind `move` pre-loads its popup, `click` opens it), `type_text`, `select_option`, `press_key`, `scroll` |
| Pages (Web Inspector) | `evaluate`, `console`, `network` (with `request=SERIAL` for headers and body), `dom`, `page_metrics` (navigation timing, FCP/LCP, resources, DOM size, animation frame rate), `page_media`, `timeline` (main-thread time by kind, rendering frames, longest tasks), `resource_usage` (CPU and memory samples, including worker CPU), `layers` (compositing layers, memory, paint counts, reasons), `heap` (objects and bytes per class; gc), `inspector` (any protocol command), `page_detach` |
| Engine | `engine_report` (a web or network process's pages, memory, media, graphics/compositor, network topics; or this browser's view of its processes), `media` (players, decoders, frames presented and dropped), `graphics` (view presentation, compositor and GL renderer, frames delivered, screen mode), `memory_action` (gc, release-memory; release-free-memory for the network process, #620) |
| Processes | `processes` (CPU and memory of every Summit process), `threads` (states, waits, CPU per thread), `memory` (areas by kind), `cpu` (the whole machine), `stacks`, `profile`, `logs`, `syslog`, `crash_reports`, `environment`, `set_environment`, `restart_process` |

## Agent browsing (#648)

For an agent that uses sites rather than debugs them (after Ardia's
`ardia browse`; the idea only, none of its code):

- **`snapshot`**: the page's interactive elements and headings as short
  lines with role, accessible name, state and a ref:

  ```
  # Example Login
  url: http://10.0.2.2:18590/login.html
  - heading "Sign in to Example" [level=1]
  - textbox "Email address" [required] [ref=e4]
  - textbox "Password" [required] value="•••" [ref=e5]
  - checkbox "Keep me signed in" [unchecked] [ref=e6]
  - combobox "Language" value="English" [ref=e7]
  - button "Sign in" [ref=e8]
  - status "Welcome, Ada"
  ```

  Links carry their address (`-> /wiki/Main_Page`), fields their value
  (passwords as dots), lists the option chosen; status and alert text is
  listed without a ref, so the answer to a form shows. `limit` (default
  400) caps the lines; the rest are counted.
- **`click`, `type_text`, `select_option`** take an element instead of
  coordinates: `ref` from the last snapshot, or `role` and `name`, or
  `name` alone, visible `text`, or a field's `label` (or placeholder). Two
  equally good matches are refused ("use a ref"). In the selected tab the
  element is scrolled into view and clicked or typed into with real input
  messages (the page sees trusted events and a user gesture); in a
  background tab the element's own `click()`, or its value set with `input`
  and `change` events. `click` takes `button`, `clicks` (or `count`) and
  `modifiers` for these too; anything but a plain click needs the tab on
  screen and nothing over the element. `type_text` takes `clear` (replace the text) and
  `submit` (Enter, or the form's submission in a background tab).
  On Linux and Windows `click` also takes `button` (`right`, `middle`),
  `count` (2 for a double click) and `modifiers` (`"Ctrl+Shift"`) for an
  element; these need the tab on screen and nothing over the element.
- **Refs** are kept in Summit's isolated world of the tab
  (`BWebKitView::EvaluateJavaScriptIsolated` with `keepWorld`): the page
  cannot see the script, its refs or the built-ins it uses. They last for
  one document: after a navigation a ref answers "stale or unknown: take a
  new snapshot".
- **`open_tab` with `agent`**: the session's own tab, opened in the
  background (unless `select`), closed when the session ends (`DELETE`, 15
  idle minutes, or Stop). **`lean`**: the tab's pages load no images and
  preload no media (`leanLoading`, a page setting of the engine).
- **Who is in control.** A tab an MCP client acted in during the last 20
  seconds, or one of its agent tabs, has an orange dot on its icon in the
  tab strip. Select that tab and hover over **Stop** in the toolbar to see the
  client's name from `initialize`. Clicking Stop ends
  the session immediately, closes its agent tabs, and makes the client's
  next request return 403. The client must initialize again and get
  approval again if required.

On three sites an MCP client finished a task with `snapshot` and element
actions only (18 December 2026, air/OS VM, 100 %): Wikipedia's search form
(`type_text` into the searchbox by ref with `submit`: the article opened), a
login form fixture (email by label, password by ref, a checkbox by role and
name, a language list with `select_option`, Sign in: "Welcome, Ada" in the
next snapshot), and DuckDuckGo's settings page (Safe Search to Strict,
Instant Answers off, Save and Exit; both kept after reloading). Sizes of the
answers, against `dom` of `html` (the whole document, as before #648);
tokens about bytes / 4:

| Page | `dom` html | `snapshot` | Smaller by |
|---|---|---|---|
| Wikipedia, Main Page | 441,381 B (~110,000 tokens) | 19,383 B (~4,800) | 96 % |
| Wikipedia, an article | 775,230 B (~194,000) | 25,401 B (~6,400; first 400 elements) | 97 % |
| DuckDuckGo settings | 63,283 B (~15,800) | 4,004 B (~1,000) | 94 % |
| Login form fixture | 2,189 B (~550) | 483 B (~120) | 78 % |

A field without a usable name (a settings row's switch labelled "On", a
list with no label) is named by the text beside it in its row ("Instant
Answers: On", "Region"), and a click on an input hidden behind its label (a
switch) clicks the label.

How it works: `src/core/McpAgent.{h,cpp}` makes the scripts (they run in an isolated script
world);
`src/core/McpClients.{h,cpp}` keeps sessions, approvals, driven tabs and
agent tabs (`tests/McpClientsTests.cpp`); `src/core/McpHttp.cpp` starts and
checks sessions; `src/ui/McpAgentTools.cpp` has `snapshot`,
`select_option` and the element path of `click` and `type_text`;
`BrowserWindow::McpIsolated` runs the scripts and answers when the engine
replies; `src/ui/McpApproval.cpp` is the question.

Summit for Linux has the same tools, marks, Stop and question on GNOME and
KDE ([linux.md](linux.md) "Agent browsing"); checked there with the login
fixture by label, role and name.

Some ways to use them:

- **A tab hangs.** `tabs` (its web process), `engine_report` with that tab
  (is `mainThread.responsive` false?), `threads` (is the main thread running
  or waiting, and on what?), `stacks` with `filter` on the main thread's name.
  `restart_process` ends the process and loads its tabs again.
- **Scrolling or animation stutters.** `frame_stats` with `scroll=true`,
  `timeline` with `scroll=true` (main-thread work), `graphics` (compositor
  render times, direct present), `profile` of the web process while it
  happens, `layers` for oversized or repainting layers.
- **Video plays badly.** `media` (which decoder: a named add-on such as
  amduvd, cedar or rpi_mmal, or libavcodec; frames presented and dropped),
  `page_media` (what the page sees), `frame_stats`, then
  `set_environment SUMMIT_MEDIA_PLAYBACK_TRACE=1` or `SUMMIT_MSE_TRACE=1`,
  `restart_process` and `logs`.
- **Memory grows.** `processes`, `memory` with `all=true`, `engine_report`
  topic memory (`memory.mimalloc`: the bytes in
  use, the pages' capacity, abandoned pages, by block size; compare with
  `javaScriptHeap.capacityMiB`), `system.availableMiB` (RAM left; `freeMiB`
  counts swap), `resource_usage` with `cpu=false`, `heap` (and
  `heap action=gc`, then again), `memory_action`.
- **CPU is busy.** `cpu` (which team), `threads` (which thread), `profile`
  (which functions, self and inclusive).
- **An extension misbehaves.** `extensions` (loaded, errors, notices), `logs`
  filtered by its name (its pages' console), `extension_control` to restart
  it, `open_tab` with its `baseURL` pages to inspect them with the page tools.

## CPU and memory recordings

`resource_usage` records the Inspector's `CPUProfiler` and `Memory` events.
It accepts `tab`, `seconds` (1–60, default 3), `cpu` and `memory` (both true
by default). The result contains timestamped `cpu` and `memory` arrays,
the tab ID and whether its process changed during the recording. A failed
stop is reported in `stopErrors`; an unsupported engine returns its protocol
error. Concurrent resource recordings on the same tab are rejected.

The native collector samples about every 500 ms while observed. CPU is a
percentage of one core, so a process using multiple cores can exceed 100%.
Thread samples identify the main thread, WebKit threads and workers, including
workers' Inspector target IDs. Process CPU includes work by threads that
exited between samples and excludes the resource collector's CPU. CPU deltas
reset when collection resumes; baseline samples report zero. Recordings in
pages sharing a process also share its collector.

These measurements describe the inspected **WebProcess**, including other
pages sharing it. JavaScript memory is the page VM's heap and owned allocations;
JIT memory is process-wide committed executable memory. Images covers the
decoded image cache, and Layers covers tracked coordinated tile buffers.
The Page allocator category is unavailable and remains zero. Other is the
nonnegative remainder of resident area estimates after attributed allocations.
The OS reports cache-backed area sizes; shared mappings can be counted more
than once, and allocation counts are not private physical-memory totals.

Memory counters are collected on the page's main thread. Set `memory=false`
to keep CPU collection independent of a busy main thread; delivery of the
Inspector events still waits for that thread to run. This tool does not
provide JavaScript stack samples or add a Timelines pane to the native
Developer Tools window.

Native acceptance and exact build evidence: [22 October 2026 resource-usage
report](resource-usage-2026-10-22.md).

## How it works

- **Server.** `src/core/Mcp.{h,cpp}` is the protocol (JSON-RPC 2.0, MCP
  2025-06-18 back to 2024-11-05, tools only) and `src/core/McpHttp.{h,cpp}`
  the streamable HTTP transport (POST `/mcp`, `GET /health`, both with the token),
  on plain sockets and threads; `tests/McpTests.cpp` covers both on the host.
  `src/ui/McpService.{h,cpp}` starts and stops the server for the settings.
  Tools run on the connection's thread.
- **Nothing waits for a hung thread.** What belongs to a window or to the
  application is asked of its looper with a timeout (`McpAsk`); a looper that
  does not answer is reported as busy or hung, which is itself a finding.
  The application thread runs WebKit's main loop, so this matters. What the
  operating system knows (teams, threads, semaphores, areas) needs no looper.
- **Pages.** One `BWebKitInspectorSession` per tab, made on first use and kept
  (`src/ui/McpPageTools.cpp`). `src/core/McpInspector.{h,cpp}` routes the
  protocol: console and network go to the developer tools' model
  (`devtools::Session`), the tools' own commands carry identifiers from 10⁹ up
  and their answers are kept until taken; a page that moves to another
  process gets the commands that were waiting. The engine announces a page's
  target only to its first connection, so a session made while the Developer
  Tools are open is told it (`page-` and the tab's page identifier).
  Registration also queues an initial drain: the engine can announce messages
  before the session enters the lookup map, and coalesces further announcements
  until those messages are taken. This avoids a lost first notification leaving
  every page command waiting indefinitely.
- **Engine diagnostics** (engine patch): every web and network process starts
  a thread that waits on a port named "WebKit diagnostics"
  (`Shared/haiku/ProcessDiagnosticsHaiku.{h,cpp}`). Topics that only the main
  thread can read are collected there within a time limit; the answer says
  when the main thread did not get to it. Providers: `WebProcess/haiku/WebProcessDiagnosticsHaiku.cpp`
  (pages, memory, media, graphics) and the network process's curl workers
  (`CurlRequestScheduler::workerStatesHaiku`). The compositor reports its GL
  strings and every frame's time (`ThreadedCompositor.cpp`); the Haiku media
  players describe their decoder and frames in `engineDescription()`. The
  public API is `WebKitDiagnostics.h` (`BWebKitDiagnostics`,
  `BWebKitProcessDiagnostics`) and `BWebKitView::Diagnostics()` and
  `CopyPresentedFrame()`; views' state notifications carry `processID` and
  `pageIdentifier`.
- **Stacks and profiles** come from Summit itself started as
  `Summit --mcp-debug-helper stacks|profile …` (`src/ui/McpDebugHelper.cpp`):
  a short-lived debugger that attaches to the team, stops each thread for an
  instant (stacks) or runs the kernel's sampling profiler (profile), and
  detaches. A separate process can debug the browser's own team too. Stacks
  give the frame-pointer chain (WebKit keeps frame pointers) and the code
  addresses found on the stack; names come from libdebug and the libraries'
  exported symbols. Haiku's `Debugger --save-report` was tried first: on a
  running team it lists no stacks, and the web process it reported on exited.
  **JIT code** (JavaScript, the engine's thunks) has no image: it is named
  `Baseline: render#AbCd+0x1c (JIT)` from JavaScriptCore's JITDump files
  when the process writes them. (Before 26 Oct a process with
  `JSC_useJITDump=1` stopped at start: `JSC::initialize()` started JITDump's
  writer thread before the main thread was WTF's first, which
  `initializeMainThread` asserts; `InitializeWebKit2` now registers the main
  thread first on Haiku.) Turn them on for a tab with
  `set_environment` `JSC_useJITDump=1` and `JSC_jitDumpDirectory=/tmp`, then
  `restart_process` (the files, `jit-THREAD-PROCESS.dump`, are read from
  `/tmp`, or `SUMMIT_JIT_DUMP_DIRECTORY`; delete them afterwards: they hold
  the generated code too). Reader: `src/core/JitDump.h`, host test
  `tests/JitDumpTests.cpp`.
- **Log.** When the server starts, Summit's stderr becomes a pipe that a
  thread copies to where it went before and into memory (8 MiB, 40000
  lines). Engine processes started afterwards inherit it, so their traces and
  warnings are kept; the server also turns on
  `SUMMIT_TRACE_EXTENSION_CONSOLE` (unless set) so extension pages' console
  messages are there.
- **Frames per view.** A message filter on every tab's view keeps when the
  last 1024 frames arrived (`src/ui/FrameHistory.h`).

## The summit-cli command

`summit-cli` (#738) drives the running Summit from a shell, a script or an
agent without an MCP client. It is a small client of this server, so the same
switch, token, approval and private window rules hold; it reads the port and
the token from the profile, which only its owner can read, and speaks only to
this computer.

```
summit-cli tabs
summit-cli open https://example.com --background
summit-cli wait 1.2 --title Example
summit-cli read 1.2
summit-cli --json call network '{"tab": "1.2"}'
summit-cli watch            # one JSON line per tab event
```

`summit-cli --help` lists the commands, `summit-cli tools` everything
the server offers. Each run is a session of its own named "summit-cli": Allow
Once is for that run, Allow for 30 Minutes and Always Allow for the later
ones. The exit status tells apart a failure (1), wrong usage (2), no running
Summit (3), a refusal (4) and a wait that timed out (5). `--profile FOLDER`
names another profile than the default one.

The commands and answers are in `src/core/CommandLine`, the program in
`tools/cli/summit-cli.cpp`. The front ends name some arguments differently;
the command reads the server's tool list and fits its calls to it.
`tests/CommandLineTests.cpp` runs the program against the real transport.
On Windows it is `summit-cli.exe` beside Summit
([windows.md](windows.md#debugging-tools-and-summit-cli)).

## Testing

Host: `tests/McpTests.cpp` (protocol, HTTP parsing and responses, a real
socket round trip, the inspector channel, timeline and heap summaries) and
`tests/McpClientsTests.cpp` (sessions, approval kinds and their expiry, Stop,
idle sessions closing their agent tabs, the transport's 404 and 403, the
profile fields).

On 21 October 2026, the registration fix was checked against the native engine
on air/OS: Excalidraw page evaluation timed out before the fix, then succeeded
afterward through five detach/reattach cycles, including during navigation.

The same day's scroll-burst fix preserves `x`, `y`, `dx` and `activate` when
`count` is supplied. Previously bursts ignored these arguments, so a targeted
horizontal notch did nothing and a vertical notch could scroll the page behind
the intended container. `tools/test-scroll-snap.py` checks both snap axes,
direction reversal, targeted bursts and invalid coordinates/deltas through the
native browser. It passed at 100% and 200% against engine `31a91fe`. Serve
`tests/fixtures/scroll-snap.html`, set `SUMMIT_TEST_MCP_TOKEN` for an isolated test
browser, and pass `--mcp-url`, `--tab` and `--fixture-url` to the script.

On the laptop (17 October, test copy `/boot/home/claude-test/swmcp`, profile
`pmcp`): every tool was called against Wikipedia, a VP9 video and
example.com. The preference path was checked without environment overrides:
off by default; `prch mcp_enabled=true` (what the checkbox sends) started it
on the chosen port with a new token saved in the profile; a wrong token got
401; **Only from this computer** refused the network and answered 127.0.0.1;
turning it off stopped it. A page made to spin for 8 s showed
`mainThread.responsive: false`, its main thread running at one core, and its
stack in the JavaScript interpreter under `Runtime.evaluate`.

## Limits

- The ScriptProfiler gives no JavaScript stack samples
  (`ENABLE_SAMPLING_PROFILER` remains off). `resource_usage` records CPU and
  memory counters; use `profile` for the existing native sampling tool.
- JIT code has no symbols: such frames show as addresses, and frames in
  functions that are not exported take the nearest exported name.
- A blanked desktop captures black (`screenshot` says when `screen_blanker`
  runs); frames put straight into the screen (direct present) are not kept for
  `page_frame`.
- Extension background pages are reached with `extension` (the identifier or
  `baseURL` the `extensions` tool gives) in place of `tab`, by `evaluate` and
  `console` (`BWebKitInspectorSession::CreateForExtension`, which starts a
  background that is not running). A Manifest V3 service worker runs in the
  background's generated page, whose own world is what `evaluate` reaches.
  Extension console output is also in `logs`.
- The page tools need the tab's page to have a web process. An unloaded tab
  (Unload Tab, `tabs.discard`, or a restored background tab not yet
  selected) is refused after up to 3 s with "tab N is unloaded":
  `navigate` or select it first. Until 27 Oct the tools made an inspector
  session on the unloaded page, which never reached it, not even once the
  tab had loaded (every later call to that tab timed out). Checked on the
  X399 with a restored tab and a `tabs.discard`ed one.
- Most `SUMMIT_*` switches are read once when a process starts:
  `set_environment` applies to processes started afterwards
  (`restart_process`).

On 25 October 2026 (X399, mx120 build), `evaluate` with `extension` read the
background-page fixture's global (`tests/fixtures/extensions/background-page`)
from its `_generated_background_page.html` and called `chrome.runtime`;
`console` then listed a message logged after the session attached. An
unknown extension times out with a hint to check the `extensions` tool.
