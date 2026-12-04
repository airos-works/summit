// Summit for Linux (#398): each step reports one line to the test server
// (GET http://127.0.0.1:8909/log?m=...) and the console: "[linux398] step: result".
// Run with SUMMIT_TEST_INSTALL (and SUMMIT_TEST_INSTALL_PRIVATE=1) and a
// server on 8909 that serves /download (an attachment) and logs requests;
// a second one on 8910 stands in for a proxy. host/ has the native hosts.
const SERVER = 'http://127.0.0.1:8909';
const report = message => {
    console.log(`[linux398] ${message}`);
    return fetch(`${SERVER}/log?m=${encodeURIComponent(message)}`).catch(() => {});
};
const wait = ms => new Promise(resolve => setTimeout(resolve, ms));
const timeout = (promise, ms = 10000) => Promise.race([promise, wait(ms).then(() => { throw new Error('no answer in 10 s'); })]);
const step = async (name, run) => {
    try {
        await report(`${name}: ${await timeout(Promise.resolve().then(run))}`);
    } catch (error) {
        await report(`${name}: ERROR ${error.message}`);
    }
};
const expectError = async run => {
    try {
        await run();
        return 'NO ERROR';
    } catch (error) {
        return `refused (${error.message})`;
    }
};

chrome.tabs.onRemoved.addListener((id, info) => report(`tabs.onRemoved: ${id} window=${info.windowId} windowClosing=${info.isWindowClosing}`));
chrome.tabs.onReplaced.addListener((added, removed) => report(`tabs.onReplaced: ${removed} -> ${added}`));
chrome.windows.onRemoved.addListener(id => report(`windows.onRemoved: ${id}`));
chrome.downloads.onCreated.addListener(item => report(`downloads.onCreated: ${item.url} state=${item.state}`));
chrome.downloads.onChanged.addListener(delta => delta.state && report(`downloads.onChanged: ${delta.id} ${delta.state.current}`));
chrome.sessions.onChanged.addListener(() => report('sessions.onChanged'));
chrome.management.onInstalled.addListener(info => report(`management.onInstalled: ${info.id}`));

