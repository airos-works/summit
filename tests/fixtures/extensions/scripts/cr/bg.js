'use strict';
chrome.runtime.onMessage.addListener((message, sender, sendResponse) => {
    if (message && message.type === 'reject')
        return Promise.reject(new Error('rejected by listener'));
    if (message && message.type === 'echo')
        sendResponse({echo: message.value, documentLifecycle: sender.documentLifecycle, url: sender.url});
    return undefined;
});
chrome.runtime.onUserScriptMessage.addListener((message, sender, sendResponse) => {
    sendResponse({fromWorker: message, world: sender.userScriptWorldId ?? null, url: sender.url});
});
chrome.runtime.onUserScriptConnect.addListener(port => {
    port.onMessage.addListener(message => port.postMessage({portEcho: message}));
});
