'use strict';
const root = document.documentElement;
const kind = location.href === 'about:blank' ? 'blank' : location.href === 'about:srcdoc' ? 'srcdoc' : location.protocol.replace(':', '');
root.dataset.crCs = kind;
if (window === window.top) {
    root.dataset.crHelpers = [typeof cloneInto, typeof exportFunction, typeof createObjectIn, typeof XPCNativeWrapper, 'wrappedJSObject' in window, typeof window.wrappedJSObject].join(',');
    root.dataset.crLastError = String('lastError' in chrome.runtime);
    chrome.runtime.sendMessage({type: 'reject'}).then(value => { root.dataset.crReject = 'resolved ' + JSON.stringify(value); }, error => { root.dataset.crReject = 'rejected: ' + error.message; });
    chrome.runtime.sendMessage({type: 'reject'}, value => { root.dataset.crRejectCallback = chrome.runtime.lastError ? 'lastError: ' + chrome.runtime.lastError.message : 'value ' + JSON.stringify(value); });
}
