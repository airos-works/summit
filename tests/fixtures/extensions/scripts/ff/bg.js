'use strict';
browser.runtime.onMessage.addListener((message, sender) => {
    if (message && message.type === 'reject')
        return Promise.reject(new Error('rejected by listener'));
    if (message && message.type === 'echo')
        return Promise.resolve({echo: message.value, url: sender.url, origin: sender.origin, frameId: sender.frameId, documentLifecycle: sender.documentLifecycle});
    return undefined;
});

const tabOf = async url => (await browser.tabs.query({})).find(tab => tab.url && tab.url.includes(url));

// Called through the MCP evaluate tool: await T.name(...)
globalThis.T = {
    async noReceiver() {
        try { return 'resolved: ' + JSON.stringify(await browser.runtime.sendMessage({type: 'echo', value: 1})); } catch (error) { return 'rejected: ' + error.message; }
    },
    async frames(url, matchAboutBlank) {
        const tab = await tabOf(url);
        try {
            return await browser.tabs.executeScript(tab.id, {code: 'location.href', allFrames: true, matchAboutBlank});
        } catch (error) { return 'error: ' + error.message; }
    },
    async uncloneable(url) {
        const tab = await tabOf(url);
        try { return String(await browser.tabs.executeScript(tab.id, {code: '(function f() {})'})); } catch (error) { return 'error: ' + error.message; }
    },
    async insertCSS(url) {
        const tab = await tabOf(url);
        await browser.tabs.insertCSS(tab.id, {code: 'p { outline: 3px solid rgb(1, 2, 3) }', runAt: 'document_start', allFrames: true, matchAboutBlank: true});
        return browser.tabs.executeScript(tab.id, {code: 'document.querySelector("p") ? getComputedStyle(document.querySelector("p")).outlineColor : location.href', allFrames: true, matchAboutBlank: true});
    },
    async register() {
        const out = {};
        try {
            this.registered = await browser.contentScripts.register({matches: ['http://*/plain.html'], js: [{code: 'document.documentElement.dataset.registered = "ran"'}], css: [{code: 'p { color: rgb(4, 5, 6) }'}], cssOrigin: 'user', cookieStoreId: 'firefox-default'});
            out.ok = true;
        } catch (error) { out.ok = 'error: ' + error.message; }
        try { await browser.contentScripts.register({matches: ['http://*/*'], js: [{code: '1'}], cssOrigin: 'bogus'}); out.badOrigin = 'accepted'; } catch (error) { out.badOrigin = 'error: ' + error.message; }
        try { await browser.contentScripts.register({matches: ['http://*/*'], js: [{code: '1'}], cookieStoreId: 5}); out.badStore = 'accepted'; } catch (error) { out.badStore = 'error: ' + error.message; }
        return out;
    },
    async patterns() {
        const out = {};
        for (const pattern of ['http://*:8905/*', 'http://localhost:*/*', 'ws://*/*', 'wss://example.com/*', 'data:text/html,*', 'ftp://example.com/*', 'moz-extension://*/*']) {
            try {
                const registered = await browser.contentScripts.register({matches: [pattern], js: [{code: '1'}]});
                await registered.unregister();
                out[pattern] = 'ok';
            } catch (error) { out[pattern] = 'error: ' + error.message; }
        }
        return out;
    },
    url() { return [browser.runtime.getURL('x.html'), location.href, location.origin]; },
    async foreign(url) {
        try { const response = await fetch(url); return response.status + ' ' + (await response.text()).trim(); } catch (error) { return 'error: ' + error.message; }
    },
    async sendRequestShape() { return [typeof browser.extension.sendRequest, typeof browser.extension.onRequest, typeof browser.extension.getExtensionTabs, 'lastError' in browser.extension]; },
    views() { return [browser.extension.getViews().length, browser.extension.getViews({type: 'tab'}).length, browser.extension.getViews({type: 'sidebar'}).length]; },
};
