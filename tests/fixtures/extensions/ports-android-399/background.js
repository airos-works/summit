// Runs the browser commands Summit for Android answers since #399 and logs
// one console line per step, "[android399] name: result" or "... failed:
// error". Steps marked "(must fail)" are refusals an extension can catch:
// none may hang (each has 10 s). Started by the action click, or at install.
const log = message => console.log(`[android399] ${message}`);
const timeout = (promise, name) => Promise.race([promise,
    new Promise((_, reject) => setTimeout(() => reject(new Error(`${name} did not answer in 10 s`)), 10000))]);
const step = async (name, run) => {
    try {
        log(`${name}: ${JSON.stringify(await timeout(Promise.resolve().then(run), name))}`);
    } catch (error) {
        log(`${name} failed: ${error.message}`);
    }
};
const wait = ms => new Promise(resolve => setTimeout(resolve, ms));

async function run() {
    await step('platform', async () => (await chrome.runtime.getPlatformInfo()).os);
    const tab = await chrome.tabs.create({ url: 'https://example.com/', active: false });
    await wait(3000);
    await step('setZoom 1.5', async () => { await chrome.tabs.setZoom(tab.id, 1.5); return chrome.tabs.getZoom(tab.id); });
    await step('setZoom default', async () => { await chrome.tabs.setZoom(tab.id, 0); return chrome.tabs.getZoom(tab.id); });
    await step('pin', async () => (await chrome.tabs.update(tab.id, { pinned: true })).pinned);
    await step('pinned index', async () => (await chrome.tabs.get(tab.id)).index);
    await step('unpin', async () => (await chrome.tabs.update(tab.id, { pinned: false })).pinned);
    await step('discard', async () => {
        const discarded = await chrome.tabs.discard(tab.id);
        return { discarded: discarded.discarded, url: discarded.url };
    });
    await step('toggleReaderMode (must fail)', () => chrome.tabs.toggleReaderMode(tab.id));
    const changes = [];
    chrome.sessions.onChanged.addListener(() => changes.push('changed'));
    await chrome.tabs.remove((await chrome.tabs.query({ url: 'https://example.com/*' })).map(t => t.id));
    await step('getRecentlyClosed', async () => (await chrome.sessions.getRecentlyClosed({ maxResults: 3 })).map(s => s.tab && s.tab.url));
    await step('restore', async () => (await chrome.sessions.restore()).tab.url);
    await step('sessions.onChanged', async () => changes.length);
    await step('browsingData.settings', async () => (await chrome.browsingData.settings()).dataRemovalPermitted);
    await step('browsingData.remove hosts', () => chrome.browsingData.remove({ origins: ['https://example.com'] }, { cookies: true, localStorage: true }));
    await step('browsingData.remove since', () => chrome.browsingData.remove({ since: Date.now() - 60000 }, { cache: true }));
    await step('excludeOrigins (must fail)', () => chrome.browsingData.remove({ excludeOrigins: ['https://example.com'] }, { cookies: true }));
    await step('passwords (must fail)', () => chrome.browsingData.removePasswords({}));
    await step('management.getSelf', async () => {
        const self = await chrome.management.getSelf();
        return { id: self.id, enabled: self.enabled, installType: self.installType };
    });
    await step('management.getAll', async () => (await chrome.management.getAll()).length);
    await step('setUninstallURL', () => chrome.runtime.setUninstallURL('https://example.com/goodbye'));
    await step('setUninstallURL clear', () => chrome.runtime.setUninstallURL(''));
    await step('requestUpdateCheck', async () => (await chrome.runtime.requestUpdateCheck()).status);
    await step('setUiOptions off', () => chrome.downloads.setUiOptions({ enabled: false }));
    const downloads = [];
    chrome.downloads.onCreated.addListener(item => downloads.push(item.url));
    const [shown] = await chrome.tabs.query({ active: true, currentWindow: true });
    // A page's own download, which chrome.downloads lists too.
    await chrome.scripting?.executeScript?.({ target: { tabId: shown.id }, func: () => {
        const link = Object.assign(document.createElement('a'), { href: 'data:text/plain,summit', download: 'android399.txt' });
        document.body.append(link);
        link.click();
    } }).catch(() => {});
    await wait(3000);
    await step('page download seen', async () => downloads);
    await step('search', async () => (await chrome.downloads.search({ limit: 3 })).map(d => `${d.state} ${d.filename}`));
    await step('getFileIcon', async () => {
        const [item] = await chrome.downloads.search({ limit: 1, state: 'complete' });
        return item ? (await chrome.downloads.getFileIcon(item.id, { size: 32 })).slice(0, 22) : 'no download';
    });
    await step('setUiOptions on', () => chrome.downloads.setUiOptions({ enabled: true }));
    await step('notification', () => chrome.notifications.create('android399', {
        type: 'basic', iconUrl: 'icon.png', title: 'Summit #399', message: 'Swipe me away: onClosed byUser',
    }));
    chrome.notifications.onClosed.addListener((id, byUser) => log(`notifications.onClosed: ${id} byUser=${byUser}`));
    await step('proxy set', () => chrome.proxy.settings.set({
        value: { mode: 'fixed_servers', rules: { singleProxy: { scheme: 'http', host: '127.0.0.1', port: 9 } } }, scope: 'regular' }));
    await step('proxy get', async () => (await chrome.proxy.settings.get({})).levelOfControl);
    await step('proxy clear', () => chrome.proxy.settings.clear({ scope: 'regular' }));
    await step('windows.update state (must fail)', async () => {
        const window = await chrome.windows.getCurrent();
        return chrome.windows.update(window.id, { state: 'minimized' });
    });
    await step('tabGroups (must fail)', () => chrome.tabs.group({ tabIds: [shown.id] }));
    if (globalThis.browser?.sidebarAction)
        await step('sidebarAction.open (must fail)', () => browser.sidebarAction.open());
    await step('popup window', async () => {
        const window = await chrome.windows.create({ url: 'https://example.com/', type: 'popup' });
        await wait(2000);
        await chrome.windows.remove(window.id);
        return (await chrome.windows.getAll()).length;
    });
    log('done');
}

chrome.runtime.onInstalled.addListener(() => run());
chrome.action?.onClicked.addListener(() => run());
