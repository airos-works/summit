# Hardening (security audit of 5 December 2026)

What Summit does against a compromised web process, a local program or a
network neighbour, from the audit's issues #427, #488, #454, #476, #461, #456,
#457 and #458 (tracker #406). Privacy features are in `browser-privacy.md` and
`link-and-network-privacy.md`; the debugging server in `mcp.md`; WebDriver in
`webdriver.md`.

## Remote control (#427, #488)

- Summit's windows and application thread answer the MCP server's questions
  (`kMcpRequest`) only when the message comes from Summit itself
  (`McpRequestFromSummit`: `BMessage::IsSourceRemote()`); the server's
  input-synthesis flag (`mcp`) counts only in Summit's own messages; a
  scripted answer to a passkey or card list (`'ALTB'`) needs
  `SUMMIT_SCRIPTED_PROMPTS=1` from another program (#422). So `hey` or any
  other local program cannot drive Summit without the MCP token.
- The engine processes' diagnostics port (`ProcessDiagnosticsHaiku.cpp`)
  answers only when the reply port belongs to the UI process that started
  them (`getppid()`). Haiku ports have no access control (any team may
  write one, and `set_port_owner` takes any team), so this stops other
  programs and web processes asking each other, not a determined local
  program; on air/OS every program already runs as the user.
- The MCP server listens on 127.0.0.1 unless "Only from this computer" is
  unticked (profiles saved before keep it ticked again: the setting is now
  saved as `"network"`); it reaches private and Tor windows only with "Also in
  private and Tor windows"; it stays off when no random token can be made;
  `/health` needs the token. Every window shows an orange **Remote control**
  badge while the server listens or WebDriver's automation socket is open.
- WebDriver: `summitdriver` listens on 127.0.0.1 by default (`--host=all` for
  every interface; Host and Origin are checked upstream); Summit opens the
  automation socket only on 127.0.0.1 (`SUMMIT_REMOTE_AUTOMATION=1`, a
  testing switch, allows another address) and, for the everyday profile, only
  with Preferences › Developer › "Allow remote automation (WebDriver) of this
  profile". The socket listener refuses an address it cannot parse instead of
  taking every interface.

## Files and the network process (#454)

Blob file access enforcement (`BlobFileAccessEnforcementEnabled`) is on for
Summit (`USE(SUMMIT)` in `UnifiedWebPreferences.yaml`): the network process
backs a blob with a file only when the UI process allowed that web process the
path (file chooser, drag and drop, IndexedDB blobs, a `file://` page). It also
refuses a `file://` load for a web process that was not allowed the path
(`NetworkResourceLoader::startNetworkLoad`). A process that loads a `file://`
page is allowed every file, as Safari's universal read for such processes
(`maybeInitializeSandboxExtensionHandle` now tells the network process "/";
before, it passed a path where a URL was expected and nothing was allowed), and
a grant for a process that is still starting is kept until it connects.
On air/OS a compromised web process can still read files itself (there is no
sandbox yet); on Linux this closes the way round bubblewrap.

## Haiku IPC from web processes (#476)

- `DidCreateSharedTargetHaiku`: the area must belong to the sending web
  process (`get_area_info().team`), sizes are multiplied in 64 bits; anything
  else marks the message invalid (the web process is ended).
- `DirectFrame`: an unknown id only sends the release and FrameDone back to
  the same web process; no check needed.
- `AccessibilityChangedHaiku`: announcement cut to 4096 characters, a node
  list over 8 MB dropped (the screen reader reads the tree again).
- `CheckSpellingForLanguageHaiku` / `GetSpellingGuessesForLanguageHaiku`
  (synchronous): a language tag over 64 characters, text over 1 M characters
  or a word over 1024 is not checked.
- Not done: fuzzing the Haiku receivers with WebKit's IPC testing API.

## Compiled-script cache (#461)

The bytecode cache (`CachedScriptSourceProviderHaiku.cpp`) keeps each
top-level site's scripts in a folder of its own per session (container):
`<profile>/Cache/JavaScript/<build>/<site>-<session>/`. A site can no longer
time whether another site's script was compiled before, and the folder goes
with Forget This Site and with clearing a site's data; clearing by time
removes the files written or read since then. A script with no top-level
site (a file or data page) is not kept. Not done: web processes still write
the files themselves, so a compromised web process can plant bytecode for
another site's folder (JavaScriptCore does not validate bytecode). The fix is
for the network process to own the files (web processes get read-only
descriptors and send new bytecode over IPC) or a MAC whose key web processes
never see; on air/OS it matters once web processes are confined.

## Hardened mode (#456)

Lockdown Mode, as Safari's, for one site (shield panel › "Hardened mode"), for
every site (Preferences › Privacy › "Hardened mode for every site") and always
in Tor windows (Tor Browser's "Safer"). The page loads in a web process of its
own started with `--lockdown` (`ProcessLauncherHaiku.cpp`,
`AuxiliaryProcessMain.cpp`): no JIT (interpreter only), no WebAssembly, no
generational or concurrent GC, no double shapes (as the Cocoa ports set
JavaScriptCore up), and WebKit's Lockdown Mode settings (`disableInLockdownMode`
in `UnifiedWebPreferences.yaml`): WebGL, WebGPU, Web Audio, WebRTC, IndexedDB,
service workers and the Cache API, notifications and push, MathML, gamepads,
speech, XSLT and the PDF viewer, among others. Many sites lose features, which
is why it is per site; Tor windows have it with no exceptions (#462). The site policy is `"hardened"` (1 on, 0 off even
when on everywhere), given to the engine as `WebsitePolicies::lockdownMode`
for main-frame navigations. `JSC_*` environment variables are testing
switches: an installed Summit drops them unless started with `--testing`.
Not done: web fonts limited (the Cocoa ports' safe font parser has no
FreeType counterpart), hardened by default for sites the user never visited
(Edge's idea), WebGPU off by default outside hardened mode (an owner's
decision), and the Linux and Android ports (their navigation policy code is
not WebView.cpp).
