# chrome.identity (#106)

Extensions with the `identity` permission can sign in to web services
("Sign in with …" in Stylus sync, Raindrop and others) with
`launchWebAuthFlow`, as in Chrome.

| Call | Answer |
| --- | --- |
| `getRedirectURL(path?)` | `https://<extension id>.chromiumapp.org/<path>`, Chrome's form |
| `launchWebAuthFlow({url, interactive: true})` | opens `url` in a pop-up window; when it navigates (by a link, a script or a server redirect) to an address on the extension's `chromiumapp.org` host, the navigation is stopped, the window closes and the call answers with that address |
| `launchWebAuthFlow({url, interactive: false, abortOnLoadForNonInteractive, timeoutMsForNonInteractive})` | loads `url` unseen, with the browser's cookies; answers the same way when it gets to the redirect address, and fails as Chrome does when it does not (below) |

Closing the window first rejects with "The user did not approve access.".
Without interaction (since 2 Dec 2026, #305; refused before) the call follows
Chrome's `WebAuthFlow`, with its messages word for word. It rejects with
"User interaction required." once the page has stopped loading without
getting to the redirect address (`abortOnLoadForNonInteractive`, true by
default; a navigation the page starts as it loads, such as a script that sets
`location.href` or a form sent from its load event, keeps it loading), or when
`timeoutMsForNonInteractive` runs out after the page loaded; with
"Authorization page load timed out." when that time runs out first; and with
"Authorization page could not be loaded." when a load of the page fails (a
server that cannot be reached, a blocked port, an address of another kind) or
its server answers with an HTTP error (400 and above; 204 only ends the load).
The timeout is at most a minute, and a minute when none is given. Chrome sets
none when the flow ends with the load and no timeout is given; Summit ends
such a flow after five minutes if its page never stops loading.

`getAuthToken({interactive?, scopes?})` (#376) runs OAuth 2's implicit flow
with the manifest's `oauth2.client_id` and scopes through the same flow
(Google's authorization endpoint, or `SUMMIT_IDENTITY_OAUTH_ENDPOINT` when
set, for tests: `tests/fixtures/extensions/data-chrome/server.py` is a fake
one), with `prompt=none` when not interactive, and keeps the token per
extension and set of scopes until a minute before it expires.
`removeCachedAuthToken` and `clearAllCachedAuthTokens` drop them. Summit has
no browser sign-in: `getProfileUserInfo` answers empty values, `getAccounts`
none, and `onSignInChanged` never fires. Firefox packages get Firefox's
redirect address (`https://<sha1 of the id>.extensions.allizom.org/`); the
flow also accepts its loopback form `http://127.0.0.1[:port]/mozoauth2/<hash>`.
On WPE (Linux, Android) the engine intercepts the redirect the same way; the
apps must answer the `OPEN_WINDOW` pop-up command for interactive flows.

## How

`WebExtensionAPIIdentity` sends `IdentityLaunchWebAuthFlowHaiku(url,
interactive, abortOnLoadForNonInteractive, timeoutMsForNonInteractive)`. `WebExtensionContext::identityLaunchWebAuthFlowHaiku` opens a
pop-up window with an `OPEN_WINDOW` browser command and remembers the page;
the Haiku navigation policy (`WebView.cpp`) asks
`WebExtensionController::interceptAuthFlowNavigationHaiku` about every
main-frame navigation to a `chromiumapp.org` host, and the tab's removal
(`fireTabsRemovedEventIfNeeded`) fails a flow still waiting.

Without interaction, `startHiddenAuthFlowHaiku`
(`WebExtensionContextBrowserCommandsHaiku.cpp`) makes a page the way
extension background pages are made (`WebView::createForExtensionBackground`,
also on Android), but as a web page: the profile's website data store, the
process pool and user agent of one of its tabs, Summit's web page
preferences, no extension controller. It is not a tab, so extensions do not
see it, and it opens no windows. Its navigation client
(`AuthFlowNavigationClientHaiku`) stops a main-frame navigation to the
redirect address and answers with it, ignores navigations to schemes other
than web ones, and reports the page's load, its HTTP errors and its failed
loads; a timer ends the flow. Its navigations carry the profile's default
website policies, as a tab's do, so an `http` address that HTTPS-First
upgraded goes back to `http` when `https` fails. WebKit starts a navigation
that a page scheduled as it loaded just after the load has ended, so a load
counts as the end only when no main-frame navigation has started in the next
250 ms; one that has started is checked again when its load ends. The page
closes when the flow ends, and with the extension. With
`SUMMIT_TRACE_EXTENSION_CONSOLE=1` the page's steps are printed as
`Summit sign-in page: ...` lines (hosts only: a redirect address carries the
authorization code).

## Fixture

`tests/fixtures/extensions/identity/`: its `AUTH_PAGE` is a page that sends
the browser to its `?redirect=` with `?code=42` (one line of script, for
example `location.href = new URLSearchParams(location.search).get('redirect')
+ '?code=42'`); the server-redirect step uses httpbin.org, which since
December 2026 answers 403 to a `chromiumapp.org` address (any server that
answers 302 to a given address will do). Flows without interaction are
checked with the debugger fixture's `checks.silentSignIn` and its
`silent.html` (results in `docs/webextensions-debugger.md`).

Verified on the X399 (24 Oct, id106 build): the script redirect answered
`…chromiumapp.org/cb?code=42`, the httpbin.org server redirect `?code=7`,
`interactive: false` and a window closed by the extension were refused, and
the sign-in windows closed.

## The extension's own address (27 Nov 2026)

Chrome also ends a sign-in at a page of the extension itself: Claude in Chrome
redirects to `chrome-extension://ID/oauth_callback.html`, a page it does not
have. `interceptAuthFlowNavigationHaiku` now hands any non-HTTP main-frame
navigation of a sign-in window to the contexts, and `completeAuthFlowHaiku`
accepts `https://ID.chromiumapp.org/` or an address of that extension
(`isURLForThisExtension`). Checked on the laptop with the debugger fixture's
`checks.signIn()`: the flow answered `...ID/oauth_callback.html?code=42` and its
window closed. See `docs/webextensions-debugger.md`.
