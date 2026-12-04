// The debugger permission alone: attach, evaluate in the page, detach.
const call = (promise) => promise.then((value) => value === undefined ? "ok" : value, (error) => "error: " + error.message);
globalThis.checks = {
    attach: (tabId) => call(chrome.debugger.attach({ tabId }, "1.3")),
    title: (tabId) => call(chrome.debugger.sendCommand({ tabId }, "Runtime.evaluate", { expression: "document.title", returnByValue: true })),
    detach: (tabId) => call(chrome.debugger.detach({ tabId })),
    targets: () => call(chrome.debugger.getTargets()),
};
