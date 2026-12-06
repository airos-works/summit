// Loaded through the dynamic address: redirected to the extension's own,
// with its APIs.
parent.postMessage({ warFrame: location.href, api: typeof chrome !== "undefined" && chrome.storage ? "yes" : "no" }, "*");
