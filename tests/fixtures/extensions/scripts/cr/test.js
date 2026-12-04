'use strict';
// Run through the MCP evaluate tool in this page's tab: await T.name(...)
const tabOf = async url => (await chrome.tabs.query({})).find(tab => tab.url && tab.url.includes(url));
const mark = (key) => `document.documentElement.dataset.${key}`;

globalThis.T = {
    async setupUserScripts() {
        await chrome.userScripts.unregister();
        for (const world of await chrome.userScripts.getWorldConfigurations())
            await chrome.userScripts.resetWorldConfiguration(world.worldId);
        await chrome.userScripts.configureWorld({worldId: 'messaging', messaging: true});
        await chrome.userScripts.configureWorld({worldId: 'strict', csp: "script-src 'self'"});
        const matches = ['http://localhost/*'];
        await chrome.userScripts.register([
            {id: 'default', matches, js: [{code: `${mark('usDefault')} = [typeof chrome, typeof browser, (() => { try { return eval('1 + 1'); } catch (e) { return 'eval blocked'; } })()].join(',');`}]},
            {id: 'messaging', matches, worldId: 'messaging', js: [{code: `
                ${mark('usMessaging')} = [typeof chrome, Object.keys(chrome.runtime).sort().join('+'), typeof chrome.storage].join(',');
                chrome.runtime.sendMessage({hello: 1}).then(reply => { ${mark('usReply')} = JSON.stringify(reply); }, error => { ${mark('usReply')} = 'error: ' + error.message; });
                const port = chrome.runtime.connect();
                port.onMessage.addListener(message => { ${mark('usPort')} = JSON.stringify(message); });
                port.postMessage('ping');`}]},
            {id: 'strict', matches, worldId: 'strict', js: [{code: `${mark('usStrict')} = (() => { try { return String(eval('2 + 2')); } catch (e) { return 'eval blocked'; } })();`}]},
        ]);
        return {scripts: (await chrome.userScripts.getScripts()).map(script => script.id + ':' + (script.worldId ?? '')), worlds: await chrome.userScripts.getWorldConfigurations()};
    },
    async worlds() { return chrome.userScripts.getWorldConfigurations(); },
    async execute(url, worldId) {
        const tab = await tabOf(url);
        try { return await chrome.userScripts.execute({target: {tabId: tab.id}, js: [{code: 'document.title + ":" + typeof chrome'}], worldId}); } catch (error) { return 'error: ' + error.message; }
    },
    async frames(url) {
        const tab = await tabOf(url);
        try {
            return (await chrome.scripting.executeScript({target: {tabId: tab.id, allFrames: true}, func: () => location.href})).map(r => r.result);
        } catch (error) { return 'error: ' + error.message; }
    },
    async uncloneable(url) {
        const tab = await tabOf(url);
        try { return JSON.stringify(await chrome.scripting.executeScript({target: {tabId: tab.id}, func: () => [function f() {}, new Map([[1, 2]]), {a: 1, f() {}}]})); } catch (error) { return 'error: ' + error.message; }
    },
    async noReceiverTab(url) {
        const tab = await tabOf(url);
        try { return 'resolved ' + JSON.stringify(await chrome.tabs.sendMessage(tab.id, 'hello')); } catch (error) { return 'rejected: ' + error.message; }
    },
    async echo() {
        try { return await chrome.runtime.sendMessage({type: 'echo', value: 3}); } catch (error) { return 'rejected: ' + error.message; }
    },
    url() { return [chrome.runtime.getURL('x.html'), location.origin]; },
};
