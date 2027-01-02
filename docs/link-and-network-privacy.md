# Link and network privacy (#324-#329, #338)

From the Brave and Vivaldi review (#317): tracking parameters, Global Privacy
Control, tracking redirects (debouncing), network state partitioning,
forgetting sites, proxies and DNS over HTTPS. December 2026.

## What the user sees

### Preferences › Privacy › Links and network

All on by default:

- **Remove tracking parameters from links** (#324). Click identifiers
  (`fbclid`, `gclid`, `msclkid`, `mc_eid`, `igshid`, `mkt_tok` outside
  unsubscribe links, …) are removed from the address of a navigation to
  another site before its request is sent: links clicked, typed or pasted
  addresses, links opened from other applications, and server redirects. A
  site's own links (same registrable domain), form submissions, reloads and
  history steps are left alone. Private windows always remove them.
- **Skip tracking redirects** (#326, Brave's debouncing). A link through a
  known redirector (`l.facebook.com/l.php?u=`, affiliate networks, mail
  trackers, …) goes straight to where it leads, when that is an http(s) page
  on another site; chains are followed up to five hops. **Open publishers'
  pages instead of AMP copies** replaces Google's and AMP caches' copies.
- **Forget sites that pages only bounce through** (#326). See below.
- **Tell websites not to sell or share my data (Global Privacy Control)**
  (#325). `Sec-GPC: 1` with every request of the session (pages, frames,
  workers, service workers, fetch, XHR, WebSocket handshakes) and
  `navigator.globalPrivacyControl === true`. Private windows always send it.
  A site's `/.well-known/gpc.json` needs nothing from the browser.
- **Keep other sites' caches and connections separate for each site** (#327).
- *N rules from Brave's lists, updated DATE* and **Update Lists**.

### The shield panel

- **Link tracking** rows: *Tracking parameters removed* (with the count) and
  *Skipped a tracking redirect through SITE*.
- Advanced controls: **Remove tracking parameters from links** for the site
  (off: links to and from it keep them), and **When its tabs close:** Default
  / Forget this site / Keep it (stay signed in).
- **Forget This Site…** (also in the tab menu): asks, ends the site's pages
  (its tabs, the pages kept for Back, its workers and its frames in other
  pages; the tabs load again afterwards), then removes the site's
  cookies, storage (the origin private file system too), cache, camera and
  microphone id salts, HTTP sign-ins of the session and tracking prevention's
  records from the profile and every container, its pages in History, its
  typed form values, its permissions and protection choices, its zoom,
  certificate exceptions, icons, downloads list entries, link handlers it
  registered or was refused, "always open in the application" choices, "never
  save passwords" and "never translate" entries, its "always open in this
  container" rules (#635) and its rows in the privacy statistics, and the
  same records from `profile.json`'s backup copies
  (#424-#426; `Profile::ForgetSite()`, whose test fails when `profile.json`
  gains a field not sorted into per-site or not). Saved passwords, bookmarks,
  the reading list and web apps stay. Its open tabs load again, signed out.
  Nobody visits the site by that: the load, its redirects and where the page
  goes on by itself are not recorded (no visit, typed address or icon) until
  the person follows a link, reloads or enters an address in the tab
  (`core/SiteForgetting.h` `LoadedByForgetting`). The window session
  keeps that (`PageRecord::byForgetting`), so a tab restored at the next start
  is no visit either; a closed one that the person opens again is.
- Removing a site's cookies, here or with its data, also ends the requests that
  go on after their page has closed: those its pages sent, and those another
  site's closed page sent to it.
- Clearing site data also removes those salts, sign-ins and tracking
  prevention's records (`B_WEBKIT_DATA_TRACKING_RECORDS`); Clear History
  removes tracking prevention's records (they list the sites visited and
  used), for the time range chosen. Every clearing of history also rewrites
  `profile.json.1` and the daily `profile-backup-DATE.json` copies without
  what was cleared, deletes `profile.damaged-*.json` copies (and any older than
  a week at start), and removes the pages written from history (History,
  Privacy Report, smart folders, feed previews) (#425).
- **Remove from history** (one page) and deleting a container take what goes out of
  `profile.json` and `profile.json.1` with the same save
  (`Profile::SaveRemoval`): first the file, then the copy, so that one of them is
  whole at any moment. On air/OS, Linux and Windows the daily
  `profile-backup-DATE.json` copies still have it until they are deleted, after
  three days with a save; Android removes the page from them too. Clear History
  and Forget This Site leave none of it in any copy. A container's own history
  (`own.json`, `own.json.1`) has no daily copies.

### Copy Clean Link

Edit › Copy Clean Link (the page's address; Command+Option+Shift+U on air/OS,
where the screen reader has L, Ctrl+Alt+Shift+L on Linux; none on Windows,
where these keys type a letter on
many keyboards: Preferences › Shortcuts can give it some), the link menu, the
page menu and the address field's menu copy an address without tracking
parameters. Its keys were Command or Ctrl+Shift+L until December 2026
(#1045); password managers use those for filling. It takes off what is in
Brave's navigation and clean-URL lists, plus `utm_*` and the common click
identifiers. File › Share… (Copy Link, E-mail…) shares the address
as every other copy gives it (#822, below). Pages' own `navigator.share()` data is passed on as the page gave
it.

### Copy Address, Copy as Markdown, Copy Link with Highlight (#644)

Three more ways to share the page, in the Edit menu on air/OS (the page menu
on GNOME, the View menu on KDE) and in the address field's commands (#631):

- **Copy Address** copies the page's address: Command+Option+C on air/OS,
  where Command+Shift+C selects an element in the page for the developer
  tools; Ctrl+Shift+C on Linux, where nothing else uses it.
- **Copy as Markdown** copies `[title](address)` on one line. It escapes
  formatting in the title and keeps character references such as `&copy;`
  literal in both the title and address. When a page uses its URL as the
  title, the copied label follows the same cleaning rules as the link.
  Use Command+Shift+Option+C on
  air/OS or Ctrl+Shift+Alt+C on Linux.
- **Copy Link with Highlight**, also in the selection's context menu, copies
  a link that opens the page scrolled to the selected passage and
  highlighted: the address with a text fragment,
  `#:~:text=prefix-,start,end,-suffix` (any directive the address had
  replaced, the page's own fragment kept). Safari, Chrome, Edge and Firefox
  131 and later follow such links; other browsers open the page at its top.

On Android (#694) *Copy link with highlight* is in the bar over a selection
and *Copy as Markdown* in the page menu under *More*.

Both copies take the clean address (Copy Clean Link's) while Preferences ›
Privacy › Remove tracking parameters from links is on (the default, and
always in private windows); the highlight link always does.

**One rule for every copied address (#822).** `CopiedAddress` in
`src/core/LinkPrivacy.h` decides it: clean while that setting is on and always
in private and Tor windows, and never with a user name and password; an address
with nothing to take away comes back character for character. With the setting off
only Copy Clean Link cleans. GNOME, KDE, air/OS and Windows use it for Copy Address (page, tab,
bookmark), Copy as Markdown, a link's Copy Link, E-mail Page and Share. Where the
copy differs from the address, the page's and the link's context menu has **Copy
Original Address** or **Copy Original Link** as well, and Copy Clean Link only
while the setting is off. Android has the same in the page menu's More and in the
link menu, for Copy Address, Copy as Markdown, Copy Link with Highlight and Share.

The highlight's terms come from `resources/text-fragment/selection-link.js`,
run in an isolated world of Summit's own (the page's scripts cannot see or
change it). It flattens the page's visible text as WebKit's finder searches
it (`FragmentDirectiveRangeFinder.cpp`: hidden elements, images, media and
form controls left out, whitespace collapsed, blocks apart), widens the
selection to whole words, and makes the directive: the selected words
themselves when they are ten or fewer in one block, otherwise the first and
last three words as start and end. It runs the finder's algorithm on the
flattened text (case-folded, quote marks folded, whole words) and, until the
first match is the selection, adds the smallest thing that is enough: a word
after, a word before (never across a block's edge, up to five), a longer end
or start (up to ten words). A passage nothing tells apart gets no link and a
message instead. The engine's own generator (`FragmentDirectiveGenerator`)
is exposed only to Apple's WebKit API. Text in shadow roots and frames is not
looked at, so a passage there gets no link. Tests:
`tools/test-text-fragment.mjs` (the ctest `summit_text_fragment`, where
Node.js is installed) and `tests/PageLinksTests.cpp`.

### Preferences › History and Data › Forgetting (#328)

- **When Summit quits, clear:** History, Form values, Cache, Cookies and
  site data, Downloads list. History and the downloads list go at once; the
  engine's data is waited for within the quit (0.8 s at most, inside the
  ~1.3 s budget) and otherwise finished at the next start. `clear-on-quit.json`
  in the profile notes the choices from the start on, so a crash or a kill
  doesn't skip it (#819, `src/core/QuitClearing.h`): the next start clears before
  it opens a window, a page or an extension, and waits at most ten seconds for the
  engine. Sites that a normal quit had still to forget are in
  `forget-at-start.json`.
  On every platform the history leaves the form values, and *Form values*
  is a choice of its own (#1321, `clearFormsOnQuit` in the profile), off at
  first: with *Addresses and form history* synced they go from the other devices
  too, and nobody is asked at a quit. The row says so while they are synced, and "if" they are while sync is locked.
  On air/OS the history took them along before that: who had chosen it has both choices now.
- **Forget sites when their last tab closes, except:** the list of sites kept
  signed in (also set from a site's shield panel). A site's cookies, storage
  and cache are removed 30 seconds after its last tab closed; a tab of it
  opened again in that time (a reload, a tab moved to another window, Undo
  Close Tab) cancels it. Pinned, restored and unloaded tabs count as open;
  closing Summit does not forget the sites of the tabs it will restore.
  Extensions' own storage is never removed.

### Preferences › Network (#329, #338)

- **Proxy**: Use the system's proxy settings (libcurl's: the `http_proxy`,
  `https_proxy`, `all_proxy` and `no_proxy` variables, read by the network
  process as libcurl reads them so that WebRTC, HTTP/3 and name lookups
  follow them too), No proxy, Manual:
  HTTP proxy, HTTPS proxy, SOCKS5 host, **Proxy DNS lookups when using SOCKS5**
  (on: `socks5h`, no name lookup leaves the computer), **No proxy for:**
  (`localhost, .lan, 10.0.0.1`), or **Automatic proxy configuration (PAC)
  address** (#352, below; `http://wpad/wpad.dat` is WPAD over DNS, opt-in). **Settings for:** a container: its own proxy
  or that of all windows. Applies to normal and private windows of the
  profile, to every container, and to Summit's own requests (update checks,
  filter lists, Safe Browsing, the extension stores, translation models,
  location). HTTP/3 is off while a request is proxied.
- **A proxy that wants a name and password** (#800, #882) is asked about once. A
  saved account signs in by itself; one request tries it while the others wait
  (2 seconds at most). When the proxy refuses it, Summit asks and does not use
  it again until a new one has been typed, as many proxies lock an account after
  a few wrong tries. What was typed stays in memory for that proxy, as the key
  store can be slow; not in private windows. Cancel holds for the page until it is loaded anew. The
  rule is `httpsignin::ProxySignIns` (`src/core/HttpSignIn.h`).
- **A proxy that does not answer** (#923) is named on the error page, not the
  site: "Can't connect to the proxy". `LoadFailureThrough()` (`src/core/LoadError.h`)
  tells the two apart by the proxy that the address uses
  (`network::ProxyFor`, for a script the engine's own answer). A proxy that
  answers but opens no connection to the site has a text of its own.
- **Summit's own requests** go one way (`network::OwnRequest`,
  `src/core/OwnRequest.h`): each address, also one a server redirects to, gets the
  proxy that is set for it, with the name and password typed for that proxy or
  saved in the key store. A refused account is not sent again until one is typed.
- On GNOME, KDE and Android, with only the HTTP proxy filled in, pages with https go
  directly (`ProxyToOfferForHttps`, #875). They say so below the HTTPS field;
  **Use It for https Too** puts the same proxy there. Nothing changes without
  it. On air/OS the HTTP proxy carries https too when there is no other
  (`CurlNetworkSettingsHaiku::proxyFor`, `network::ProxyFor`), and the text below
  the fields says so.
- An entry that is not taken has a sentence below its field that says why, and a
  screen reader says it at each try (#839; `src/core/EntryProblems.h`, on air/OS
  `src/ui/EntryProblem.h`).
- *The proxy is controlled by the extension NAME*: an extension's
  `chrome.proxy.settings` / `browser.proxy.settings` value wins (the extension
  installed last), as in Chrome; the controls are disabled until it clears it.
  At the start its last value is in force from the first request on, until the
  extension has loaded and set or cleared its own (`src/core/ExtensionProxyStart.h`;
  the value is the one the extension's state keeps for it). One that loads and sets nothing keeps
  it, as in Chrome. When the extension cannot be loaded, its proxy stays in use
  and Preferences says so: turning the extension off or removing it ends that.
- **Secure DNS**: Off; Automatic (default: when the system's name server is
  one of the providers below, Summit asks it over HTTPS instead; when that
  fails, the system's resolver is used); a provider (Cloudflare, Cloudflare
  with malware blocking, Quad9, Mullvad, Google, NextDNS with its
  configuration ID): always, without fallback, a failure is the page's error
  *Secure DNS is unavailable*; or Custom (an `https://` DoH address). *In use:*
  says what applies now.

## How it works

### Navigation filter (#324, #326)

`BWebKitContext::SetNavigationFilter` (engine, `WebView.cpp`
`decidePolicyForNavigationAction`): before a main-frame http(s) GET navigation
that is not WebDriver's, a form submission, reload or history step is sent
(and for each of its server redirects), the host may return another address.
The engine then ignores the navigation and loads the new address in the tab
(the referrer is dropped when the host changes). Form submissions are
reported but never replaced.

The rules are in `src/core/LinkPrivacy.{h,cpp}`, without engine types, shared
with the Linux and Android ports: Brave's `query-filter.json`,
`clean-urls.json` and `debounce.json` formats (match patterns over scheme,
host and path+query; actions `redirect`, `base64,redirect`, `regex-path`,
`regex-path-template`, `prepend_scheme`). `src/ui/LinkPrivacyService.cpp`
loads the built-in copies (`resources/link-privacy`, MPL-2.0) or the updated
ones in `LinkPrivacy/` of the profile (weekly from brave/adblock-lists; a
list that does not parse never replaces one that does) and implements the
filter. What it did goes to the tab's window (`kLinkPrivacyEvent`) and is
counted on the next page (`PageProtections::parameters`,
`redirectsSkipped`).

### Bounce trackers (#326)

The filter reports to the application the sites a navigation went through on
its way to another site without the user acting on them (a server redirect,
or a page that navigated by itself), and the sites the user acted on (a
click or key press that navigated from the site, a form submitted on it, a
typed or bookmarked visit). `core/SiteForgetting.h` `Bounces` keeps them in
`bounce-sites.json`. Every ten minutes, sites bounced through at least an
hour earlier are forgotten (`RemoveWebsiteDataOfSites`, profile and
containers) unless one of their tabs is open, they are kept signed in or
allowed cross-site cookies, or tracking prevention recorded the user's
interaction with them (`BWebKitContext::HadUserInteraction`,
`WebsiteDataStore::hasHadUserInteraction`): a sign-in provider the user typed
a password into is never forgotten. Interactions are remembered for 45 days
(Chromium's bounce tracking mitigations' default). A site is one with all its
hosts, as its cookies are: whoever used `mail.example.com` (or has it open,
signed in or allowed) has used `example.com`. Linux removes the whole domain's
data, so records of older versions that name a host become their site's when
they are read (`HostsToSites`), unless the history has a page of that site.

### Network settings per session (#325, #327, #329, #338)

`BWebKitContext::SetNetworkSettings(json)` gives a session (the profile's
store, the private session, each container's store) its proxy, secure DNS,
GPC and partitioning; the UI process keeps it
(`NetworkProcessProxy::setNetworkSettingsHaiku`) and gives it to the network
process (`NetworkProcess::SetNetworkSettingsHaiku`, also to network
processes launched later). The network process applies it per request
(`CurlNetworkSettingsHaiku::apply`, `WebCore/platform/network/curl`):

- **Proxy**: `CURLOPT_PROXY` per request (`socks5h://`, `socks5://`,
  `http://`; bypassed hosts get `""`); `CURLOPT_NOPROXY ""`, so the
  environment's `no_proxy` never takes a host around the session's proxy;
  `CURLOPT_HTTPPROXYTUNNEL` for WebSockets. HTTP/3 is not offered on a
  proxied request, and WebTransport is refused in a session whose proxy the
  address would use, and in Tor sessions, by the network process (#412). Proxy authentication
  challenges use the browser's sign-in prompt; credentials are kept for the
  session (`setProxyCredential`) and saved with the other passwords when the
  user chooses to.
- **Secure DNS**: `CURLOPT_DOH_URL`, with the provider's name pinned to its
  known addresses (`CURLOPT_RESOLVE`) so that finding the resolver needs no
  lookup. Not used for IP literals, single-label names, `localhost`,
  `.local`, `.internal`, `.home.arpa`, `.lan`, names in the hosts file (read
  again every ten seconds), nor when the proxy resolves names (a `socks5://`
  proxy, which leaves names to Summit, keeps the provider, #413). Automatic mode
  retries a failed lookup once with the system's resolver; a chosen provider
  fails the load with *Secure DNS is unavailable*
  (`secureDNSUnavailableError`). The content blocker's CNAME uncloaking
  (#341) asks the same DoH server for the chain itself (#353; see
  content-blocker.md), so names resolved over DoH are checked too; only a
  proxy that resolves names still skips it.
- **Encrypted Client Hello (ECH, #353)**: for a name looked up over DNS over
  HTTPS, the request handle sets `CURLOPT_ECH` to `"true"`
  (`CurlHandle::setEncryptedClientHelloHaiku`, from
  `CurlNetworkSettingsHaiku::apply`): libcurl asks the DoH server for the
  name's HTTPS record along with its addresses, and when the record carries
  an ECHConfigList the real server name travels only inside the encrypted
  ClientHello (the outer one names the provider's public name, for example
  `cloudflare-ech.com`). Without one, the connection's context gets
  `SSL_OP_ECH_GREASE`, so a GREASE ECH extension is sent, as Chrome and
  Firefox do, and real ECH does not stand out. A server that turns ECH down
  (it proves its public name and refuses the inner hello: a stale key in the
  HTTPS record, or ECH switched off) fails the handshake with
  `CURLE_ECH_REQUIRED`; nothing was sent yet, and the request goes once more
  without ECH (`CurlRequest::retryOnFreshConnectionHaiku`; libcurl does not
  hand over the server's retry configs, which browsers retry with). Not used
  with the system's resolver (no HTTPS record; the name went out in clear
  text anyway), nor through a proxy that resolves names: in a Tor window the
  exit relay looks the name up and tor answers no HTTPS records, so there is
  no ECHConfig to use, and a GREASE extension would only set Summit's Tor
  traffic apart. Plain handles (web push, WebAuthn) do not use it; a
  `<link rel=dns-prefetch>` lookup is made with a request handle's settings,
  so it asks for the HTTPS record too (#622). ECH needs OpenSSL 4: Summit carries its own (libssl.so.4 and
  libcrypto.so.4, next to the system's OpenSSL 3, which nothing else stops
  using) and its own curl, nghttp3 and ngtcp2 built against it
  (`--enable-ech --enable-httpsrr`; airos-ci `summit/build-deps.sh`).
- **Partitioning**: a request to another site than its top-level page's
  (`firstPartyForCookies`) gets its own libcurl share for (session, top-level
  site): connections, TLS session tickets and DNS cache are not shared with
  other sites' pages (`CurlPartitionShareHaiku`, at most 192 shares).
  Requests have a share for each worker of the request scheduler: libcurl
  does not support one connection pool used by several threads (see
  [networking](networking.md)), and a host's requests are all in one worker,
  so its connections are reused as before. A
  site's shares are dropped, closing their idle connections, a minute after
  a tab that has been at that site closes, if no open page has been at it
  by then (the network process notes each page's top-level sites
  from its loads; a tab keeps the ones it went through, as it may go back,
  #620); others after 10 minutes unused. Linux does the same with its
  per-site SoupSessions. Alt-Svc (HTTP/3 upgrades) is kept per session
  and partition, in memory only, and forgotten with the session's site data
  and when the session ends (#414). The HTTP cache is keyed by the top-level site
  (`ResourceRequestBase::cachePartition`). First-party requests of the
  default session keep the shared pool: no cost to ordinary browsing. Private
  windows and containers have their own sessions, so they share nothing with
  the profile. Preconnect, prefetch and favicon loads go through the same
  path. Connection limits follow: libcurl (8.23) counts the per-host and
  total limits in the transfer's own pool, which is the partition's share,
  so one site cannot fill another's connection slots to a third party
  (EventSource uses the same loads; the port has no shared WebSocket limit).
  HSTS (#407, `CurlHSTSHaiku`): Chromium's preload list ships with Summit
  (`resources/hsts/preload.bin`, made by `tools/hsts-preload.py`), and a
  `Strict-Transport-Security` header counts only over https with a trusted
  certificate (not an accepted exception) and from the top-level site's own
  responses, so a third party cannot set HSTS bits to recognise a browser
  later (the super-cookie). Each session keeps its hosts apart: the
  profile's and each container's in a file (`hsts.txt`,
  `hsts-container-N.txt`; on air/OS in the profile's `WebKit/Network`
  folder), private and Tor sessions in memory. An http
  request to an HSTS host gets a 307 internal redirect to https, a ws stream
  goes over TLS, and a certificate error there is final (no question, no
  stored exception). Cleared with cookies (HSTSCache).
  On Linux libsoup keeps the hosts that sent the header, and the same preload
  list counts in every session, private and Tor windows too: the package has it
  at `libexec/wpe-webkit-2.0/hsts/preload.bin`, and the network process maps it
  (`SoupNetworkSession.cpp`), so only the parts that a search touches are read.
- **TLS** (#418, #408, `CurlSSLVerifier::hardenContextHaiku`, every TLS
  context: requests, streams, the engine's own handles): TLS 1.2 at least;
  the ClientHello keeps Chrome's cipher list (its JA4 cipher hash, see the
  Reddit block of 27 Oct), but a server that picks RSA key exchange or a
  CBC-SHA1 suite is refused (OpenSSL security callback,
  `SSL_SECOP_CIPHER_CHECK`). The hello asks for a stapled OCSP response (as
  Firefox's and Chrome's do); a valid one saying *revoked* fails the
  handshake, and a must-staple certificate without a valid one fails too.
  Summit never asks a CA about a site itself. A resumed TLS session reuses
  the result of the original handshake.
  Summit's own requests (update checks, lists) use TLS 1.2 at least and one
  Safari user agent (#417).
- **Root store and revocations** (#408). air/OS and Linux load the browser's
  Mozilla TLS server roots from `resources/ct/roots.pem`. Android also
  requires an enabled system root and respects the separate user CA
  preference. An issuance cutoff rejects a leaf whose `notBefore` is later
  than the root's `CKA_NSS_SERVER_DISTRUST_AFTER` date. An older certificate
  can still pass its other checks. The browser update replaces the roots
  and dates together.

  **Locally installed authorities** (#1058). On air/OS and Haiku,
  the system bundle is `/boot/system/data/ssl/CARootCertificates.pem`.
  Adding an authority there alone does not make Summit pages trust it.
  `CertificateSettings()` in `src/main.cpp` supplies Summit's own
  `tls-roots.pem` to the network process, which sets curl's CA file in
  `CurlCertificateTransparencyHaiku::setLogListFile`. The
  `WEBKIT_TLS_CAFILE_PEM` test override replaces that file for the process.
  GNOME and KDE have a separate [opt-in setting](linux.md#privacy)
  for local authorities. Tor windows on Linux always use the bundled roots.

  On Windows, Summit requests [curl's native CA support](https://curl.se/libcurl/c/CURLOPT_SSL_OPTIONS.html).
  Windows exposes the **Trusted Root Certification Authorities** store
  for the current user and [inherits machine roots](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/local-machine-and-current-user-certificate-stores).
  A locally trusted root can therefore authenticate a page without a
  separate Summit switch. `engine/windows/platform/WindowsTrust.cpp` also
  checks the user's `ROOT` store when Windows completes a missing chain.
  OpenSSL still verifies the chain and curl checks the host name. The
  [single-certificate exception](windows.md#address-field) is a separate decision.

  The [signed list updater](updates.md#signed-runtime-lists-526) checks
  Chromium's CRLSet every six hours, including when site warnings are off.
  No visit triggers a download. Until the first successful download there is
  no local set. On failure the worker keeps earlier blocks and retries in
  30 minutes. The network process checks new handshakes against a sorted,
  memory-mapped index of issuer and serial pairs, blocked public keys and
  restrictions on specific subjects. It checks for a replacement at most
  once per ten seconds. A cached transparency result or an accepted
  certificate cannot override a block. Existing connections are unaffected.
  [CRLSets](https://www.chromium.org/Home/chromium-security/crlsets/) cover
  selected revocations. Absence from a set does not establish validity.
- **Certificate Transparency** (#408, `CurlCertificateTransparencyHaiku`
  with the policy in `SummitCertificateTransparency`, which Linux and Android
  share; every TLS context, as Chrome's CT policy and Firefox 135+): the
  hello asks for SCTs (`signed_certificate_timestamp`, in Chrome's and
  Firefox's hello too); SCTs come from the certificate, the TLS extension and the stapled
  OCSP response (OpenSSL's CT support), and their signatures are checked
  against the log list Summit ships (`resources/ct/logs.cnf`, Chrome's
  `log_list.json` turned into OpenSSL's CT log file plus operators and log
  states by `tools/ct-log-list.py`; a weekly workflow commits a changed list;
  Summit never fetches it). A certificate that chains to a public root in
  the shipped bundle needs embedded SCTs from 2 distinct logs
  (3 when valid for more than 180 days) that are qualified, usable,
  read-only, or retired before the certificate's earliest SCT, at least one
  of them not retired, from 2 operators; or 2 SCTs from the TLS extension or
  OCSP from current logs of 2 operators. Otherwise the session's verify
  result becomes `X509_V_ERR_NO_VALID_SCTS`: libcurl reports a certificate
  error and the browser shows its question ("it was not publicly logged as
  browsers require (Certificate Transparency)"); as in Chrome it can be
  passed except on HSTS hosts, and the accepted certificate is then not
  checked for CT. Private roots and resumed sessions skip CT.
  The list loads once per network process. A leaf found compliant is
  remembered (128 leaves), so a page's parallel connections to a host check
  its SCTs once. A full check costs about 1 ms of the network thread on the
  X399 (71 checks: median 1.0 ms, 90th percentile 1.7 ms; a remembered leaf
  4 µs); handshake times on 12 big sites were the same with and without it
  (median 30 vs 31 ms over ~150 new connections). A list more than 70 days
  old (a build not updated) is still checked but never refuses. Each
  refusal is written to stderr (the browser's log; release logs are off in
  this port) with the host, the SCT counts and the process's count
  ("Summit CT: HOST NOT compliant, refused ..."); `SUMMIT_CT_TRACE=1`
  (testing switch) prints every check and its time, and `SUMMIT_CT_LOG_LIST`
  uses another list. The handle's verifier is attached to every TLS context
  the handle makes (curl races HTTP/3 against HTTP/2), so an accepted
  certificate is honoured on each of them.
- **GPC**: the network process adds `Sec-GPC: 1` to every request of a
  session that sends it (`NetworkResourceLoader`, `NetworkDataTaskCurl`,
  `WebSocketTaskCurl`); the property comes from website policies
  (`WebsitePolicies::setGlobalPrivacyControlEnabled`).

Requests that do not go through the network process's loaders follow the
same settings (`CurlNetworkSettingsHaiku::applyToPlainHandle`): the media
player's own range requests in the web process (the UI process sends each
web process its session's settings, `WebProcess::SetNetworkSettingsHaiku`;
a Tor session's circuit is the top-level site's), Web Push (each session's)
in the network process, WebAuthn's `.well-known/webauthn` files in the UI
process (the page's session's; never in a Tor session), and the names
WebRTC and WebTransport look up themselves (`resolveHaiku`: over DNS over
HTTPS when the session uses it; none that the session's proxy resolves; none
in a Tor session). DNS prefetch runs for the profile's own session only
(#413), and with a request handle's settings rather than these (#622): the
page's partition, its proxy (none through one that resolves names) and its
resolver, so in Automatic mode it uses DNS over HTTPS when the requests do.
A private or Tor session that has no settings loads nothing. They
cannot retry a failed lookup, so in Automatic mode they use the system's
resolver (the same provider); a chosen provider is always used. Summit's own
requests use the same proxy and secure DNS (`summit::network::OwnRequest`,
set up by `ui/AppNetwork.cpp`).

Checked on the X399 with a logging SOCKS5 proxy and tcpdump on its network
interface: with the proxy resolving names, the first run showed video
requests and DNS prefetch lookups going around it, which led to the change
above.

The proxy-leak probes (#473, `tests/privacy-proxy/README.md`,
`tools/privacy-proxy-probe.py`) repeat that check for every request kind:
a fixture on another machine (origin, HTTP and SOCKS5 proxies, STUN and QUIC
listeners) logs whether each request came through the proxy, and tcpdump on
the browser machine shows any name lookup or connection that did not. On the
X399, 11 December 2026 (main's engine): with a manual HTTP proxy and with
SOCKS5 (names resolved by the proxy), in normal and private windows, and in a
Tor window (a stand-in tor relaying to the fixture), every probe went through
the proxy: page loads, sub-resources, fetch/XHR, beacons, WebSocket,
EventSource, media, prefetch, service worker fetches, WebAuthn's related
origins file, TURN over TCP; no STUN or QUIC datagram, no WebRTC candidate,
no DNS prefetch, no HTTP/3; Summit's own requests (update check, filter and
Safe Browsing lists, a feed, the store page) through the proxy too. Only a PAC
proxy leaked: Summit's own requests, fixed as above.

### Linux and Android (libsoup, #484)

The Linux and Android ports load through libsoup, not libcurl, so the
settings above reach them differently:

- **Proxy**: Preferences › Network (Linux) and Settings › Proxy (Android)
  set the sessions' GIO proxy (`webkit_network_session_set_proxy_settings`);
  an extension's `proxy.settings` wins. GIO hands HTTP and SOCKS 5 proxies the
  host name, so a proxied request never looks its name up.
- **A proxy script** (#952): GNOME and KDE also take its address in Preferences
  (`network.proxy.pacURL`). It goes the way of a script that the desktop's
  settings name (`linux/common/DesktopScript.cpp`): Summit loads it, libproxy
  runs a copy, and while it is not there nothing goes out, until "Load Without
  the Proxy". libproxy reads where the copy is once in each process, so an
  address set while Summit runs counts after the next start; until then the
  pages say so.
- **Another proxy for private windows** (#952, GNOME and KDE;
  `Profile::privateProxy`): an HTTP or a SOCKS 5 proxy, no script. It goes before
  Preferences' other proxy, the desktop's and an extension's
  (`ProxyChoice::OnlyThrough`). An address without a proxy of its own kind takes
  the other one, and with none filled in, or one that does not answer, nothing
  loads, and the page names the proxy. Only the hosts in *No proxy for* go
  directly. WebRTC uses relays only. Its password can be kept in the keyring, as
  the other proxy's. The setting does not sync.
  Off-the-record visits belong to the other windows, Tor windows always use Tor.
  What Summit loads for itself (lists, translation models) has the ordinary way.
- **Secure DNS**: Preferences › Network › Secure DNS (GNOME and KDE) and
  Settings › Secure DNS (Android), the same choices as air/OS's (the
  profile's `network.dns`). The application gives each session
  `EngineSettingsJSON` (`webkit_summit_network_session_set_network_settings`;
  again when the network changes, for Automatic). GIO looks every name up
  through the process's default `GResolver`, which knows nothing of
  sessions, so the network process has one choice: the profile's own
  session's (`processDefault`). That is all the ports need: one profile per
  process, its private session has the same choice (as on air/OS), Tor tabs'
  names never reach the resolver (tor's SOCKS port resolves them, and the
  port is an address), nor do names a proxy resolves.
  `NetworkProcess/soup/SummitSecureDNSSoup.cpp` is a `GResolver` installed
  under WebKit's cache (`WebKitCachedResolver`): RFC 8484 POSTs (padded to
  128 bytes, RFC 8467) from a thread of its own, through a `SoupSession` for
  each of Summit's sessions (ordinary, private, each container). It keeps its
  HTTP/2 connection to the provider until about five seconds pass without a
  question, or the provider, the proxy or the network changes. It uses the
  profile session's proxy and TLS database; the provider's name from its known
  addresses (the custom address's from the system). Answers are kept for
  their TTL (one minute to one hour; names that do not exist a minute),
  simultaneous lookups within one connection pool share one query, and A
  and AAAA are asked side by side (no AAAA without an IPv6 route, as
  `AI_ADDRCONFIG`). The names that go to the system's resolver are
  air/OS's (single labels, addresses, `localhost`, `.local`, `.internal`,
  `.home.arpa`, `.lan`, the hosts file). Automatic falls back to the system's
  resolver when the provider fails or knows no such name; a chosen provider
  fails the load with *Secure DNS is unavailable* (domain `SummitSecureDNS`).
  `SUMMIT_SECURE_DNS_LOG=1` logs each query and its time.
- **DNS partitioning** (#484) follows the connection pools below. Each
  `SoupSession` gets a fresh number. A `GProxyResolver` wraps the session's
  proxy choice and puts that number on GIO's address enumeration, which
  passes its `GCancellable` through proxy selection and A and AAAA lookups.
  WebKit's one-minute cache, the provider cache, pending queries and CNAME
  records all include that number in their keys. Replacing the proxy or
  recreating a pool gives it a new number. Speculative lookups without a
  session go through the same resolver in a separate cache. System and
  upstream resolvers can still have caches outside Summit.
  With `linux/tests/dns-privacy.py` on GNOME, KDE and Android API 36,
  six requests to one third party under A, B and A again made two DoH
  queries. In a separate GNOME test with a manual proxy, the six requests
  used the proxy and made no DoH query for the third party's name.
- **HTTP cache**: third-party entries are kept per top-level site
  (`ResourceRequestBase::cachePartition`, 6aaae2dc).
- **HSTS**: only the top-level site's own requests set or use it. Checked
  with a local CA (11 Dec): a third party's `Strict-Transport-Security`
  neither upgraded its later `http://` loads under another site nor was
  used after the top-level site had set it; the top-level site's own
  `http://` navigation was upgraded.
- **TLS sessions** (#484, #512, #515): resumed per top-level site, as Chrome
  keys its session cache by network anonymization key and air/OS's curl
  port keeps a third party's TLS sessions per site (#327). glib-networking
  keeps one ticket cache for the whole network process, keyed by the
  server's name alone, so the next connection to a name offered a ticket
  from any earlier one: another top-level site's, a private or Tor
  session's, another Tor circuit's. On Linux, `session-resumption-enabled` controls
  storage only. Android's OpenSSL backend checks the setting before both
  lookup and storage (#557). No connection of the network
  process's SoupSessions (pages, WebSockets, preconnections, the Secure DNS
  client) stores any there
  (`SoupNetworkSession::disableTLSSessionResumptionSummit`, at network-event
  `TLS_HANDSHAKING`). Instead a normal or private session's SoupSession
  keeps its own cache (`NetworkProcess/soup/SummitTLSSessionsSoup.cpp`):
  per top-level site (the message's first party, scheme and registrable
  domain) and server (host and port), the last connection that finished
  its handshake (network-event `TLS_HANDSHAKED`), whose session the next
  connection under the same site to the same server resumes
  (`g_tls_client_connection_copy_session_state` before its handshake).
  Entries last ten minutes, 64 per session (glib-networking's own cache:
  50, ten minutes). The cache goes with the session (a private window's
  when its session ends), and with the session's cookies (clearing
  website data, Forget This Site). Tor sessions keep none and resume
  nothing, as Tor Browser, and run in a network process of their own
  (tor-windows.md). Both GnuTLS on Linux and the patched OpenSSL backend
  on Android support explicit session copies. The latter keeps the newest
  ticket on its connection even with the global cache off, including tickets
  received after the handshake. It transfers a TLS 1.3 ticket only once.
  Checked with a local CA and a test server that reports resumption (12
  Dec, Linux): `tracker.test` under `site-a.test` made a full handshake and
  then resumed; its first connection under `site-b.test` made a full
  handshake again (not site A's ticket), then resumed site B's; back under
  site A it resumed site A's; a private window's first connection was full;
  the same over TLS 1.2. With 40 ms round trips on loopback, ten new
  connections in a row to a TLS 1.2 server took 1.29 s resumed against
  1.69 s with resumption off (125 against 169 ms each: one round trip);
  TLS 1.3 126 against 129 ms (the same round trips, a certificate check
  less). On news and Wikipedia pages loaded one after another in fresh
  processes (one round each way), 17 of 59 handshakes resumed; page loads
  differed in both directions by more than that could explain (the
  sites' own spread). `SUMMIT_TLS_RESUMPTION=0` turns resumption off,
  `=1` gives glib-networking's own cache back (both for measurements);
  `SUMMIT_TLS_SESSIONS_LOG=1` logs each kept and resumed session.
- **Connections** (#560): libsoup reuses an open connection to a host for
  any request of its `SoupSession` (idle ones for up to 115 s), so with one
  `SoupSession` per network session a third party embedded on two sites saw
  both visits on one TCP and TLS connection. As Chrome and Firefox partition
  their pools by top-level site (and air/OS its curl shares, above), a
  request to another site than its top-level page's (`firstPartyForCookies`,
  scheme-less registrable domain; an extension page's scheme and host) goes
  through a `SoupSession` of that top-level site
  (`NetworkSessionSoup::soupSessionForSummit`, chosen where the task is made:
  pages, redirects, beacons, preconnections, service workers, downloads and
  WebSockets alike). Requests to the top-level site itself keep the
  session's own `SoupSession`, whose connections to a host then only ever
  carry requests under that host's own site: navigations, the
  preconnections made for them (link press, return to the app on Android,
  WebKit's at a click) and first-party loads share one pool, as before. In a
  Tor session every request has its top-level site's `SoupSession` (its
  circuits, #357). A site's `SoupSession` shares the session's cookie jar,
  HSTS enforcer, proxy, Accept-Language and certificate exceptions, and
  keeps its own connections, HTTP authentication cache, TLS sessions and
  Certificate Transparency checks; it goes after ten minutes unused, or,
  past 48, the least recently used one with nothing queued (as air/OS: 48
  shares, ten minutes). Normal, private and Tor sessions alike; off only
  when the session's network settings say `"partition": false` (air/OS's
  Preferences choice; Linux and Android always send true), and with
  `SUMMIT_CONNECTION_PARTITION=0` for measurements.
  `SUMMIT_SITE_SESSIONS_LOG=1` logs each site's `SoupSession` as it is made
  and dropped. Test server: `tests/connection-partition/server.py` (two
  sites embedding one third party: each site reuses its own connections and
  never another's, private windows apart). Measured on Linux (same engine,
  partitioning on and off, twice each): a site that uses Google Fonts and
  cdnjs after another one opens its own three connections and loads in
  about 470 ms instead of 210 ms; browsing 13 real sites opened 127-131
  connections instead of 120-124 and ended with about 100 sockets instead of
  95, ten site sessions and the network process 2-3 MB larger (Pss); back
  and forward and a news page's warm load did not change. On Android (POCO
  C95 Pro, six rounds each way): the second site 140 ms slower (398-433 ms
  instead of 220-269 ms), two more sockets, back and forward a BFCache
  restore either way.
- CNAME uncloaking on Linux and Android: see content-blocker.md (#484).
- **Certificates** (#408): Certificate Transparency with air/OS's policy and
  log list (`SummitCertificateTransparency`, shared with
  `CurlCertificateTransparencyHaiku`), checked when a new connection's
  handshake is done and before it carries a request (network-event
  `TLS_HANDSHAKED`, `SoupNetworkSession::checkCertificateTransparencySummit`,
  on every SoupSession of the network process: pages, WebSockets,
  preconnections, the Secure DNS client). On Linux, GnuTLS exposes the
  certificate's embedded SCTs. Android's OpenSSL backend also requests
  SCTs over TLS and extracts them from stapled OCSP responses (#557).
  WebCore retains the connection while its CT worker verifies OpenSSL's
  SCT list against the same logs and policy as on air/OS.
  CT applies to the public roots named in `summit_public_roots` and found
  through the session's TLS database. User-installed Android roots are
  outside CT. Local revocation checks still apply. A
  refused certificate goes to the message's `accept-certificate` handlers as
  a certificate error with `G_TLS_CERTIFICATE_GENERIC_ERROR` and Summit's flag
  `1 << 24`: the page's question names the reason ("it was not publicly
  logged as browsers require (Certificate Transparency)", Linux), Continue
  works as for any certificate error (the session's accepted certificates
  answer the signal; one with other errors too is not checked for CT), and
  its responses carry the error, so its pages show as not secure. A
  connection nobody accepts is closed, so no later request uses it. Linux
  builds the list in and writes it to `ct-logs.cnf` in the profile's data
  folder. Each session's network settings name the logs, root store and
  revocation index. Linux GnuTLS asks for a stapled OCSP response
  and checks it (`gnutls_certificate_verify_peers3`): *revoked* fails ("it
  has been revoked"), and so does a must-staple certificate without one.
  The file database uses the GnuTLS backend's own verification, so OCSP
  checks stay active. On Android the handshake thread verifies each
  staple separately from the cached chain result. It checks the signer,
  certificate ID and validity window against the platform trust store.
  A verified revocation fails the handshake. A must-staple certificate
  requires a valid good response on a full handshake.
  Cost (Linux container on airos-summit, 12 Dec, 110 new connections to 109
  big sites per round, two rounds each way, ABBA): the list is read once per
  network process, 7-20 ms (23 ms on a phone), on a thread of its own as
  soon as the network settings name it, so no connection waits for it
  unless it comes in those first milliseconds; a full check takes
  1.0-1.7 ms of the network thread (median of 104 checks per round; the
  hook with the certificate parsing and the root lookup 1.1-1.9 ms), almost
  all of it OpenSSL verifying 2-3 SCT signatures (about 200 µs each here) and
  rebuilding the precertificate for each; a leaf found compliant is
  remembered (128 leaves, 20-30 µs). The check is kept off the network
  thread for a host's first connection (`sendWhenCertificateCheckedSummit`):
  the first request to a host opens the connection first (a preconnection)
  and waits, with any other request to that host, until its certificate has
  been checked on a worker thread ("Summit CT", 4 threads), and no longer:
  a compliant answer sends them at once, without waiting for the rest of the
  preconnection (they take the connection over), and a leaf found compliant
  before is answered in the handshake's own event, without the worker (on
  Linux the requests go 70-125 µs after the handshake instead of 250-420 µs
  when the preconnection was done); a page's cold
  connections are then checked in parallel and the network thread, which
  also finishes every handshake's certificate verification for
  glib-networking, does not queue them. Later connections to a host (nearly
  always a remembered leaf), WebSockets and WebKit's own preconnections are
  checked on the network thread as before. A refused first connection is
  closed and the requests open their own, whose check gives the error or
  takes the exception. No request is sent on the first connection before its
  verdict: requests to the host that come meanwhile wait (http:// ones too,
  which HSTS may make https://), and no first connection is opened this way
  while the session already has a request to the host in libsoup's queue
  (which could take it): that request's connection is then checked on the
  network thread. Measured on the same 110 connections (13 Dec, three
  rounds against no CT, back to back): the network thread spends 1.6-1.8 ms
  per cold page on CT instead of 130-230 ms; a request waits 5-7 ms (median;
  p90 11-18 ms) for its check; the median fetch was 420-448 ms against
  379-423 ms without CT. `SUMMIT_CT_TRACE=1` prints each check, its time,
  each handshake's and, for a worker's check, how long the request waited.
- Summit's libsoup 3.8.2 has no Alt-Svc cache or HTTP/3 connection pool.

### Extension proxy API (#329)

`proxy` permission (prompted: *Control the browser's proxy settings*).
`chrome.proxy.settings` / `browser.proxy.settings` are ChromeSettings
(`get`, `set`, `clear`, `onChange`; `levelOfControl`), kept in the
extension's state and given to the browser
(`BWebKitContext::SetExtensionProxyHandler`), which turns Chrome's
(`mode` `direct` / `system` / `fixed_servers` with `rules`) and Firefox's
(`proxyType` `none` / `system` / `manual`, `http`, `ssl`, `socks`,
`passthrough`, `proxyDNS`) values into its own settings
(`network::ProxyFromExtension`). `webRequest.onAuthRequired` answers proxy
challenges as it answers servers'. `chrome.proxy.onProxyError` and
`browser.proxy.onError` exist so that extensions listening to them load; the
browser reports proxy failures itself.

All four of Chrome's scopes (`regular`, `regular_only`,
`incognito_persistent`, `incognito_session_only`) are accepted; one value
serves every window (#352).

Firefox's `proxy.onRequest` (#352) picks the proxy of each request (air/OS).
`addListener(listener, filter, extraInfoSpec)` takes webRequest's filter and
`["requestHeaders"]`; every listener decides. The network process asks it
like a blocking webRequest phase, after `onBeforeRequest` and before
`onBeforeSendHeaders`, for every http(s) request of pages the extension may
see (the `proxy` permission and host permission for the request's address;
private windows only when the extension is allowed there), redirects included.
The listener returns Firefox's `ProxyInfo` (`type` `direct`, `http`, `https`,
`socks`/`socks5`, `socks4`, `host`, `port`, `username`, `password`,
`proxyDNS`), an array of them (the first is used: no failover yet), or a
Promise for either. Of several extensions the most recently installed one's
answer wins; no answer (or none within the webRequest timeout) keeps the
session's proxy setting. The choice goes in the network process' answer
(`WebExtensionWebRequestGateResultHaiku::proxy`) to the request's curl handle
(`CurlRequest::setProxyOverrideHaiku`); a proxy that resolves names gets them
(no DNS over HTTPS around it). Tor windows never take it. While a listener is
registered there are no preconnects (they would go around the proxy it
picks). Not covered: WebSocket and WebTransport connections, WebRTC,
`proxyAuthorizationHeader`, `failoverTimeout`, `proxy.onError` reports.

### PAC scripts and WPAD (#352, air/OS)

Preferences › Network › *Automatic proxy configuration (PAC) address*, an
extension's `proxy.settings` `{mode: "pac_script", pacScript: {url | data}}`
(Chrome) or `{proxyType: "autoConfig", autoConfigUrl}` (Firefox; a `data:`
address is the script itself), and `auto_detect` / `autoDetect`, which mean
the PAC script at `http://wpad/wpad.dat` (WPAD by DNS, as Chrome asks it; no
DHCP). The session's settings carry mode `pac` with the script's `url` or its
text (`script`); the network process (`CurlProxyAutoConfigHaiku`):

- fetches the script once, without any proxy and without cookies (http,
  https or file; redirects to http(s) only; 1 MB at most), at the moment the
  settings arrive (not while the network lock holds); the first request waits
  for it (20 s at most);
- runs it in a JavaScriptCore context of its own (no DOM, no `fetch`, no
  network; a 2 s time limit per call) with the standard helpers
  (`dnsDomainIs`, `shExpMatch`, `isInNet`, `isPlainHostName`,
  `localHostOrDomainIs`, `dnsDomainLevels`, `isResolvable`, `isValidIpAddress`,
  `weekdayRange`, `dateRange`, `timeRange`, `alert` as a no-op); `dnsResolve`
  and `myIpAddress` use the system's resolver and the default route's
  address;
- gives `FindProxyForURL` the scheme, host and port only (`https://host/`,
  as Chrome does for https; ws/wss as http/https), and keeps each answer for
  that scheme, host and port for a minute;
- uses the answer's first entry: `DIRECT`, `PROXY`/`HTTP` (http), `HTTPS`
  (TLS to the proxy), `SOCKS5` (names resolved by the proxy) or
  `SOCKS`/`SOCKS4`. Failover to the following entries is not done.
  `localhost` and loopback addresses never go through it. An empty answer is
  `DIRECT`.

A script that cannot be loaded is not passed over: whoever names one wants a
proxy. Nothing goes out while it cannot be fetched, is no script or throws
when it is run, and nothing goes to an address for which it throws or names
nothing usable. That holds for a script of Preferences and of an extension
(whatever its `mandatory` says), for pages, web sockets, WebRTC, name lookups
and Summit's own requests. The script is asked again when something is to be
loaded 30 s later, or as soon as the network has changed. The page in the tab
(`LoadFailure::ProxyScript`, the words are in `core/ProxyScript.h`) names the
script and offers **Try Again**, which loads it again at once, and **Load
Without the Proxy**: directly, until the network changes or Summit quits, for
normal windows (with Summit's own requests) and private windows each for
themselves; private windows ask again after the last one was closed. Tor
windows never use the script.

Automatic detection is the exception, as nobody named that script: no `wpad`
name, a 404 or 410, or an answer without `FindProxyForURL` (a network's
sign-in page, a provider that answers for every name) means that the network
has none, and requests go directly. A script that is found but fails, and a
server that does not answer, stop everything as above. It is looked for again
after 30 s and in every new network.

With a script there is no looking up of names ahead of the requests
(`<link rel=dns-prefetch>`).

An extension's `proxy.onRequest` answer still wins over the script for its
requests, but while the script cannot be used they are stopped too. WebRTC relays, WebTransport, name lookups and secure DNS follow
the script's answer for the relay's or page's host as they follow a manual
proxy. Summit's own requests (updates, lists, feeds, the store) take the
script's answer from the engine (`BWebKitContext::ProfileProxyForURL`, the
profile session's evaluator in the application's process; until it has
settings they wait); they went straight out before (#473, found with the
proxy-leak probes, `tests/privacy-proxy`). GNOME and KDE have scripts in
another way ("A proxy script" above). Android: not
supported (the network process there has no PAC evaluator).

### HTTPS, HSTS and the address field (#343, #407, #415, #434, air/OS)

- **HTTPS-First** (#160, `docs/web-apis.md`) tries `http://` addresses over
  https first. When that fails they open over http without a question, after a
  certificate error too, as in Chrome: on shared servers port 443 often answers
  with another site's certificate. Only an address asked for as `https://` and
  an HSTS host show the certificate error. When an error page comes all the
  same (the proxy did not answer), its **Try Again** loads the address that was
  asked for, not the https one (#1016). A name typed without a scheme
  (`example.com`) goes the same way, certificate errors included, unless this
  profile's history has an https page of that host: then it stays on https, and
  the failure page offers the http address as a button. Private and Tor windows
  only read the history for this, they add nothing to it. A name typed with a
  port stays on https. **Always use HTTPS** in Preferences › Privacy (HTTPS-Only,
  #343; always on in Tor windows) goes further: a failed upgrade stops at
  "This site doesn't offer a secure connection" with **Go Back** and
  **Continue to http Site** (that host, for the session). Local addresses
  are exempt. The shield panel says whether the page came over HTTPS and
  offers **Only HTTPS** for the site; turning it back on ends an earlier
  Continue choice. On Linux a form that goes to an http address is held and
  asked about (**Send** or **Cancel**), so that a yes sends what was entered;
  https is still tried first, and the form is never sent twice (#1018).
  On Linux downloads follow both rules (`SecureFile`, `src/core/HttpsOnly.h`):
  https first, then http without a question, or with HTTPS-Only a question
  for that one file. On Windows the files of Tor windows follow the rule of
  HTTPS-Only (`windows/SecureFiles.cpp`).
- **HSTS** (#407): Chromium's preload list ships as a resource, and
  `Strict-Transport-Security` is honoured over trusted https from the
  top-level site only. Stores are per session (the profile and containers
  on disk, private and Tor windows in memory) and cleared with cookies. An
  HSTS host is upgraded inside the engine (`ws:` to `wss:` too) and its
  certificate errors cannot be bypassed.
- **Not secure** (#415): http pages are marked **Not secure** in the address
  field; forms that submit over http and downloads over http warn first,
  and passwords are neither saved nor filled on http.
- **The address field** (#434) hides user-info (`user@` in an address),
  emphasises the registrable site, keeps it in view however long the
  address, and shows a page-started navigation's address only once it
  commits.

### Pings and preloading (#416)

`<a ping>` is off. One switch, **Preload pages and connect to sites ahead of
time** (Preferences › Privacy), covers prefetch, preconnect, DNS prefetch,
speculation rules and the address bar's preconnect; it is off in private
windows and with aggressive blocking. A press on a link connects to its
site before the click under the same switch. One connection is not behind
it: on Android a page shown again after 5 s or more in the background
reconnects to its own site (Android closes a backgrounded app's sockets),
which reaches no one the page was not already talking to and carries no
cookies or request.

### Captive portals (#343, air/OS)

When a page in a normal window cannot be reached (refused, reset, timed
out, a TLS or name failure, an HTTPS-Only stop), Summit asks Safari's probe
`http://captive.apple.com/hotspot-detect.html` (at most every 20 s; no
redirects followed; the system's resolver, not secure DNS; not under a
manual or PAC proxy; `SUMMIT_CAPTIVE_PORTAL=0` turns it off). Any answer but
its *Success* page means a portal holds the network: the probe address opens
in a tab of its own, selected, which the portal redirects to its sign-in
page. That tab has HTTPS-First off, and in HTTPS-Only mode it goes on to the
portal's http pages by itself (the session's Continue for that host). The
tab is opened once until the probe passes again (or after five minutes).
Not done: watching for network changes (the probe only follows failures),
and the extensions' `captivePortal` API still answers `unknown`.

## Tests

- `tests/LinkPrivacyTests.cpp` (host): match patterns, parameter removal
  (fragments, percent-encoded names, prefixes), cross-site only, unsubscribe
  links, OAuth (Google, Microsoft) and payment (PayPal, Stripe) addresses
  untouched, Copy Clean Link, every debounce action, chains, AMP on/off, and
  the shipped lists parse whole.
- `tests/NetworkSettingsTests.cpp`: resolv.conf, automatic / provider /
  custom secure DNS, host:port checks, proxy choice per scheme and bypass,
  the engine JSON (private sessions always GPC), extensions' proxy values.
- `tests/SiteForgettingTests.cpp`: the 30-second grace and reopening,
  bounces, interactions and their expiry, quit data types, kept sites.
- `tests/CoreTests.cpp`: the new profile fields and shield choices.
- `tests/CoreTests.cpp` also checks the "Secure DNS is unavailable" page.

### On the X399 (2026-12-03, CI-tree engine with these changes)

| Check | Result |
|---|---|
| GPC | `navigator.globalPrivacyControl` true; `Sec-GPC: 1` on navigations and `fetch()` (httpbin echo). The glitch.me test page is gone. |
| Tracking parameters | A typed address loses `fbclid`, keeps `utm_source`; the shield counts one parameter removed. |
| Debouncing | An awin1.com affiliate link goes straight to its destination (awin1 never contacted) and loses `gclid`; the shield names awin1.com. Google sign-in, GitHub OAuth and PayPal checkout addresses with cross-site return addresses are not debounced. |
| Secure DNS | Cloudflare: 1.1.1.1/help reports DoH Yes. An unreachable custom provider shows "Secure DNS is unavailable", no fallback. |
| Proxy | A logging SOCKS5 proxy (names resolved by the proxy) and tcpdump on the X399's interface while GitHub, YouTube, Cloudflare and an MP4 load: every connection through the proxy by name, no DNS queries and no direct SYNs. |
| Partitioning | One page with a cacheable third-party script and three `fetch()`es to the same third-party server, opened as `127.0.0.1` and as `localhost`. Partitioned: the second site opens a new connection and fetches the script again; the same site reuses both. Not partitioned: both sites share the connection and the cached script. |
| Forgetting | Forget-on-close removed github.com's cookies and storage 30 s after its last tab closed; Forget This Site (shield panel) did the same at once. |
| Clear on quit | Cookies, storage, history and downloads: quitting took 1.15 s with clearing against 0.07 s without; when the quit ran out of time the next start finished it ("finishing what the last quit was to clear") and the markers were gone. |

Speedometer 3.1 (X399, three alternating rounds each, fresh profile copies):
partitioning off 11.40 (sd 0.25), on 11.67 (sd 0.29): no measurable cost.

Page loads (X399, `kit` pageload.py: Wikipedia, MDN, BBC News, NPR, The
Guardian and a GitHub repository, visited in one session cold and then
again warm; load event time; two alternating rounds, fresh profile copies):
partitioning off 12.9 s per round (cold 9.0 s, warm 3.9 s), on 12.4 s (cold
7.9 s, warm 4.4 s). The differences are within the network's noise (one
page varies by over a second between runs); sharing a third party's cache
between these sites saves nothing visible.

The privacytests.org suite was not run: it needs its own WebDriver harness
against its servers (a follow-up). The partitioning check above is the one
its "state partitioning" tests make for the HTTP cache and connections.

## Referrers, ad attribution, devices, WebRTC and :visited (#466-#468, #470, #339)

From the privacy audit of 5 December 2026 (#406).

- **Referrers across sites** (#467): a request to another site, top-level
  navigations included, carries at most the referring page's origin, whatever
  `Referrer-Policy` the page set (`unsafe-url`, `no-referrer-when-downgrade`
  and `origin-when-cross-origin` count as `strict-origin-when-cross-origin`
  there), as in Firefox and Safari. WebCore's `SecurityPolicy::generateReferrerHeader`
  does it, so `document.referrer` agrees; the network process trims the
  header of any cross-site request again (`NetworkDataTask::restrictRequestReferrerToOriginIfNeeded`),
  redirects included. Same-site requests keep the page's policy.
- **Private Click Measurement** (#466): off. WebKit's ad attribution
  (`attributionsourceid` on links, reports sent later from the user's
  address) serves advertisers; the attributes are ignored, as in LibreWolf.
- **USB, serial, HID and Bluetooth devices** (#470): Preferences › Privacy › *Let
  websites ask to use USB, serial, HID and Bluetooth devices* (on, for WebHID
  keyboards and headsets and Zoom). Off, `navigator.usb`, `navigator.serial`, `navigator.hid` and
  `navigator.bluetooth` (and their interfaces) are not there at all. Private
  windows have the objects as a normal window does (#533: their absence told
  a page it was in a private window, `'usb' in navigator`), but reach no
  device: the chooser finds nothing (`requestDevice()` rejects with
  `NotFoundError`), `getDevices()` is empty and no device is ever granted
  (`WebView::usbRequest` and `bluetoothRequest` answer for a private
  context). Tor windows never have them (preferences `WebUSBEnabled`,
  `WebHIDEnabled`, `WebBluetoothEnabled`; page setting `deviceAPIs`).
- **Web Serial on air/OS and Haiku** (#1352) uses the device access switch
  and the WebUSB privacy settings above. A secure frame needs the `serial`
  permissions policy and a user gesture to request a port. An embedded
  cross-origin flasher needs explicit delegation, such as `allow="serial *"`.
  The chooser names the requesting origin and lists USB serial ports.
  Cancelling it leaves the port closed. A selection is valid for one
  connection in the requesting document. After close, disconnect or
  navigation, select the port again. This matters when a device enters
  its bootloader and Haiku reuses its port name.
  The driver does not associate USB vendor or product IDs with tty nodes.
  `getInfo()` returns an empty dictionary and USB filters match no ports.
  To check the API without sending data, serve
  `tools/bench/pages/webserial.html` on localhost. The page also checks
  cross-origin delegation using 127.0.0.1. Click *Test serial click* in
  both frames with the mouse. The delegated frame should reach the port
  broker and return `NotFoundError` for its unmatched USB filter. The
  undelegated frame should return `SecurityError`. Neither opens a port.
- **WebRTC IP handling** (#339): Preferences › Privacy › *WebRTC may use*:
  *Every network connection* (every interface), *The main connection* (the
  default: the default route, with host addresses behind random `.local`
  names until the page has camera or microphone access), *Only the public
  address* (host addresses never shown, even after that access), *Only
  through relay servers* (only TURN relay candidates, without separate
  STUN binding requests). A manual proxy requires relays. The settings
  apply to new calls in open tabs as well as new tabs. Android and Linux
  also take extension overrides for regular and private tabs (#543).
  On stock Haiku, which has no mDNS responder, the
  `.local` names are not answered (peers use the reflexive and relay
  candidates); before, the real LAN address went to every page. Tor windows
  have no WebRTC (#330). Under a manual proxy, WebRTC's UDP is refused
  and TURN goes over TCP through that proxy: the network process opens an
  HTTP `CONNECT` (with the proxy's user name and password) or a SOCKS5
  `CONNECT` tunnel to the relay (`turns:` adds TLS inside it), so the relay
  server sees the proxy's address, not this machine's. A relay given by
  name reaches an HTTP or SOCKS5-with-remote-names proxy unresolved (no
  lookup through the local DNS).
  Tested against coturn through a logging proxy: HTTP, SOCKS5 and a relay
  name all connected, with no packet from this machine reaching the relay.
  The *System* proxy mode (the proxy environment variables) and PAC
  scripts are followed the same way (#339, #352). Relay names are never
  looked up on this machine while a proxy is in use, even a plain
  `socks5://` one (names of pages resolved locally): HTTP `CONNECT` and the
  SOCKS5 `CONNECT` both carry the name to the proxy. A SOCKS4 proxy cannot
  carry TCP for WebRTC here: relays are refused under it. Windows does the
  same since #846.
- **`:visited` per site within a tab** (#468): the tab's visited-link store
  holds the links visited while it showed the current top-level site (links
  followed from it and its own pages). A later site in the same tab cannot
  test where the user went before; coming back to a search page still shows
  the result that was clicked.
- **The web process's memory cache** (#468) keys third-party resources by
  top-level site when partitioning (#327) is on, as the network process's
  caches do.

- **Local network and this computer** (#340): a page of a public site that
  connects to an address on the local network (RFC 1918, link-local,
  unique-local IPv6, `.local`) or on this computer (loopback) is held until
  the user answers "*site* wants to connect to devices on your local network"
  (or "to programs on this computer"); the answer is kept per top-level
  origin in Site Permissions (`local-network`, `loopback-network`). A frame
  of another site may ask only if the page passes the permission on with
  `allow`; the question names the page, and the answer counts for that page
  only, not for the same frame in another page. WebKit's
  Local Network Access does the check in the network process on the address
  the request actually connected to (DNS rebinding cannot hide a local
  server behind a public name), for fetch/XHR, subresources, frames,
  service-worker fetches and redirects; the curl backend now reports that
  address's space (`ResourceResponseCurl.cpp`; through a proxy the URL's
  host decides). Any public site may ask (as in Chrome; Brave asks only for
  sites on a list). Pages on the local network or this computer, `file:`
  and Summit's own pages reach local addresses as before; extensions reach
  the hosts they were granted (below). A public page that is not a secure
  context (http) cannot reach them at all. On air/OS the request is stopped
  before anything is sent once the connection's address turns out to be
  local, asked about, and sent again if allowed; WebSockets ask before the
  handshake, and WebTransport asks for local address literals and drops
  local addresses that a name resolves to. `SUMMIT_LOCAL_NETWORK_ACCESS=0`
  turns it off on air/OS.
- **Android and Linux** (#544) apply the connected-address check to HTTP
  loads in WebKit's network process. A LAN page also needs permission to
  request loopback. Requests and WebSockets stop once
  the address is known, before they connect, and go on when the site may go
  there; `localhost`, `.local` names and address literals are not looked up
  before that. Of a name with several addresses the ones the site may reach
  are used, without a question. Preconnections to a local address end. A
  request on an open connection stops before anything of it is sent. For a
  proxy the browser can check literal
  addresses and localhost, but the proxy resolves other names. Tor tabs
  refuse local connection prompts. The app keeps track of the answer's
  lifetime so expiring or removing a grant takes effect on the next load. On
  Linux an answer without "Remember for this site" holds for the page that
  asked, until it is left or loaded again.
- **Extensions**: the background worker, pages and pop-up of an extension reach
  a host on this computer or the local network when the person granted the
  extension that host (at installation or later), without another question.
  Without the grant they are refused, also where the server allows it with CORS
  headers, and the console names the missing `host_permissions`. A grant taken
  back holds from the next request on. Content scripts have their page's rules.
  Test: `tests/fixtures/local-network-extension`.
- **Windows** (#909) follows the same rule for the local network. The app keeps
  the answers, as on Android and Linux.
- **Service workers and shared workers** are judged as their own context,
  for their loads (#551) and their WebSockets (#555): the network process
  checks that the worker runs in the process that sent the load or opened the
  socket, and takes the worker's origin and top-level site from its own
  records. The worker's address space comes from its script URL:
  loopback or local only for an address literal, `localhost` or a `.local`
  name (which DNS cannot move), public for any other host. So a worker on
  http://127.0.0.1 or http://192.168.x.y loads its own server's files and
  opens WebSockets to it (or to another port of this computer), and a
  public site's worker cannot reach this computer or the local network unless
  the site already has the permission (a worker has no page to ask in). A
  page a service worker answered gets the worker's address space (or the
  network response's, when the worker let the load fall back to the
  network). WebTransport needs nothing of this: it judges the client by
  the address in its origin, for pages and workers alike. Testing:
  `SUMMIT_LNA_PUBLIC_FOR_TESTING=127.0.0.1:PORT[,...]`
  counts a server on this computer as public (it stays a secure context;
  an installed release ignores it without `--testing`);
  `tests/fixtures/local-network-workers` has the tests (`ws-echo.py` for
  the WebSocket ones).
- **Older cached files on local HTTP dashboards.** An earlier Summit may have
  cached a script without recording the address space of the server that sent
  it. Home Assistant can then connect and show its page title while the
  dashboard cards stay empty. When a local HTTP page needs one of its own
  files from such a cache entry, Summit explains the problem and asks for
  local network access. Allow fetches a fresh copy from the site through the
  usual network checks. Block leaves the file unloaded. The decision uses
  the site's existing Local network permission.
