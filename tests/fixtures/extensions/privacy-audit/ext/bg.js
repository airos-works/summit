// Checks the MCP evaluate tool calls (extension: "privacy-audit@summit.test").
const call = (promise) => promise.then((value) => value === undefined ? "ok" : value, (error) => "error: " + error.message);
globalThis.checks = {
    download: (url) => call(browser.downloads.download({ url, conflictAction: "uniquify" })),
    downloadsOpen: (id) => call(browser.downloads.open(id)),
    weaken: () => call(browser.privacy.websites.resistFingerprinting.set({ value: false })),
    restore: () => call(browser.privacy.websites.resistFingerprinting.clear({})),
    fingerprinting: () => call(browser.privacy.websites.resistFingerprinting.get({})),
    executeOn: (tabId) => call(browser.tabs.executeScript(tabId, { code: "document.title" })),
    tabs: async () => (await browser.tabs.query({})).map((tab) => ({ id: tab.id, url: tab.url })),
};
// A content script's message: its sender as the browser reports it (#441).
globalThis.senders = [];
browser.runtime.onMessage.addListener((message, sender) => { senders.push({ message, url: sender.url, tab: sender.tab && sender.tab.id, frameId: sender.frameId }); });
