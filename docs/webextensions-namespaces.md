# Smaller extension namespaces (#393-#395)

Chrome's and Firefox's namespaces added in December 2026. Calls travel to the
UI process as `NAMESPACE.METHOD` in the `SidebarActionHaiku` message, events
come back in `DispatchHistoryEventHaiku`, so no new IPC messages
(`WebProcess/Extensions/API/WebExtensionAPINamespacesHaiku.cpp`,
`UIProcess/Extensions/haiku/WebExtensionContextAPINamespacesHaiku.cpp`).

| Namespace | Where it is answered | Notes |
| --- | --- | --- |
| `tts` | engine: `PlatformSpeechSynthesizer` (eSpeak NG) in the UI process, one queue for all extensions | `onEvent` start/end/word/sentence/interrupted/cancelled/error/pause/resume; `desiredEventTypes` filters |
| `declarativeContent` | engine: rules in `DeclarativeContentRules.json` in the extension's storage | `pageUrl` (UrlFilter) and `css` (checked once the page has loaded, not on later DOM changes); ShowAction/ShowPageAction, SetIcon, RequestContentScript |
| `topSites` | browser: `topSites` method of the HISTORY command (`core/ExtensionBrowserData`) | most visited, one per host by default (Firefox's `onePerDomain`, `limit`); Android too |
| `publicSuffix` | web process: `PublicSuffixStore` | `isKnownSuffix`, `getKnownSuffix`, `getDomain` with Chrome's options |
| `readingList` | browser: NAMESPACE command, the Reading List | events for every change, the user's too |
| `power` | browser: NAMESPACE command | `display` keeps the screen saver off (the pointer is nudged every 20 s, as for video); `system` needs nothing on Haiku; released when the extension unloads |
| `system.cpu/memory/storage/display` | browser: NAMESPACE command | Haiku's `get_system_info`, `BVolumeRoster`, `BScreen`; per-CPU usage is busy time only (no user/kernel split); no storage or display events yet |
| `fontSettings` | browser: NAMESPACE command | standard, serif, sansserif, fixed and the three sizes map onto the page settings; script must be `Zyyy`; cursive/fantasy/math are not controllable |
| `pageCapture` | engine: the page's MHTML (`getContentsAsMHTMLData`) | needs access to the tab |
| `dns` | engine: the system resolver (`getaddrinfo`) | `canonical_name`, `disable_ipv4/6`; `isTRR` is always false: it does not go through Summit's DNS over HTTPS |
| `browserSettings` | browser: NAMESPACE command | `zoomFullPage` (View › Zoom Text Only, the user's zoom; `tabs.setZoom` stays page zoom) and `overrideDocumentColors` can be set; the others report what Summit does |
| `captivePortal` | engine | Summit does not probe: state `unknown`, last checked -1 |
| `contentSettings` | browser: NAMESPACE command, Preferences › Site Permissions | javascript, popups, notifications, location, camera, microphone, one site per pattern; others are not supported |
| `tabCapture`, `desktopCapture` | web process | refuse: no tab capture source; `getDisplayMedia()` is the way to capture the screen |

Not provided: `webAuthenticationProxy`, `printerProvider`, `gcm`, `instanceID`,
`ttsEngine`, `accessibilityFeatures`, Firefox's `pkcs11`.

Linux answers `fontSettings.getFontList` with the desktop's fonts: Dark
Reader's popup stays at "Loading, please wait" until it has that list. For the
rest Linux and Android answer the NAMESPACE browser command with B_NOT_SUPPORTED
(Linux and Android answer `topSites`, which is part of HISTORY).