(async () => {
    await wait(3000);
    await report(`start: ${chrome.runtime.id} incognito access ${await new Promise(r => chrome.extension.isAllowedIncognitoAccess(r))}`);

    // Native messaging: a Chrome package finds Chrome's directories (allowed_origins).
    await step('sendNativeMessage chrome dir', async () => JSON.stringify(await chrome.runtime.sendNativeMessage('works.airos.ports_echo', { hello: 'linux' })));
    await step('connectNative', () => new Promise(resolve => {
        const port = chrome.runtime.connectNative('works.airos.ports_echo');
        const replies = [];
        port.onMessage.addListener(reply => {
            replies.push(reply.count);
            if (reply.count === 2)
                port.postMessage({ quit: true });
        });
        port.onDisconnect.addListener(() => resolve(`replies=${replies.join(',')}`));
        port.postMessage({ n: 1 });
        port.postMessage({ n: 2 });
    }));
    await step('Firefox-only host (must fail)', () => expectError(() => chrome.runtime.sendNativeMessage('works.airos.ports_firefox', {})));
    await step('Summit dir host', async () => JSON.stringify(await chrome.runtime.sendNativeMessage('works.airos.ports_summit', { where: 'summit' })));

    // Tabs: pin, move to another window.
    const [first] = await chrome.tabs.query({ active: true, lastFocusedWindow: true });
    const tab = await chrome.tabs.create({ url: `${SERVER}/page?a`, active: false });
    await step('tabs.update pinned', async () => {
        await chrome.tabs.update(tab.id, { pinned: true });
        const after = await chrome.tabs.get(tab.id);
        return `pinned=${after.pinned} index=${after.index}`;
    });
    await step('tabs.update unpinned', async () => {
        await chrome.tabs.update(tab.id, { pinned: false });
        const after = await chrome.tabs.get(tab.id);
        return `pinned=${after.pinned} index=${after.index}`;
    });
    const other = await chrome.windows.create({ url: `${SERVER}/page?b` });
    await wait(1000);
    await step('tabs.move to another window', async () => {
        await chrome.tabs.move(tab.id, { windowId: other.id, index: -1 });
        await wait(500);
        const after = await chrome.tabs.get(tab.id);
        const tabs = await chrome.tabs.query({ windowId: other.id });
        return `windowId ok=${after.windowId === other.id} url=${after.url} tabs in window=${tabs.length}`;
    });

    // Sessions.
    await step('sessions after closing a tab', async () => {
        const closing = await chrome.tabs.create({ url: `${SERVER}/page?closed`, active: false });
        await wait(1500);
        await chrome.tabs.remove(closing.id);
        await wait(500);
        const sessions = await chrome.sessions.getRecentlyClosed({ maxResults: 5 });
        return `${sessions.length} first=${sessions[0] && sessions[0].tab && sessions[0].tab.url}`;
    });
    await step('sessions.restore', async () => {
        const restored = await chrome.sessions.restore();
        return `restored ${restored.tab ? restored.tab.url : JSON.stringify(restored)}`;
    });
    await step('sessions.forget bad id (must fail)', () => expectError(() => chrome.sessions.forgetClosedTab ? chrome.sessions.forgetClosedTab(0, 'nothere') : chrome.sessions.restore('nothere')));

    // browsingData.
    await step('browsingData.settings', async () => JSON.stringify((await chrome.browsingData.settings()).dataRemovalPermitted));
    await step('browsingData.remove cookies+cache', async () => {
        await chrome.browsingData.remove({ since: 0 }, { cookies: true, cache: true, localStorage: true });
        return 'ok';
    });
    await step('browsingData.removeCookies origins', async () => {
        await chrome.browsingData.removeCookies({ origins: ['http://127.0.0.1:8909'] });
        return 'ok';
    });
    await step('browsingData passwords (must fail)', () => expectError(() => chrome.browsingData.removePasswords({})));

    // Downloads of pages, getFileIcon, setUiOptions.
    await step('downloads.setUiOptions', async () => {
        await chrome.downloads.setUiOptions({ enabled: false });
        return 'ok';
    });
    await step('page download in chrome.downloads', async () => {
        const created = new Promise(resolve => chrome.downloads.onCreated.addListener(function listener(item) {
            if (item.url.includes('/download')) {
                chrome.downloads.onCreated.removeListener(listener);
                resolve(item);
            }
        }));
        const page = await chrome.tabs.create({ url: `${SERVER}/download`, active: false });
        const item = await created;
        await wait(2000);
        const [now] = await chrome.downloads.search({ id: item.id });
        const icon = await chrome.downloads.getFileIcon(item.id, { size: 32 }).catch(error => `icon error ${error.message}`);
        chrome.tabs.remove(page.id).catch(() => {});
        return `id=${item.id} state=${now && now.state} file=${now && now.filename} icon=${String(icon).slice(0, 30)}`;
    });
    await step('downloads.setUiOptions back on', async () => {
        await chrome.downloads.setUiOptions({ enabled: true });
        return 'ok';
    });

    // Management (#388).
    await step('management.getSelf', async () => {
        const self = await chrome.management.getSelf();
        return `${self.id} ${self.name} enabled=${self.enabled} type=${self.type}`;
    });
    await step('management.getAll', async () => (await chrome.management.getAll()).length);
    await step('management.getPermissionWarningsByManifest', async () => JSON.stringify(await chrome.management.getPermissionWarningsByManifest(JSON.stringify({ manifest_version: 3, name: 'x', version: '1', permissions: ['history', 'tabs'] }))));
    await step('management.setEnabled self (must fail)', () => expectError(() => chrome.management.setEnabled(chrome.runtime.id, false)));

    // Proxy: a fixed server (the 8910 catcher) for normal windows.
    await step('proxy.settings fixed_servers', async () => {
        await chrome.proxy.settings.set({ value: { mode: 'fixed_servers', rules: { singleProxy: { scheme: 'http', host: '127.0.0.1', port: 8910 } } }, scope: 'regular' });
        await wait(500);
        const response = await fetch('http://proxied.invalid/through-proxy').then(r => r.text()).catch(error => `fetch error ${error.message}`);
        await chrome.proxy.settings.clear({ scope: 'regular' });
        return `answer=${response.slice(0, 60)}`;
    });

    // Private windows (allowed with SUMMIT_TEST_INSTALL_PRIVATE=1).
    await step('windows.create incognito', async () => {
        const window = await chrome.windows.create({ incognito: true, url: `${SERVER}/page?private` });
        await wait(1500);
        const tabs = await chrome.tabs.query({ windowId: window.id });
        return `incognito=${window.incognito} tabs=${tabs.length} tabIncognito=${tabs[0] && tabs[0].incognito}`;
    });

    await step('start tab still there', async () => {
        const all = await chrome.tabs.query({});
        return `first=${first.id} all=${all.map(tab => `${tab.id}:${tab.windowId}:${tab.url.replace(SERVER, '')}`).join(',')}`;
    });
    // Refusals that must not hang.
    await step('tabs.toggleReaderMode (must fail)', () => expectError(() => chrome.tabs.toggleReaderMode(first.id)));
    await step('tabs.group (must fail)', () => expectError(() => chrome.tabs.group({ tabIds: [first.id] })));
    await step('notifications.create', async () => chrome.notifications.create('n1', { type: 'basic', iconUrl: 'icon.png', title: 'Summit', message: 'Linux test' }).catch(error => `error ${error.message}`));
    await report('done');
})();
