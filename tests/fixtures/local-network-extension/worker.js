importScripts("checks.js");
chrome.runtime.onMessage.addListener((message, sender, reply) => {
    if (message == "run") {
        runChecks().then(reply);
        return true;
    }
    if (message.content !== undefined)
        chrome.storage.local.set({ content: message.content });
});
chrome.runtime.onInstalled.addListener(() => chrome.tabs.create({ url: chrome.runtime.getURL("page.html") }));
