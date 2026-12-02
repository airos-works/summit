// Signs in through a page that redirects to the extension's address (by
// script, then by a server redirect), without interaction, and checks closed
// windows. AUTH_PAGE is a page that navigates to its ?redirect= with ?code=42
// (docs/webextensions-identity.md). One console line per step: "[identity] ...".
const AUTH_PAGE = 'http://192.168.1.200:8796/fixtures/auth.html';
// A server that answers 302 to its ?url=. httpbin.org has answered 403 to a
// chromiumapp.org address since December 2026: point this at one that does not.
const REDIRECT_SERVER = 'https://httpbin.org/redirect-to';
const log = message => console.log(`[identity] ${message}`);
const wait = ms => new Promise(resolve => setTimeout(resolve, ms));
const step = async (name, run) => {
    try {
        log(`${name}: ${await run()}`);
    } catch (error) {
        log(`${name} failed: ${error.message}`);
    }
};
(async () => {
    const redirect = chrome.identity.getRedirectURL('cb');
    log(`getRedirectURL ${redirect}`);
    await step('script redirect', () => chrome.identity.launchWebAuthFlow({ url: `${AUTH_PAGE}?redirect=${encodeURIComponent(redirect)}`, interactive: true }));
    await step('server redirect', () => chrome.identity.launchWebAuthFlow({
        url: `${REDIRECT_SERVER}?url=${encodeURIComponent(redirect + '?code=7')}`, interactive: true }));
    // Without interaction the page loads unseen: a redirect succeeds with no
    // window, a page that loads without one fails (User interaction required.).
    await step('non-interactive server redirect', () => chrome.identity.launchWebAuthFlow({
        url: `${REDIRECT_SERVER}?url=${encodeURIComponent(redirect + '?code=8')}`, interactive: false }));
    await step('non-interactive, page loads (must fail)', () => chrome.identity.launchWebAuthFlow({ url: 'https://example.com/', interactive: false }));
    await step('closed window (must fail)', async () => {
        const flow = chrome.identity.launchWebAuthFlow({ url: 'https://example.com/?identity-close', interactive: true });
        await wait(3000);
        const tabs = await chrome.tabs.query({ url: 'https://example.com/*' });
        const tab = tabs.find(each => each.url.includes('identity-close'));
        log(`closing ${tab ? tab.id : 'nothing'}`);
        if (tab) await chrome.tabs.remove(tab.id);
        return flow;
    });
    await step('windows left', async () => (await chrome.windows.getAll()).length);
})();
