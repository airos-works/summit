// What the management and runtime events brought (read with the MCP evaluate tool).
window.events = [];
const record = name => (...args) => events.push({ name, args: JSON.parse(JSON.stringify(args)) });
for (const name of ['onInstalled', 'onUninstalled', 'onEnabled', 'onDisabled'])
    chrome.management[name].addListener(record('management.' + name));
chrome.runtime.onUpdateAvailable.addListener(record('runtime.onUpdateAvailable'));
chrome.runtime.onInstalled.addListener(record('runtime.onInstalled'));
// Events that never fire still take listeners (#390).
for (const name of ['onRestartRequired', 'onBrowserUpdateAvailable', 'onConnectNative', 'onEnabled', 'onExtensionLoaded'])
    chrome.runtime[name].addListener(() => {});
window.settle = promise => promise.then(value => ({ value }), error => ({ error: String(error.message || error) }));
