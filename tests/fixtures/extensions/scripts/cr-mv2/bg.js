'use strict';
chrome.extension.onRequest.addListener((request, sender, sendResponse) => {
    sendResponse({gotRequest: request, fromTab: !!sender.tab});
});
chrome.runtime.onMessage.addListener((message, sender, sendResponse) => {
    if (message && message.request) sendResponse('onMessage got a request: wrong');
});
const tabOf = async url => new Promise(resolve => chrome.tabs.query({}, tabs => resolve(tabs.find(tab => tab.url && tab.url.includes(url)))));
globalThis.T = {
    shape() { return [typeof chrome.extension.sendRequest, typeof chrome.extension.onRequest, typeof chrome.extension.getExtensionTabs, 'lastError' in chrome.extension, chrome.extension.getExtensionTabs().length]; },
    async uncloneable(url) {
        const tab = await tabOf(url);
        return new Promise(resolve => chrome.tabs.executeScript(tab.id, {code: '(function f() {})'}, results => resolve(JSON.stringify([results, chrome.runtime.lastError && chrome.runtime.lastError.message]))));
    },
    async node(url) {
        const tab = await tabOf(url);
        return new Promise(resolve => chrome.tabs.executeScript(tab.id, {code: 'document.body'}, results => resolve(JSON.stringify([results, chrome.runtime.lastError && chrome.runtime.lastError.message]))));
    },
    async lastErrorAlias() {
        return new Promise(resolve => chrome.tabs.get(999999, () => resolve([chrome.runtime.lastError && chrome.runtime.lastError.message, chrome.extension.lastError && chrome.extension.lastError.message])));
    },
};
